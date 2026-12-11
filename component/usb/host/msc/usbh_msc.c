/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_msc.h"
#include "usbh_msc_scsi.h"

/* Private defines -----------------------------------------------------------*/

#define MSC_XFER_MAX_TIMEOUT_TICK            100     /**< BUSY budget of a bulk phase in host ticks, after which the core retries a NAKed one */
#define MSC_CMD_TIMEOUT_PER_BLOCK_MS         10000U  /**< READ/WRITE budget per block before the caller abandons it */
#define MSC_LUN_INIT_TIMEOUT_MS              10000U  /**< Bound of one LUN init command, and of the polling of a medium becoming ready */

/* Work posted to the worker, usbh_msc_host_t::job */
#define USBH_MSC_JOB_INIT                    0x01U   /**< Bring the LUNs of the attached device up */
#define USBH_MSC_JOB_RECOVER                 0x02U   /**< Recover the device from an abandoned READ/WRITE */

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int usbh_msc_attach(usb_host_t *host);
static void usbh_msc_detach(usb_host_t *host);
static int usbh_msc_setup(usb_host_t *host);
static bool usbh_msc_owns(const usbh_msc_host_t *msc);
static void usbh_msc_post_job(usbh_msc_host_t *msc, u8 job, u32 gen);
static void usbh_msc_bulk_done(usb_host_t *host, usbh_xfer_t *xfer);
static int usbh_msc_bot_submit(usb_host_t *host, usbh_xfer_t *xfer, u8 *buf, u32 len, u32 buf_len);
static int usbh_msc_bot_submit_csw(usb_host_t *host, usbh_msc_host_t *msc);
static int usbh_msc_bot_submit_data(usb_host_t *host, usbh_msc_host_t *msc);
static void usbh_msc_bot_end(usbh_msc_host_t *msc, u8 phase, int status);
static void usbh_msc_bot_abort(usbh_msc_host_t *msc);
static void usbh_msc_reopen_pipe(usbh_msc_host_t *msc, usbh_pipe_t *pipe);
static int usbh_msc_clear_halt(usbh_msc_host_t *msc, usbh_pipe_t *pipe);
static int usbh_msc_bot_recover(usbh_msc_host_t *msc, u8 halt);
static usb_msc_bot_csw_state_t usbh_msc_decode_csw(void);
static int usbh_msc_bot_wait(usbh_msc_host_t *msc, u32 end_ms);
static int usbh_msc_bot_start(usbh_msc_host_t *msc, u8 csw);
static bool usbh_msc_worker_own(usbh_msc_host_t *msc, u32 gen);
static int usbh_msc_recover_init(usbh_msc_host_t *msc, usbh_msc_lun_t *unit);
static int usbh_msc_lun_init(usbh_msc_host_t *msc, u8 lun);
static bool usbh_msc_init_luns(usbh_msc_host_t *msc);
static void usbh_msc_recover_cmd(usbh_msc_host_t *msc);
static void usbh_msc_worker_thread(void *param);
static u32 usbh_msc_chunk_blocks(const usbh_msc_host_t *msc, u8 lun, u32 remain);
static int usbh_msc_xfer(u8 lun, u32 address, u8 *rx_buf, const u8 *tx_buf, u32 length);
static void usbh_msc_free(usbh_msc_host_t *msc);
static void usbh_msc_worker_stop(usbh_msc_host_t *msc);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "MSC";

/* USB MSC device identification */
static const usbh_dev_id_t msc_devs[] = {
	{
		/* Only SCSI transparent over Bulk-Only Transport is implemented: matching any other Mass
		 * Storage interface (CBI, UAS) here would claim it and then fail it in attach() */
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO,
		.bInterfaceClass = MSC_CLASS_CODE,
		.bInterfaceSubClass = USBH_MSC_TRANSPARENT,
		.bInterfaceProtocol = USBH_MSC_BOT,
	},
	{
	},
};

/* USB Host MSC class driver. The BOT phases are chained by the bulk completions, the commands run in
 * the calling thread or the worker. */
static const usbh_class_driver_t usbh_msc_driver = {
	.id_table = msc_devs,
	.attach = usbh_msc_attach,
	.detach = usbh_msc_detach,
	.setup = usbh_msc_setup,
};

static usbh_msc_host_t usbh_msc_host;

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Attach callback.
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_msc_attach(usb_host_t *host)
{
	int status = RTK_FAIL;
	usbh_itf_t *itf_data;
	usbh_ep_desc_t *ep_desc;
	usbh_msc_host_t *msc = &usbh_msc_host;
	usbh_itf_desc_t *msc_itf_desc;
	usbh_pipe_t *bulk_out = &msc->bulk_out;
	usbh_pipe_t *bulk_in = &msc->bulk_in;
	usbh_dev_id_t dev_id = {0,};

	dev_id.bInterfaceClass = MSC_CLASS_CODE;
	dev_id.bInterfaceSubClass = USBH_MSC_TRANSPARENT;
	dev_id.bInterfaceProtocol = USBH_MSC_BOT;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	itf_data = usbh_desc_find_itf(host, &dev_id);

	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get itf desc fail\n");
	} else {
		msc_itf_desc = itf_data->itf_desc_array;
		/* A command owner of the previous device may still reopen a pipe: it leaves them alone once
		   gen moved, which pipe_lock orders against the opens below */
		usb_os_lock(msc->hbot.pipe_lock);
		usb_os_enter_critical();
		msc->gen++;
		msc->state = MSC_INIT;
		msc->job = 0U;
		msc->host = host;
		usb_os_exit_critical();

		/* Set data in/out endpoints. ep_desc_array holds exactly bNumEndpoints
		   entries, so bound the loop by bNumEndpoints to avoid an out-of-bounds read.
		   Every entry is looked at, as the bulk pair need not come first. */
		for (u32 i = 0U; i < (u32)msc_itf_desc->bNumEndpoints; i++) {
			ep_desc = &msc_itf_desc->ep_desc_array[i];
			/* BOT 1.0 3: the interface has one Bulk-In and one Bulk-Out endpoint. Any other
			 * endpoint cannot carry a CBW/CSW, and a second one of a direction would leak the
			 * pipe already opened for it. */
			if (((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) != USB_CH_EP_TYPE_BULK) ||
				((USB_EP_IS_IN(ep_desc->bEndpointAddress) != 0U) ? (bulk_in->pipe_num != 0U) : (bulk_out->pipe_num != 0U))) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Skip EP%02x attr %02x\n", ep_desc->bEndpointAddress, ep_desc->bmAttributes);
				continue;
			}
			if ((ep_desc->bEndpointAddress & USB_REQ_DIR_MASK) == USB_D2H) {
				if (usbh_pipe_open(host, bulk_in, ep_desc, &usbh_msc_driver) != RTK_SUCCESS) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Open bulk in pipe fail\n");
					goto open_fail;
				}
				bulk_in->max_timeout_tick = MSC_XFER_MAX_TIMEOUT_TICK;
			} else {
				if (usbh_pipe_open(host, bulk_out, ep_desc, &usbh_msc_driver) != RTK_SUCCESS) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Open bulk out pipe fail\n");
					goto open_fail;
				}
				bulk_out->max_timeout_tick = MSC_XFER_MAX_TIMEOUT_TICK;
			}
		}

		/* BOT mandates both a bulk-in and a bulk-out endpoint */
		if ((bulk_in->pipe_num == 0U) || (bulk_out->pipe_num == 0U)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Missing bulk pipe\n");
			goto open_fail;
		}

		usb_os_unlock(msc->hbot.pipe_lock);
		msc->itf_num = msc_itf_desc->bInterfaceNumber;

		/* De-Initialize LUNs information. A command of the previous device writes a unit only
		   while its gen is current, see usbh_msc_owns(). */
		usb_os_memset((void *)msc->unit, 0, sizeof(msc->unit));

		if ((msc->cb != NULL) && (msc->cb->attached != NULL)) {
			msc->cb->attached();
		}

		status = RTK_SUCCESS;
	}
	return status;

open_fail:
	usb_os_unlock(msc->hbot.pipe_lock);
	/* Roll back any pipe already opened (guard with pipe_num: only close open pipes) */
	if (bulk_in->pipe_num != 0U) {
		usbh_pipe_close(host, bulk_in);
	}
	if (bulk_out->pipe_num != 0U) {
		usbh_pipe_close(host, bulk_out);
	}
	/* No detach() follows a failed attach(): drop the host handle as detach() does, or
	   the LUN getters report the previous device on the setup of another class of this one */
	usb_os_enter_critical();
	msc->host = NULL;
	usb_os_exit_critical();
	return status;
}

/**
  * @brief  Detach callback.
  * @note   Host task. The command owner, a READ/WRITE caller or the worker, is woken and leaves with
  *         -RTK_ERR_IO: its gen is stale from here on, so it touches neither the pipes nor the units.
  *         Its EP0 requests were ended by the core before this callback.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_msc_detach(usb_host_t *host)
{
	usbh_msc_host_t *msc = &usbh_msc_host;

	if ((msc->cb != NULL) && (msc->cb->detached != NULL)) {
		msc->cb->detached();
	}

	/* Under pipe_lock, so an owner already past its gen check ends its pipe operation first */
	usb_os_lock(msc->hbot.pipe_lock);
	usb_os_enter_critical();
	msc->gen++;
	msc->host = NULL;
	msc->state = MSC_INIT;
	msc->job = 0U;
	/* Same task as the completions: none drives the command any more */
	msc->hbot.phase = BOT_PHASE_ABORTED;
	usb_os_exit_critical();

	/* The pipes are halted, so no DMA still targets the bounce buffer, which is kept for the next attach */
	if (msc->bulk_in.pipe_num != 0U) {
		usbh_pipe_close(host, &msc->bulk_in);
	}
	if (msc->bulk_out.pipe_num != 0U) {
		usbh_pipe_close(host, &msc->bulk_out);
	}
	usb_os_unlock(msc->hbot.pipe_lock);

	usb_os_sema_give(msc->hbot.phase_sema);
}

/**
  * @brief  Setup callback: GET MAX LUN, then hand the LUN init to the worker
  * @note   Host task: the request is waited for in place. It is optional, Ref BOT 3.2: a device that
  *         STALLs it, or fails it otherwise, is taken as having one logical unit.
  * @param  host: Host handle
  * @retval RTK_SUCCESS
  */
static int usbh_msc_setup(usb_host_t *host)
{
	usbh_setup_req_t setup;
	usbh_msc_host_t *msc = &usbh_msc_host;
	u32 rx_len = 0U;
	int ret;

	setup.req.bmRequestType = USB_D2H | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest = USB_MSC_REQUEST_GET_MAX_LUN;
	setup.req.wValue = 0U;
	setup.req.wIndex = msc->itf_num;
	setup.req.wLength = 1U;
	ret = usbh_ctrl_xfer(host, &setup, msc->max_lun_buf, &rx_len, 0U);
	if ((ret != RTK_SUCCESS) || (rx_len == 0U)) {
		if (ret != -RTK_ERR_USB_STALL) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "GetMaxLUN fail %d, 1 LUN\n", ret);
		}
		msc->max_lun_buf[0] = 0U;
	}

	/* GetMaxLUN returns the highest 0-based LUN index, so the LUN count is
	   bMaxLUN + 1. Clamp the count to the unit[] capacity. Using >= is
	   required: at bMaxLUN == USBH_MSC_MAX_LUN, bMaxLUN + 1 would overflow
	   the array. This evaluates to min(bMaxLUN + 1, USBH_MSC_MAX_LUN). */
	msc->max_lun = msc->max_lun_buf[0];
	msc->max_lun = (msc->max_lun >= USBH_MSC_MAX_LUN) ? USBH_MSC_MAX_LUN : (msc->max_lun + 1U);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Max lun %d\n", msc->max_lun);

	usbh_msc_post_job(msc, USBH_MSC_JOB_INIT, msc->gen);

	return RTK_SUCCESS;
}

/**
  * @brief  Whether the caller still owns the command of the device it started on
  * @param  msc: Msc host handle
  * @retval true while no detach, re-attach or deinit came in between
  */
static bool usbh_msc_owns(const usbh_msc_host_t *msc)
{
	return (msc->gen == msc->hbot.cmd_gen) && (msc->host != NULL);
}

/**
  * @brief  Post work to the worker
  * @param  msc: Msc host handle
  * @param  job: USBH_MSC_JOB_xxx
  * @param  gen: gen of the device the job is for
  * @retval None
  */
static void usbh_msc_post_job(usbh_msc_host_t *msc, u8 job, u32 gen)
{
	usb_os_enter_critical();
	msc->job |= job;
	msc->job_gen = gen;
	usb_os_exit_critical();
	usb_os_sema_give(msc->worker_sema);
}

/**
  * @brief  Submit the transfer of a BOT phase
  * @note   Host task from a completion, or the command owner. A refused submit fails the phase.
  * @param  host: Host handle
  * @param  xfer: bulk_in_xfer or bulk_out_xfer
  * @param  buf: Phase buffer
  * @param  len: Phase length
  * @param  buf_len: Capacity of buf for an IN phase, 0 for an OUT one
  * @retval usbh_xfer_submit() status
  */
static int usbh_msc_bot_submit(usb_host_t *host, usbh_xfer_t *xfer, u8 *buf, u32 len, u32 buf_len)
{
	xfer->buf = buf;
	xfer->len = len;
	xfer->buf_len = buf_len;
	xfer->timeout_ms = 0U;
	return usbh_xfer_submit(host, xfer);
}

/**
  * @brief  Submit the CSW read of the current command
  * @param  host: Host handle
  * @param  msc: Msc host handle
  * @retval usbh_xfer_submit() status
  */
static int usbh_msc_bot_submit_csw(usb_host_t *host, usbh_msc_host_t *msc)
{
	return usbh_msc_bot_submit(host, &msc->bulk_in_xfer, msc->hbot.csw->data, USB_MSC_CSW_LEN, USBH_BOT_CSW_BUF_LENGTH);
}

/**
  * @brief  Submit the data phase of the current command, or its CSW read when it has none
  * @param  host: Host handle
  * @param  msc: Msc host handle
  * @retval usbh_xfer_submit() status
  */
static int usbh_msc_bot_submit_data(usb_host_t *host, usbh_msc_host_t *msc)
{
	usb_msc_bot_cbw_t *cbw = msc->hbot.cbw;
	u32 len = cbw->field.dCBWDataTransferLength;

	if (len == 0U) {
		msc->hbot.phase = BOT_PHASE_CSW;
		return usbh_msc_bot_submit_csw(host, msc);
	}

	msc->hbot.phase = BOT_PHASE_DATA;
	if ((cbw->field.bmCBWFlags & USB_REQ_DIR_MASK) == USB_D2H) {
		/* hbot.data serves the small commands; a READ(10) chunk is a whole number of blocks,
		   so of packets, inside the bounce buffer */
		return usbh_msc_bot_submit(host, &msc->bulk_in_xfer, msc->hbot.pbuf, len,
								   (msc->hbot.pbuf == msc->hbot.data) ? USBH_BOT_DATA_LENGTH : msc->hbot.bounce_len);
	}

	return usbh_msc_bot_submit(host, &msc->bulk_out_xfer, msc->hbot.pbuf, len, 0U);
}

/**
  * @brief  End the current phase for the command owner and wake it
  * @param  msc: Msc host handle
  * @param  phase: BOT_PHASE_DONE, BOT_PHASE_ERROR or BOT_PHASE_RESET
  * @param  status: Transfer status of the failed phase
  * @retval None
  */
static void usbh_msc_bot_end(usbh_msc_host_t *msc, u8 phase, int status)
{
	if (phase != BOT_PHASE_DONE) {
		msc->hbot.err_phase = msc->hbot.phase;
		msc->hbot.err_status = status;
	}
	msc->hbot.phase = phase;
	usb_os_sema_give(msc->hbot.phase_sema);
}

/**
  * @brief  BULK IN/OUT completion of a BOT phase: start the next phase, or wake the command owner
  * @note   Host task. No blocking and no EP0 request here: a failed phase is resolved by the owner.
  *         A command its owner abandoned or that belongs to a left device is not driven any more.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_msc_bulk_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	usb_msc_bot_cbw_t *cbw = msc->hbot.cbw;
	u8 active;
	u8 phase;
	int ret;

	/* Excludes usbh_msc_bot_abort(): either it sees ABORTED below, or the owner waits until it returned */
	usb_os_lock(msc->hbot.cb_lock);
	usb_os_enter_critical();
	phase = msc->hbot.phase;
	usb_os_exit_critical();
	active = ((phase == BOT_PHASE_CBW) || (phase == BOT_PHASE_DATA) || (phase == BOT_PHASE_CSW)) ? 1U : 0U;
	if (active == 0U) {
		usb_os_unlock(msc->hbot.cb_lock);
		return;
	}

	if (xfer->status != RTK_SUCCESS) {
		usbh_msc_bot_end(msc, BOT_PHASE_ERROR, xfer->status);
	} else if (phase == BOT_PHASE_CBW) {
		ret = usbh_msc_bot_submit_data(host, msc);
		if (ret != RTK_SUCCESS) {
			usbh_msc_bot_end(msc, BOT_PHASE_RESET, ret);
		}
	} else if (phase == BOT_PHASE_DATA) {
		if (xfer == &msc->bulk_in_xfer) {
			/* Captured here, the CSW read reuses this xfer. BOT 6.7 case 5 (Hi > Di) is legal */
			msc->hbot.rx_data_len = xfer->actual_len;
		}
		if (msc->hbot.rx_data_len > cbw->field.dCBWDataTransferLength) {
			/* BOT 6.7.2 case 7 (Hi < Di): more than asked for, a phase error. The data are not passed on. */
			msc->hbot.rx_data_len = 0U;
			usbh_msc_bot_end(msc, BOT_PHASE_RESET, -RTK_ERR_IO);
		} else {
			msc->hbot.phase = BOT_PHASE_CSW;
			ret = usbh_msc_bot_submit_csw(host, msc);
			if (ret != RTK_SUCCESS) {
				usbh_msc_bot_end(msc, BOT_PHASE_RESET, ret);
			}
		}
	} else {
		usbh_msc_bot_end(msc, BOT_PHASE_DONE, RTK_SUCCESS);
	}

	usb_os_unlock(msc->hbot.cb_lock);
}

/**
  * @brief  Withdraw the bulk transfers of the current command
  * @note   Command owner, holding no other lock than cmd_lock. cb_lock waits out a completion already inside
  *         usbh_msc_bulk_done(), which never blocks and takes no other lock; once phase is ABORTED no completion
  *         drives the command, so no submit follows. The channels are then halted by the caller's pipe reopen.
  * @param  msc: Msc host handle
  * @retval None
  */
static void usbh_msc_bot_abort(usbh_msc_host_t *msc)
{
	usb_host_t *host = msc->hbot.cmd_host;

	usb_os_lock(msc->hbot.cb_lock);
	usb_os_enter_critical();
	msc->hbot.phase = BOT_PHASE_ABORTED;
	usb_os_exit_critical();
	usbh_xfer_cancel(host, &msc->bulk_in_xfer);
	usbh_xfer_cancel(host, &msc->bulk_out_xfer);
	usb_os_unlock(msc->hbot.cb_lock);
}

/**
  * @brief  Close and reopen one bulk pipe.
  * @note   Command owner, under pipe_lock and only for the device it started on, see usbh_msc_owns().
  *         Closing halts the channel, so no DMA is left targeting the bounce buffer. Reopening
  *         resets the host-side data toggle to DATA0, which has to follow every
  *         CLEAR_FEATURE(ENDPOINT_HALT) of that endpoint, since the device resets its own toggle
  *         then (Ref USB 2.0 9.4.5). An endpoint that was not cleared must keep its toggle.
  *         If the reopen fails, pipe_num stays 0 and the next command is refused.
  * @param  msc: Msc host handle
  * @param  pipe: Bulk pipe to reopen
  * @retval None
  */
static void usbh_msc_reopen_pipe(usbh_msc_host_t *msc, usbh_pipe_t *pipe)
{
	usb_host_t *host = msc->hbot.cmd_host;
	usbh_ep_desc_t ep_desc = {0};
	u8 old_pipe;

	usb_os_lock(msc->hbot.pipe_lock);
	old_pipe = pipe->pipe_num;
	if ((!usbh_msc_owns(msc)) || (old_pipe == 0U)) {
		usb_os_unlock(msc->hbot.pipe_lock);
		return;
	}

	ep_desc.bLength = USB_LEN_EP_DESC;
	ep_desc.bDescriptorType = USB_DESC_TYPE_ENDPOINT;
	ep_desc.bEndpointAddress = pipe->ep_addr;
	ep_desc.bmAttributes = USB_CH_EP_TYPE_BULK;
	ep_desc.wMaxPacketSize = pipe->ep_mps;

	usbh_pipe_close(host, pipe);
	if (usbh_pipe_open(host, pipe, &ep_desc, &usbh_msc_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Reopen EP%02x ch%d fail\n", ep_desc.bEndpointAddress, old_pipe);
	} else {
		pipe->max_timeout_tick = MSC_XFER_MAX_TIMEOUT_TICK;
		RTK_LOGS(TAG, RTK_LOG_WARN, "Reopen EP%02x ch%d->%d\n", ep_desc.bEndpointAddress, old_pipe, pipe->pipe_num);
	}
	usb_os_unlock(msc->hbot.pipe_lock);
}

/**
  * @brief  Clear ENDPOINT_HALT of one bulk endpoint, Ref USB 2.0 9.4.1, then reopen its pipe.
  * @note   Command owner. The reopen resets the host toggle to DATA0, as the device does on the
  *         clear (Ref USB 2.0 9.4.5), see usbh_msc_reopen_pipe().
  * @param  msc: Msc host handle
  * @param  pipe: bulk_in or bulk_out
  * @retval The usbh_ctrl_clear_halt() status
  */
static int usbh_msc_clear_halt(usbh_msc_host_t *msc, usbh_pipe_t *pipe)
{
	int ret;

	/* Never sent to a device that came after the one of the command */
	if (!usbh_msc_owns(msc)) {
		return -RTK_ERR_IO;
	}
	ret = usbh_ctrl_clear_halt(msc->hbot.cmd_host, pipe->ep_addr);
	if (ret == RTK_SUCCESS) {
		usbh_msc_reopen_pipe(msc, pipe);
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "EP%02x clear halt err %d\n", pipe->ep_addr, ret);
	}

	return ret;
}

/**
  * @brief  BOT Reset Recovery: Bulk-Only Mass Storage Reset, then CLEAR_FEATURE(ENDPOINT_HALT) on
  *         Bulk-In and then on Bulk-Out, Ref BOT 5.3.4.
  * @note   Command owner.
  * @param  msc: Msc host handle
  * @param  halt: 1 to halt both bulk channels first, for a command abandoned in flight, so no stale
  *         transfer of it completes into what follows
  * @retval RTK_SUCCESS, the failed request status otherwise, -RTK_ERR_IO for a left device
  */
static int usbh_msc_bot_recover(usbh_msc_host_t *msc, u8 halt)
{
	usbh_setup_req_t setup;
	int ret;

	if (halt != 0U) {
		usbh_msc_reopen_pipe(msc, &msc->bulk_in);
		usbh_msc_reopen_pipe(msc, &msc->bulk_out);
	}
	if (!usbh_msc_owns(msc)) {
		return -RTK_ERR_IO;
	}

	setup.req.bmRequestType = USB_H2D | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest = USB_MSC_REQUEST_BOT_RESET;
	setup.req.wValue = 0U;
	setup.req.wIndex = msc->itf_num;
	setup.req.wLength = 0U;

	ret = usbh_ctrl_xfer(msc->hbot.cmd_host, &setup, NULL, NULL, 0U);
	if (ret == RTK_SUCCESS) {
		ret = usbh_msc_clear_halt(msc, &msc->bulk_in);
		if (ret == RTK_SUCCESS) {
			ret = usbh_msc_clear_halt(msc, &msc->bulk_out);
		}
	}

	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Reset recovery fail %d\n", ret);
	} else if (!usbh_msc_owns(msc)) {
		ret = -RTK_ERR_IO;
	} else {
		/* Both halts cleared */
	}

	return ret;
}

/**
  * @brief  Decodes the CSW received by the device and updates the
  *         same to upper layer.
  * @retval Status
  * @notes
  *     Refer to USB Mass-Storage Class : BOT (www.usb.org)
  *    6.3.1 Valid CSW Conditions :
  *     The host shall consider the CSW valid when:
  *     1. dCSWSignature is equal to 53425355h
  *     2. the CSW is 13 (Dh) bytes in length,
  *     3. dCSWTag matches the dCBWTag from the corresponding CBW.
  */
static usb_msc_bot_csw_state_t usbh_msc_decode_csw(void)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	usb_msc_bot_csw_t *csw = msc->hbot.csw;
	usb_msc_bot_cbw_t *cbw = msc->hbot.cbw;
	usb_msc_bot_csw_state_t status = BOT_CSW_CMD_FAILED;

	/*Checking if the transfer length is different than 13*/
	if (msc->bulk_in_xfer.actual_len != USB_MSC_CSW_LEN) {
		/*(4) Hi > Dn (Host expects to receive data from the device,
		Device intends to transfer no data)
		(5) Hi > Di (Host expects to receive data from the device,
		Device intends to send data to the host)
		(9) Ho > Dn (Host expects to send data to the device,
		Device intends to transfer no data)
		(11) Ho > Do  (Host expects to send data to the device,
		Device intends to receive data from the host)*/


		status = BOT_CSW_PHASE_ERROR;
	} else {
		/* CSW length is Correct */

		/* Check validity of the CSW Signature and CSWStatus */
		if (csw->field.dCSWSignature == USB_MSC_CSW_SIGN) {
			/* Check Condition 1. dCSWSignature is equal to 53425355h */

			if (csw->field.dCSWTag == cbw->field.dCBWTag) {
				/* Check Condition 3. dCSWTag matches the dCBWTag from the
				corresponding CBW */

				/* dCSWDataResidue must not exceed dCBWDataTransferLength (BOT §6.5.1) */
				if (csw->field.dCSWDataResidue > cbw->field.dCBWDataTransferLength) {
					status = BOT_CSW_PHASE_ERROR;
				} else if (csw->field.bCSWStatus == 0U) {
					/* Refer to USB Mass-Storage Class : BOT (www.usb.org)

					Hn Host expects no data transfers
					Hi Host expects to receive data from the device
					Ho Host expects to send data to the device

					Dn Device intends to transfer no data
					Di Device intends to send data to the host
					Do Device intends to receive data from the host

					Section 6.7
					(1) Hn = Dn (Host expects no data transfers,
					Device intends to transfer no data)
					(6) Hi = Di (Host expects to receive data from the device,
					Device intends to send data to the host)
					(12) Ho = Do (Host expects to send data to the device,
					Device intends to receive data from the host)

					*/

					status = BOT_CSW_CMD_PASSED;
				} else if (csw->field.bCSWStatus == 1U) {
					status = BOT_CSW_CMD_FAILED;
				}

				else if (csw->field.bCSWStatus == 2U) {
					/* Refer to USB Mass-Storage Class : BOT (www.usb.org)
					Section 6.7
					(2) Hn < Di ( Host expects no data transfers,
					Device intends to send data to the host)
					(3) Hn < Do ( Host expects no data transfers,
					Device intends to receive data from the host)
					(7) Hi < Di ( Host expects to receive data from the device,
					Device intends to send data to the host)
					(8) Hi <> Do ( Host expects to receive data from the device,
					Device intends to receive data from the host)
					(10) Ho <> Di (Host expects to send data to the device,
					Di Device intends to send data to the host)
					(13) Ho < Do (Host expects to send data to the device,
					Device intends to receive data from the host)
					*/

					status = BOT_CSW_PHASE_ERROR;
				} else {
				}
			} else {
				/* BOT §6.3.1: tag mismatch means invalid CSW, must go through Reset Recovery */
				status = BOT_CSW_PHASE_ERROR;
			} /* CSW Tag Matching is Checked  */
		} /* CSW Signature Correct Checking */
		else {
			/* If the CSW Signature is not valid, We shall return the Phase Error to
			Upper Layers for Reset Recovery */

			status = BOT_CSW_PHASE_ERROR;
		}
	} /* CSW Length Check*/

	return status;
}

/**
  * @brief  Wait for the end of the phases the completions chain
  * @param  msc: Msc host handle
  * @param  end_ms: OS time in ms the command is abandoned at
  * @retval RTK_SUCCESS once DONE, ERROR or RESET, -RTK_ERR_TIMEOUT at end_ms, -RTK_ERR_IO for a left device
  */
static int usbh_msc_bot_wait(usbh_msc_host_t *msc, u32 end_ms)
{
	u32 now;
	u8 phase;

	for (;;) {
		if (!usbh_msc_owns(msc)) {
			return -RTK_ERR_IO;
		}
		phase = msc->hbot.phase;
		if ((phase == BOT_PHASE_DONE) || (phase == BOT_PHASE_ERROR) || (phase == BOT_PHASE_RESET)) {
			return RTK_SUCCESS;
		}
		now = usb_os_get_timestamp_ms();
		if ((s32)(end_ms - now) <= 0) {
			return -RTK_ERR_TIMEOUT;
		}
		/* A give left by an earlier phase, or a timeout, only makes the loop look again */
		usb_os_sema_take(msc->hbot.phase_sema, end_ms - now);
	}
}

/**
  * @brief  Start the phases of the current command at its CBW or its CSW read
  * @param  msc: Msc host handle
  * @param  csw: 1 to read the CSW only, after a failed phase was cleared (BOT 6.7.2)
  * @retval usbh_xfer_submit() status
  */
static int usbh_msc_bot_start(usbh_msc_host_t *msc, u8 csw)
{
	usb_host_t *host = msc->hbot.cmd_host;
	int ret;

	/* Owned again by this thread: no completion runs on the command, see usbh_msc_bot_abort() */
	usb_os_sema_take(msc->hbot.phase_sema, 0U);
	/* Under pipe_lock, so the pipes are those of the device of the command, see usbh_msc_attach() */
	usb_os_lock(msc->hbot.pipe_lock);
	if (!usbh_msc_owns(msc)) {
		ret = -RTK_ERR_IO;
	} else if (csw != 0U) {
		msc->hbot.phase = BOT_PHASE_CSW;
		ret = usbh_msc_bot_submit_csw(host, msc);
	} else {
		msc->hbot.phase = BOT_PHASE_CBW;
		ret = usbh_msc_bot_submit(host, &msc->bulk_out_xfer, msc->hbot.cbw->data, USB_MSC_CBW_LEN, 0U);
	}
	usb_os_unlock(msc->hbot.pipe_lock);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BOT start fail %d\n", ret);
		msc->hbot.phase = BOT_PHASE_ABORTED;
	}

	return ret;
}


/**
  * @brief  Take the command ownership for the worker, for the device a job was posted for
  * @param  msc: Msc host handle
  * @param  gen: gen of the job
  * @retval true if the device is still the one of the job, cmd_lock then held
  */
static bool usbh_msc_worker_own(usbh_msc_host_t *msc, u32 gen)
{
	bool ret = false;

	usb_os_lock(msc->hbot.cmd_lock);
	usb_os_enter_critical();
	if ((msc->gen == gen) && (msc->host != NULL)) {
		msc->hbot.cmd_gen = gen;
		msc->hbot.cmd_host = msc->host;
		ret = true;
	}
	usb_os_exit_critical();
	if (!ret) {
		usb_os_unlock(msc->hbot.cmd_lock);
	}

	return ret;
}

/**
  * @brief  Recover the device from a LUN init command that timed out or failed for good
  * @note   Worker. Escalates once per attach: BOT Reset Recovery, then a device reset, which brings
  *         a detach and a new LUN init; only if the core refuses it is the LUN retired.
  * @param  msc: Msc host handle
  * @param  unit: LUN whose init failed
  * @retval RTK_SUCCESS to retry the command, -RTK_ERR_BUSY once a device reset runs, RTK_FAIL for a retired LUN
  */
static int usbh_msc_recover_init(usbh_msc_host_t *msc, usbh_msc_lun_t *unit)
{
	int ret = -RTK_ERR_IO;

	if (msc->init_recovery == 0U) {
		msc->init_recovery = 1U;
		ret = usbh_msc_bot_recover(msc, 1U);
	}
	if (ret == RTK_SUCCESS) {
		return RTK_SUCCESS;
	}
	if (!usbh_msc_owns(msc)) {
		return -RTK_ERR_BUSY;
	}

	ret = usbh_dev_reset();
	if ((ret == RTK_SUCCESS) || (ret == -RTK_ERR_BUSY)) {
		/* detach() comes next from the host task, then a new LUN init */
		return -RTK_ERR_BUSY;
	}

	unit->error = MSC_ERROR;
	unit->retired = 1U;
	return RTK_FAIL;
}

/**
  * @brief  Bring one LUN up: INQUIRY, TEST UNIT READY, READ CAPACITY(10), with REQUEST SENSE on a failure
  * @note   Worker. A medium becoming ready is polled for MSC_LUN_INIT_TIMEOUT_MS; a command that makes
  *         no progress for that long, or whose recovery failed, escalates, see usbh_msc_recover_init().
  * @param  msc: Msc host handle
  * @param  lun: logical Unit Number
  * @retval RTK_SUCCESS once the LUN is done with, usable or not, -RTK_ERR_BUSY if the device left or is reset
  */
static int usbh_msc_lun_init(usbh_msc_host_t *msc, u8 lun)
{
	usbh_msc_lun_t *unit = &msc->unit[lun];
	u32 start_ms = usb_os_get_timestamp_ms();
	u8 step = SCSI_INQUIRY;
	int ret;

	RTK_LOGS(TAG, RTK_LOG_INFO, "Lun %d\n", lun);
	/* Also drops what an owner of a previous device may have left in it */
	usb_os_memset((void *)unit, 0, sizeof(usbh_msc_lun_t));
	unit->error = MSC_NOT_READY;

	for (;;) {
		if (!usbh_msc_owns(msc)) {
			return -RTK_ERR_BUSY;
		}
		if ((msc->bulk_in.pipe_num == 0U) || (msc->bulk_out.pipe_num == 0U)) {
			/* A failed reopen left no bulk pipe: pipe 0 is EP0, so no CBW may be sent */
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Lun %d no bulk pipe\n", lun);
			unit->error = MSC_ERROR;
			unit->retired = 1U;
			return RTK_SUCCESS;
		}

		switch (step) {
		case SCSI_INQUIRY:
			ret = usbh_msc_scsi_inquiry(msc, lun, &unit->inquiry, usb_os_get_timestamp_ms() + MSC_LUN_INIT_TIMEOUT_MS);
			break;
		case SCSI_TEST_UNIT_READY:
			ret = usbh_msc_scsi_test_unit_ready(msc, lun, usb_os_get_timestamp_ms() + MSC_LUN_INIT_TIMEOUT_MS);
			break;
		case SCSI_READ_CAPACITY10:
			ret = usbh_msc_scsi_read_capacity(msc, lun, &unit->capacity, usb_os_get_timestamp_ms() + MSC_LUN_INIT_TIMEOUT_MS);
			break;
		default:
			ret = usbh_msc_scsi_request_sense(msc, lun, &unit->sense, usb_os_get_timestamp_ms() + MSC_LUN_INIT_TIMEOUT_MS);
			break;
		}

		if ((ret == -RTK_ERR_TIMEOUT) || (ret == -RTK_ERR_IO)) {
			if (!usbh_msc_owns(msc)) {
				return -RTK_ERR_BUSY;
			}
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Lun %d init fail %d, step %02x\n", lun, ret, step);
			if (ret == -RTK_ERR_IO) {
				/* Reset Recovery itself failed in the command: that step is spent */
				msc->init_recovery = 1U;
			}
			ret = usbh_msc_recover_init(msc, unit);
			if (ret != RTK_SUCCESS) {
				return (ret == -RTK_ERR_BUSY) ? -RTK_ERR_BUSY : RTK_SUCCESS;
			}
			/* Recovered: the same command again */
			continue;
		}

		if (step == SCSI_INQUIRY) {
			/* Only PERIPHERAL QUALIFIER 0 names a connected unit, and only a direct access block device
			 * (type 0x00) is driven with READ(10)/WRITE(10) here, Ref SPC-3 6.4.2: an absent unit or a
			 * CD-ROM function is left unusable rather than probed further */
			if ((ret == RTK_SUCCESS) && ((unit->inquiry.peripheral_qualifier != 0U) || (unit->inquiry.dev_type != 0x00U))) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Lun %d PQ %d type %02x unsupported\n", lun, unit->inquiry.peripheral_qualifier,
						 unit->inquiry.dev_type);
				unit->error = MSC_ERROR;
				unit->retired = 1U;
				return RTK_SUCCESS;
			}
			step = (ret == RTK_SUCCESS) ? SCSI_TEST_UNIT_READY : SCSI_REQUEST_SENSE;
		} else if (step == SCSI_TEST_UNIT_READY) {
			if (ret == RTK_SUCCESS) {
				unit->error = MSC_OK;
				step = SCSI_READ_CAPACITY10;
			} else {
				/* Media not ready, so try to check again during MSC_LUN_INIT_TIMEOUT_MS */
				unit->error = MSC_NOT_READY;
				step = SCSI_REQUEST_SENSE;
			}
		} else if (step == SCSI_READ_CAPACITY10) {
			if (ret == RTK_SUCCESS) {
				unit->error = MSC_OK;
				return RTK_SUCCESS;
			}
			if (ret == -RTK_ERR_BADARG) {
				/* The medium geometry is unusable, so no legal READ10/WRITE10 CBW can ever be built
				   for this LUN, which keeps it out of usbh_msc_is_unit_ready() */
				unit->error = MSC_ERROR;
				return RTK_SUCCESS;
			}
			step = SCSI_REQUEST_SENSE;
		} else {
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Device not ready\n");
				return RTK_SUCCESS;
			}
			/* Keep polling a becoming-ready medium, up to MSC_LUN_INIT_TIMEOUT_MS */
			if (((unit->sense.key != SCSI_SENSE_KEY_UNIT_ATTENTION) && (unit->sense.key != SCSI_SENSE_KEY_NOT_READY)) ||
				((u32)(usb_os_get_timestamp_ms() - start_ms) > MSC_LUN_INIT_TIMEOUT_MS)) {
				return RTK_SUCCESS;
			}
			step = SCSI_TEST_UNIT_READY;
		}
	}
}

/**
  * @brief  Bring every LUN up, then report the device set up
  * @note   Worker, command owner. Skipped once the device left or is being reset.
  * @param  msc: Msc host handle
  * @retval true once the device is set up, false if it left or is being reset
  */
static bool usbh_msc_init_luns(usbh_msc_host_t *msc)
{
	bool ready = false;
	u8 lun;

	msc->init_recovery = 0U;
	for (lun = 0U; lun < msc->max_lun; lun++) {
		if (usbh_msc_lun_init(msc, lun) != RTK_SUCCESS) {
			return false;
		}
	}

	usb_os_enter_critical();
	if (usbh_msc_owns(msc) && (msc->state == MSC_INIT)) {
		msc->state = MSC_IDLE;
		ready = true;
	}
	usb_os_exit_critical();

	return ready;
}

/**
  * @brief  Recover the device from a READ/WRITE its caller abandoned
  * @note   Worker, command owner. Ref BOT 5.3.4: the caller halted both bulk channels already. New
  *         commands get -RTK_ERR_BUSY until the device is back in a known state.
  * @param  msc: Msc host handle
  * @retval None
  */
static void usbh_msc_recover_cmd(usbh_msc_host_t *msc)
{
	u8 lun = msc->current_lun;
	int status;

	status = usbh_msc_bot_recover(msc, 0U);
	RTK_LOGS(TAG, RTK_LOG_WARN, "Abort end %d\n", status);

	usb_os_enter_critical();
	if (usbh_msc_owns(msc) && (msc->state == MSC_RECOVER)) {
		msc->state = MSC_IDLE;
	}
	usb_os_exit_critical();

	if ((status != RTK_SUCCESS) && usbh_msc_owns(msc)) {
		/* BOT 5.3.4 leaves no further recovery than a port reset: have the core reset and
		   re-enumerate the device. Only if it refuses is the LUN retired, so every later
		   command is refused rather than sent to a device in an unknown state. Re-attach
		   clears it. */
		status = usbh_dev_reset();
		if ((status != RTK_SUCCESS) && (status != -RTK_ERR_BUSY)) {
			msc->unit[lun].error = MSC_ERROR;
			msc->unit[lun].retired = 1U;
		}
	}
}

/**
  * @brief  Worker thread: the LUN init of an attached device and the recovery of an abandoned command
  * @note   Runs the long BOT sequences and their EP0 requests outside the host task, which they would
  *         otherwise hold for seconds. Calls usbh_msc_cb_t::setup.
  * @param  param: Unused
  * @retval None
  */
static void usbh_msc_worker_thread(void *param)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	const usbh_msc_cb_t *cb;
	bool ready;
	u32 gen;
	u8 job;

	UNUSED(param);

	while (msc->worker_exit == 0U) {
		usb_os_sema_take(msc->worker_sema, USB_OS_WAIT_FOREVER);

		usb_os_enter_critical();
		job = msc->job;
		gen = msc->job_gen;
		msc->job = 0U;
		usb_os_exit_critical();
		if ((job == 0U) || !usbh_msc_worker_own(msc, gen)) {
			continue;
		}

		ready = false;
		if ((job & USBH_MSC_JOB_INIT) != 0U) {
			ready = usbh_msc_init_luns(msc);
		}
		if ((job & USBH_MSC_JOB_RECOVER) != 0U) {
			usbh_msc_recover_cmd(msc);
		}
		usb_os_unlock(msc->hbot.cmd_lock);

		/* Outside the lock, so the callback may issue commands itself */
		cb = msc->cb;
		if (ready && (msc->gen == gen) && (cb != NULL) && (cb->setup != NULL)) {
			cb->setup();
		}
	}

	msc->worker_alive = 0U;
	rtos_task_delete(NULL);
}

/**
  * @brief  Size of the next chunk of a READ/WRITE.
  * @note   A READ/WRITE is moved as consecutive READ(10)/WRITE(10) commands of at most one
  *         bounce buffer each, which also keeps the 16-bit TRANSFER LENGTH field and
  *         dCBWDataTransferLength exact.
  * @param  msc: Msc host handle
  * @param  lun: logical Unit Number
  * @param  remain: blocks still to move
  * @retval Blocks in the chunk, 0 for an unusable block size, which the SCSI layer refuses
  */
static u32 usbh_msc_chunk_blocks(const usbh_msc_host_t *msc, u8 lun, u32 remain)
{
	u32 block_size = msc->unit[lun].capacity.block_size;
	u32 max_blocks;

	if (block_size == 0U) {
		return 0U;
	}

	max_blocks = msc->hbot.bounce_len / block_size;
	return (remain < max_blocks) ? remain : max_blocks;
}

/**
  * @brief  Run a READ/WRITE in the calling thread.
  * @note   The bulk completions chain the BOT phases in the host task, this thread only waits for
  *         each command and resolves its errors. Past its budget the command is abandoned: both bulk
  *         channels are halted, so no DMA is left on the bounce buffer, and the worker recovers the
  *         device while the caller returns at once.
  * @param  lun: logical Unit Number
  * @param  address: sector address
  * @param  rx_buf: user buffer receiving the data of a READ, NULL for a WRITE
  * @param  tx_buf: user buffer holding the data of a WRITE, NULL for a READ
  * @param  length: number of sectors
  * @retval Status
  */
static int usbh_msc_xfer(u8 lun, u32 address, u8 *rx_buf, const u8 *tx_buf, u32 length)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	usbh_msc_lun_t *unit;
	usb_host_t *host;
	u32 timeout_ms;
	u32 end_ms;
	u32 done = 0U;
	u32 chunk;
	u32 offset;
	u32 gen = 0U;
	int ret = RTK_SUCCESS;

	if ((lun >= USBH_MSC_MAX_LUN) || ((rx_buf == NULL) && (tx_buf == NULL)) || (length == 0U)) {
		return -RTK_ERR_BADARG;
	}
	unit = &msc->unit[lun];

	/* The last block must have a 32-bit LBA (READ10/WRITE10), and the byte offset of the last
	   chunk in the user buffer must fit in u32. */
	if (((length - 1U) > (0xFFFFFFFFU - address)) ||
		((unit->capacity.block_size != 0U) && (length > (0xFFFFFFFFU / unit->capacity.block_size)))) {
		return -RTK_ERR_BADARG;
	}

	/* A LUN retired by a failed init or a failed Reset Recovery stays out until re-attach. */
	if (unit->retired != 0U) {
		return -RTK_ERR_IO;
	}

	host = msc->host;
	if ((host == NULL) || !usbh_dev_is_ready(host)) {
		return RTK_FAIL;
	}

	if ((msc->bulk_in.pipe_num == 0U) || (msc->bulk_out.pipe_num == 0U)) {
		return -RTK_ERR_IO;
	}

	/* Saturate below 2^31 ms, the span the end time comparison handles */
	timeout_ms = (length >= (0x7FFFFFFFU / MSC_CMD_TIMEOUT_PER_BLOCK_MS)) ? 0x7FFFFFFFU : (length * MSC_CMD_TIMEOUT_PER_BLOCK_MS);

	usb_os_enter_critical();
	if ((msc->open == 0U) || (msc->host == NULL)) {
		ret = RTK_FAIL;
	} else if (msc->state != MSC_IDLE) {
		ret = -RTK_ERR_BUSY;
	} else {
		msc->state = MSC_BUSY;
		msc->users++;
		msc->current_lun = lun;
		gen = msc->gen;
	}
	usb_os_exit_critical();

	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* A command owner of a previous device may still be leaving: only once it has, may cmd_gen change */
	usb_os_lock(msc->hbot.cmd_lock);
	usb_os_enter_critical();
	if ((msc->gen == gen) && (msc->host != NULL)) {
		msc->hbot.cmd_gen = gen;
		msc->hbot.cmd_host = msc->host;
	} else {
		ret = RTK_FAIL;
	}
	usb_os_exit_critical();

	if (ret != RTK_SUCCESS) {
		/* Detached meanwhile: attach or detach reset the state for the next device */
		goto exit_unlock;
	}

	/* Only a REQUEST SENSE of this command may fill it, so the caller never reads stale sense */
	usb_os_memset((void *)&unit->sense, 0, sizeof(unit->sense));
	end_ms = usb_os_get_timestamp_ms() + timeout_ms;

	while ((ret == RTK_SUCCESS) && (done < length)) {
		chunk = usbh_msc_chunk_blocks(msc, lun, length - done);
		/* Below length * block_size, which the check above keeps in u32 */
		offset = done * unit->capacity.block_size;
		if (rx_buf != NULL) {
			ret = usbh_msc_scsi_read(msc, lun, address + done, &rx_buf[offset], chunk, end_ms);
		} else {
			ret = usbh_msc_scsi_write(msc, lun, address + done, &tx_buf[offset], chunk, end_ms);
		}
		if (ret == RTK_SUCCESS) {
			done += chunk;
		}
	}

	if (!usbh_msc_owns(msc)) {
		/* Detached or de-initialized meanwhile: the state belongs to the next device */
		ret = -RTK_ERR_IO;
	} else if (ret == RTK_SUCCESS) {
		unit->error = MSC_OK;
	} else if (ret == RTK_FAIL) {
		/* A failed command or a short read: fetch its sense data for the caller */
		ret = usbh_msc_scsi_request_sense(msc, lun, &unit->sense, end_ms);
		if (ret == RTK_SUCCESS) {
			ret = RTK_FAIL;
		} else if (ret != -RTK_ERR_TIMEOUT) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Device not ready\n");
			ret = RTK_FAIL;
		} else {
			/* Abandoned below */
		}
		unit->error = MSC_ERROR;
	} else if (ret == -RTK_ERR_BADARG) {
		/* Unusable block size, so no CBW was ever sent: BOT 6.7 has no case for a zero-length
		   READ10/WRITE10, the host must reject it locally */
		unit->error = MSC_ERROR;
		ret = RTK_FAIL;
	} else if (ret == -RTK_ERR_IO) {
		/* Reset Recovery failed: the command is lost, the device left alone as before */
		unit->error = MSC_ERROR;
		ret = RTK_FAIL;
	} else {
		/* Timed out */
	}

	usb_os_enter_critical();
	if (usbh_msc_owns(msc) && (msc->state == MSC_BUSY)) {
		msc->state = (ret == -RTK_ERR_TIMEOUT) ? MSC_RECOVER : MSC_IDLE;
	}
	usb_os_exit_critical();

	if ((ret == -RTK_ERR_TIMEOUT) && (msc->state == MSC_RECOVER)) {
		/* One line per abandoned command, then halt both bulk channels: from here on no DMA can
		   touch the bounce buffer, and no READ data is copied to the caller, so it may return.
		   Their toggles are reset as well, which matches the device once its halts are cleared. */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Cmd timeout, lun %d\n", lun);
		usbh_msc_reopen_pipe(msc, &msc->bulk_in);
		usbh_msc_reopen_pipe(msc, &msc->bulk_out);
		usbh_msc_post_job(msc, USBH_MSC_JOB_RECOVER, msc->hbot.cmd_gen);
	}

exit_unlock:
	usb_os_unlock(msc->hbot.cmd_lock);
	usb_os_enter_critical();
	msc->users--;
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Free what usbh_msc_init() allocated
  * @param  msc: Msc host handle
  * @retval None
  */
static void usbh_msc_free(usbh_msc_host_t *msc)
{
	if (msc->worker_sema != NULL) {
		usb_os_sema_delete(msc->worker_sema);
		msc->worker_sema = NULL;
	}
	if (msc->hbot.phase_sema != NULL) {
		usb_os_sema_delete(msc->hbot.phase_sema);
		msc->hbot.phase_sema = NULL;
	}
	if (msc->hbot.pipe_lock != NULL) {
		usb_os_lock_delete(msc->hbot.pipe_lock);
		msc->hbot.pipe_lock = NULL;
	}
	if (msc->hbot.cb_lock != NULL) {
		usb_os_lock_delete(msc->hbot.cb_lock);
		msc->hbot.cb_lock = NULL;
	}
	if (msc->hbot.cmd_lock != NULL) {
		usb_os_lock_delete(msc->hbot.cmd_lock);
		msc->hbot.cmd_lock = NULL;
	}

	/* hbot.pbuf only aliases hbot.data or hbot.bounce_buf, it owns no memory */
	msc->hbot.pbuf = NULL;
	usb_os_mfree((void *)msc->hbot.bounce_buf);
	msc->hbot.bounce_buf = NULL;
	msc->hbot.bounce_len = 0U;
	usb_os_mfree((void *)msc->max_lun_buf);
	msc->max_lun_buf = NULL;
	usb_os_mfree((void *)msc->hbot.data);
	msc->hbot.data = NULL;
	usb_os_mfree((void *)msc->hbot.csw);
	msc->hbot.csw = NULL;
	usb_os_mfree((void *)msc->hbot.cbw);
	msc->hbot.cbw = NULL;
}

/**
  * @brief  Ask the worker to leave and wait for it
  * @param  msc: Msc host handle
  * @retval None
  */
static void usbh_msc_worker_stop(usbh_msc_host_t *msc)
{
	if (msc->worker_alive != 0U) {
		msc->worker_exit = 1U;
		usb_os_sema_give(msc->worker_sema);
		while (msc->worker_alive != 0U) {
			usb_os_sleep_ms(1U);
		}
	}
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Run the BOT command set up in the CBW, see usbh_msc_scsi.h
  * @note   Command owner, not the host task. The completions chain CBW, data and CSW in the host task; a
  *         failed phase is resolved here: a failed data or CSW phase clears the halt of its endpoint and
  *         reads the CSW, once for the CSW (BOT 6.7.2); a phase error, a failed clear or a second CSW
  *         failure runs Reset Recovery (BOT 5.3.4) and re-issues the same CBW (BOT 6.3.3), until end_ms.
  * @param  msc: Msc host handle
  * @param  lun: Logical Unit Number
  * @param  end_ms: OS time in ms the command is abandoned at
  * @retval Status
  */
int usbh_msc_bot_cmd(usbh_msc_host_t *msc, u8 lun, u32 end_ms)
{
	usb_msc_bot_cbw_t *cbw = msc->hbot.cbw;
	usb_msc_bot_csw_state_t csw_status;
	usbh_pipe_t *pipe;
	u8 csw_only = 0U;
	int ret;

	cbw->field.dCBWSignature = USB_MSC_CBW_SIGN;
	cbw->field.bCBWLUN = lun;
	msc->hbot.csw_retried = 0U;

	for (;;) {
		if (csw_only == 0U) {
			cbw->field.dCBWTag = ++msc->hbot.tag_counter;
			/* Only a Data-In phase of this command sets it, so a STALLed or skipped one reads 0 */
			msc->hbot.rx_data_len = 0U;
		}
		ret = usbh_msc_bot_start(msc, csw_only);
		if (ret == RTK_SUCCESS) {
			ret = usbh_msc_bot_wait(msc, end_ms);
		} else if (!usbh_msc_owns(msc)) {
			return -RTK_ERR_IO;
		} else {
			/* The device may already hold the CBW: resynchronize through Reset Recovery */
			msc->hbot.err_phase = BOT_PHASE_CBW;
			ret = RTK_SUCCESS;
			msc->hbot.phase = BOT_PHASE_RESET;
		}
		if (ret != RTK_SUCCESS) {
			/* Timeout or a left device: stop the chain, the caller recovers the device */
			usbh_msc_bot_abort(msc);
			return ret;
		}

		csw_only = 0U;
		if (msc->hbot.phase == BOT_PHASE_DONE) {
			csw_status = usbh_msc_decode_csw();
			if (csw_status != BOT_CSW_PHASE_ERROR) {
				return (csw_status == BOT_CSW_CMD_PASSED) ? RTK_SUCCESS : RTK_FAIL;
			}
			/* BOT 6.3.3: PHASE_ERROR requires Reset Recovery */
		} else if (msc->hbot.phase == BOT_PHASE_ERROR) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "BOT phase %d err %d\n", msc->hbot.err_phase, msc->hbot.err_status);
			if ((msc->hbot.err_phase != BOT_PHASE_CSW) || (msc->hbot.csw_retried == 0U)) {
				/* BOT 6.7.2 / 6.7.3: clear the halt of the failed endpoint, then read the CSW; a
				   second CSW failure is resolved by Reset Recovery */
				if (msc->hbot.err_phase == BOT_PHASE_CSW) {
					msc->hbot.csw_retried = 1U;
				}
				if (msc->hbot.err_phase == BOT_PHASE_CBW) {
					pipe = &msc->bulk_out;
				} else if ((msc->hbot.err_phase == BOT_PHASE_CSW) || ((cbw->field.bmCBWFlags & USB_REQ_DIR_MASK) == USB_D2H)) {
					pipe = &msc->bulk_in;
				} else {
					pipe = &msc->bulk_out;
				}
				if (usbh_msc_clear_halt(msc, pipe) == RTK_SUCCESS) {
					csw_only = 1U;
					continue;
				}
			}
		} else {
			/* BOT_PHASE_RESET */
		}

		/* Reset Recovery, then re-issue the very same CBW, until end_ms. Once out of time the caller
		   recovers the device: a READ/WRITE caller is released at once, see usbh_msc_xfer(). */
		if ((s32)(end_ms - usb_os_get_timestamp_ms()) <= 0) {
			return -RTK_ERR_TIMEOUT;
		}
		if (usbh_msc_bot_recover(msc, 0U) != RTK_SUCCESS) {
			return -RTK_ERR_IO;
		}
		msc->hbot.csw_retried = 0U;
	}
}

/**
  * @brief  Check whether a LUN is ready
  * @param  lun: logical Unit Number
  * @retval true if the LUN is ready, false otherwise
  */
bool usbh_msc_is_unit_ready(u8 lun)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	usb_host_t *host;

	if (lun >= USBH_MSC_MAX_LUN) {
		return false;
	}

	/* Read once: a detach or deinit on another task may clear it between two reads */
	host = msc->host;
	if (host == NULL) {
		return false;
	}

	return ((usbh_dev_is_ready(host)) && (msc->unit[lun].error == MSC_OK));
}

/**
  * @brief  Get a LUN information
  * @param  lun: logical Unit Number
  * @param  info: logical Unit information
  * @retval Status
  */
int usbh_msc_get_lun_info(u8 lun, usbh_msc_lun_t *info)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	usb_host_t *host;

	if (info == NULL) {
		return -RTK_ERR_BADARG;
	}

	/* Read once: a detach or deinit on another task may clear it between two reads */
	host = msc->host;
	if (host == NULL) {
		return RTK_FAIL;
	}

	if ((usbh_dev_is_ready(host)) && (USBH_MSC_MAX_LUN > lun)) {
		usb_os_memcpy((void *)info, (const void *)&msc->unit[lun], sizeof(usbh_msc_lun_t));
		return RTK_SUCCESS;
	} else {
		return RTK_FAIL;
	}
}

/**
  * @brief  Performs a Read operation
  * @param  lun: logical Unit Number
  * @param  address: sector address
  * @param  pbuf: pointer to data
  * @param  length: number of sector to read
  * @retval Status
  */
int usbh_msc_read(u8 lun, u32 address, u8 *pbuf, u32 length)
{
	if (pbuf == NULL) {
		return -RTK_ERR_BADARG;
	}

	return usbh_msc_xfer(lun, address, pbuf, NULL, length);
}

/**
  * @brief  Performs a Write operation.
  * @param  lun: logical Unit Number
  * @param  address: sector address
  * @param  pbuf: pointer to data
  * @param  length: number of sector to write
  * @retval Status
  */
int usbh_msc_write(u8 lun, u32 address, const u8 *pbuf, u32 length)
{
	if (pbuf == NULL) {
		return -RTK_ERR_BADARG;
	}

	return usbh_msc_xfer(lun, address, NULL, pbuf, length);
}

/**
  * @brief  Init MSC class
  * @param  cb: User callback
  * @param  cfg: Class configuration
  * @retval Status
  */
int usbh_msc_init(const usbh_msc_cb_t *cb, const usbh_msc_config_t *cfg)
{
	int ret;
	usbh_msc_host_t *msc = &usbh_msc_host;
	u32 buf_size;

	if ((cb == NULL) || (cfg == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	/* Whole blocks of any accepted block size, and one channel transfer at full speed */
	buf_size = (cfg->buf_size != 0U) ? cfg->buf_size : USBH_MSC_DEFAULT_BUF_SIZE;
	if ((buf_size == 0U) || (buf_size > USBH_MSC_MAX_BUF_SIZE) || ((buf_size % USBH_MSC_MAX_BLOCK_SIZE) != 0U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Bad buf size %u\n", buf_size);
		return -RTK_ERR_BADARG;
	}

	/* A second init would leak the buffers and register the driver twice */
	if (msc->hbot.cbw != NULL) {
		return -RTK_ERR_BUSY;
	}

	msc->cb = cb;

	/* Each bulk pipe carries one transfer the core drives, see usbh_msc_bot_submit(). BOT sends
	 * no ZLP after an N*MPS phase, Ref BOT 5.1: USBH_XFER_ZLP stays clear. */
	msc->bulk_in_xfer.pipe = &msc->bulk_in;
	msc->bulk_in_xfer.complete = usbh_msc_bulk_done;
	msc->bulk_out_xfer.pipe = &msc->bulk_out;
	msc->bulk_out_xfer.complete = usbh_msc_bulk_done;
	msc->hbot.tag_counter = USB_BOT_CBW_TAG;

	ret = -RTK_ERR_NOMEM;
	msc->hbot.cbw = usb_os_malloc(USB_MSC_CBW_LEN);
	msc->hbot.csw = usb_os_malloc(USBH_BOT_CSW_BUF_LENGTH);
	msc->hbot.data = usb_os_malloc(USBH_BOT_DATA_LENGTH);
	/* GetMaxLUN returns one byte, but its data stage reserves a whole EP0 packet */
	msc->max_lun_buf = usb_os_malloc(USB_MAX_EP0_SIZE);
	msc->hbot.bounce_buf = usb_os_malloc(buf_size);
	if ((msc->hbot.cbw == NULL) || (msc->hbot.csw == NULL) || (msc->hbot.data == NULL) || (msc->max_lun_buf == NULL) ||
		(msc->hbot.bounce_buf == NULL)) {
		goto exit_free;
	}
	msc->hbot.bounce_len = buf_size;

	if ((usb_os_sema_create(&(msc->hbot.phase_sema)) != RTK_SUCCESS) || (usb_os_sema_create(&(msc->worker_sema)) != RTK_SUCCESS) ||
		(usb_os_lock_create(&(msc->hbot.cmd_lock)) != RTK_SUCCESS) || (usb_os_lock_create(&(msc->hbot.pipe_lock)) != RTK_SUCCESS) ||
		(usb_os_lock_create(&(msc->hbot.cb_lock)) != RTK_SUCCESS)) {
		goto exit_free;
	}

	/* Set before task creation: the new task may not run at once, and an exit asked for before would be
	   overwritten by its own startup */
	msc->worker_alive = 1U;
	msc->worker_exit = 0U;
	if (rtos_task_create(&(msc->worker_task), "usbh_msc_worker", usbh_msc_worker_thread, NULL, USBH_MSC_WORKER_STACK_SIZE,
						 USBH_MSC_WORKER_PRIORITY) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create worker fail\n");
		msc->worker_alive = 0U;
		ret = RTK_FAIL;
		goto exit_free;
	}

	msc->state = MSC_INIT;
	msc->open = 1U;
	ret = usbh_class_register(&usbh_msc_driver);
	if (ret != RTK_SUCCESS) {
		msc->open = 0U;
		usbh_msc_worker_stop(msc);
		goto exit_free;
	}
	return ret;

exit_free:
	usbh_msc_free(msc);
	return ret;
}

/**
  * @brief  Deinit MSC class
  */
void usbh_msc_deinit(void)
{
	usbh_msc_host_t *msc = &usbh_msc_host;
	usb_host_t *host;

	/* First, before anything is freed: on RTK_SUCCESS no attach/setup/detach of this class runs
	 * any more, neither does a transfer completion, and an EP0 request it left in flight is
	 * halted. Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_msc_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

	/* Close the gate, then make every command owner stale and wake it: it leaves without touching
	   the pipes. Waited out without a bound, freeing before it left would be a use after free. */
	usb_os_lock(msc->hbot.pipe_lock);
	usb_os_enter_critical();
	/* Read after the unregister: an attach the host task finished while it waited set it */
	host = msc->host;
	msc->open = 0U;
	msc->gen++;
	msc->host = NULL;
	msc->state = MSC_INIT;
	msc->job = 0U;
	msc->hbot.phase = BOT_PHASE_ABORTED;
	usb_os_exit_critical();
	usb_os_unlock(msc->hbot.pipe_lock);
	usb_os_sema_give(msc->hbot.phase_sema);
	/* usbh_class_unregister() above waited out every bulk completion, so only the users are left */
	while (msc->users != 0U) {
		usb_os_sleep_ms(1U);
	}
	usbh_msc_worker_stop(msc);

	/* No detach follows a deinit while attached: close what attach opened */
	if (msc->bulk_in.pipe_num != 0U) {
		usbh_pipe_close(host, &msc->bulk_in);
	}
	if (msc->bulk_out.pipe_num != 0U) {
		usbh_pipe_close(host, &msc->bulk_out);
	}

	usbh_msc_free(msc);
	msc->cb = NULL;
}
