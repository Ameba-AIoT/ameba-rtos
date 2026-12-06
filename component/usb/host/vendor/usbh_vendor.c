/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_vendor.h"
#include "usbh.h"

/* Private defines -----------------------------------------------------------*/

#define VENDOR_XFER_MAX_TIMEOUT_TICK    100
/* Polls an INTR transfer may stay unanswered before it fails */
#define VENDOR_INTR_RETRY_MAX_CNT       10U

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int usbh_vendor_attach(usb_host_t *host);
static void usbh_vendor_detach(usb_host_t *host);
static int usbh_vendor_setup(usb_host_t *host);
static void usbh_vendor_deinit_all_xfer(void);
static void usbh_vendor_isoc_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_vendor_rx_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_vendor_tx_done(usb_host_t *host, usbh_xfer_t *xfer);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "VEN";

/* USB vendor device identification */
static const usbh_dev_id_t vendor_devs[] = {
	{
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO,
		.bInterfaceClass = VENDOR_CLASS_CODE,
		.bInterfaceSubClass = VENDOR_SUBCLASS_CODE,
		.bInterfaceProtocol = VENDOR_PROTOCOL,
	},
	{
	},
};

/* USB Host vendor class driver */
static const usbh_class_driver_t usbh_vendor_driver = {
	.id_table = vendor_devs,
	.attach = usbh_vendor_attach,
	.detach = usbh_vendor_detach,
	.setup = usbh_vendor_setup,
};

static usbh_vendor_host_t usbh_vendor_host;

static const char *const TEXT_CTRL = "CTRL";
static const char *const TEXT_BULK = "BULK";
static const char *const TEXT_INTR = "INTR";
static const char *const TEXT_ISOC = "ISOC";

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Get transfer type text.
  * @param  ep_type: Endpoint transfer type, `USB_CH_EP_TYPE_XXX`.
  * @retval The type text.
  */
static const char *usbh_vendor_get_xfer_type_text(u8 ep_type)
{
	const char *text = NULL;

	switch (ep_type) {
	case USB_CH_EP_TYPE_CTRL:
		text = TEXT_CTRL;
		break;
	case USB_CH_EP_TYPE_BULK:
		text = TEXT_BULK;
		break;
	case USB_CH_EP_TYPE_INTR:
		text = TEXT_INTR;
		break;
	case USB_CH_EP_TYPE_ISOC:
		text = TEXT_ISOC;
		break;
	default:
		break;
	}

	return text;
}

/**
  * @brief  Get endpoint details.
  * @note   The class owns one pipe per transfer type and direction. A second endpoint of the
  *         same kind is skipped: opening it would overwrite the first pipe's handle and leak
  *         the host channel already bound to it until the device is unplugged.
  * @param  host: Host handle.
  * @param  intf: Interface descriptor.
  * @retval Status.
  */
static int usbh_vendor_get_endpoints(usb_host_t *host, usbh_itf_desc_t *intf)
{
	u32 tmp = 0;
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_ep_desc_t *ep_desc;
	usbh_vendor_xfer_t *xfer;
	u8 ep_type;
	u8 ep_in;
	const char *xfer_type;

	for (tmp = 0; tmp < intf->bNumEndpoints; tmp++) {
		ep_desc = &intf->ep_desc_array[tmp];
		ep_type = ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK;
		ep_in = USB_EP_IS_IN(ep_desc->bEndpointAddress);
		xfer_type = usbh_vendor_get_xfer_type_text(ep_type);
		xfer = NULL;

		switch (ep_type) {
		case USB_CH_EP_TYPE_BULK:
			xfer = (ep_in != 0U) ? &vendor->bulk_in_xfer : &vendor->bulk_out_xfer;
			break;
		case USB_CH_EP_TYPE_INTR:
			xfer = (ep_in != 0U) ? &vendor->intr_in_xfer : &vendor->intr_out_xfer;
			break;
		case USB_CH_EP_TYPE_ISOC:
			xfer = (ep_in != 0U) ? &vendor->isoc_in_xfer : &vendor->isoc_out_xfer;
			break;
		default:
			break;
		}

		if (xfer == NULL) {
			continue;
		}

		if (xfer->pipe.pipe_num != 0U) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Skip extra %s EP%02x\n", xfer_type, ep_desc->bEndpointAddress);
			continue;
		}

		if (usbh_pipe_open(host, &xfer->pipe, ep_desc, &usbh_vendor_driver) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Open %s pipe fail\n", xfer_type);
			usbh_vendor_deinit_all_xfer();
			return -RTK_ERR_BADARG;
		}
		/* BUSY budget of a BULK transfer, and poll period of a NAKed INTR one when longer than bInterval */
		xfer->pipe.max_timeout_tick = VENDOR_XFER_MAX_TIMEOUT_TICK;
		xfer->xfer.pipe = &xfer->pipe;
		xfer->xfer.priv = xfer;
		if (ep_type == USB_CH_EP_TYPE_ISOC) {
			xfer->xfer.complete = usbh_vendor_isoc_done;
			xfer->xfer.flags = USBH_XFER_CB_IN_ISR;
		} else {
			xfer->xfer.complete = (ep_in != 0U) ? usbh_vendor_rx_done : usbh_vendor_tx_done;
			/* An N*MPS BULK OUT ends with a ZLP */
			xfer->xfer.flags = USBH_XFER_ZLP;
		}
		if (ep_type == USB_CH_EP_TYPE_INTR) {
			/* Polled every VENDOR_XFER_MAX_TIMEOUT_TICK or bInterval, whichever is longer, in host ticks of
			 * 125 us at HS and 1 ms otherwise */
			xfer->xfer.timeout_ms = VENDOR_INTR_RETRY_MAX_CNT * MAX(MAX((u32)xfer->pipe.ep_interval, VENDOR_XFER_MAX_TIMEOUT_TICK) /
									((usbh_dev_get_speed(host) == USB_SPEED_HIGH) ? 8U : 1U), 1U);
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "%s EP%02x MPS %d intv %d\n", xfer_type, xfer->pipe.ep_addr, xfer->pipe.ep_mps, xfer->pipe.ep_interval);
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Release a transfer claimed by the API.
  * @note   Taken under the critical section so the stores that finished the transfer are
  *         visible to a caller on the other core before it can claim the pipe again.
  * @param  xfer: Transfer structure.
  * @retval None.
  */
static void usbh_vendor_release(usbh_vendor_xfer_t *xfer)
{
	usb_os_enter_critical();
	xfer->busy = 0U;
	usb_os_exit_critical();
}

#if USBH_VENDOR_DEBUG
/**
  * @brief  Dump buffer contents.
  * @note   Only called from task context, refer to usbh_vendor_report_finish.
  * @param  buf: Data buffer.
  * @param  len: Buffer length.
  * @retval None.
  */
static void usbh_vendor_dump_buf(u8 *buf, u32 len)
{
	u32 i;

	for (i = 0; i < len;) {
		if (i + 10 <= len) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "%3d %3d %3d %3d %3d %3d %3d %3d %3d %3d\n", buf[i], buf[i + 1], buf[i + 2], buf[i + 3],
					 buf[i + 4], buf[i + 5], buf[i + 6], buf[i + 7], buf[i + 8], buf[i + 9]);
			i += 10;
		} else {
			for (; i < len; i++) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "0x%x ", buf[i]);
			}
			RTK_LOGS(TAG, RTK_LOG_INFO, "\n");
			break;
		}
	}
}

/**
  * @brief  Report a finished ISOC test loop.
  * @note   Called from usbh_vendor_start_xfer() (task context) only, before the next run of the pipe. An ISOC loop finishes in
  *         usbh_vendor_isoc_done(), an ISR callback which must not do lengthy work: one buffer dump
  *         is count/10 UART lines and would block the USB ISR for tens of ms at 115200
  *         baud, losing SOF/channel interrupts and wedging the in-flight pipes.
  *         So the finish only latches xfer_done and the logging happens here. A new run of the
  *         same pipe is refused until then, so the dumped test_buf can not be swapped under it.
  * @param  xfer: Pipe xfer
  * @retval None
  */
static void usbh_vendor_report_finish(usbh_vendor_xfer_t *xfer)
{
	usbh_pipe_t *pipe = &xfer->pipe;
	u8 done;

	usb_os_enter_critical();
	done = xfer->xfer_done;
	usb_os_exit_critical();
	if (done == 0U) {
		return;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "ISOC %s test finish %d/%d: \n", (pipe->ep_is_in ? ("IN") : ("OUT")), xfer->xfer_cnt, xfer->xfer_max_cnt);
	usbh_vendor_dump_buf(xfer->test_buf, xfer->xfer_max_cnt);

	usb_os_enter_critical();
	xfer->xfer_done = 0U;
	usb_os_exit_critical();
}
#endif /* USBH_VENDOR_DEBUG */

/**
  * @brief  Deinitialize transfer.
  * @param  host: USB host structure.
  * @param  xfer: Transfer structure.
  * @retval None.
  */
static void usbh_vendor_deinit_xfer(usb_host_t *host, usbh_vendor_xfer_t *xfer)
{
	usbh_pipe_t *pipe = &xfer->pipe;

	if ((pipe->pipe_num != 0U) && (host != NULL)) {
		usbh_pipe_close(host, pipe);
	}

	xfer->xfer_cnt = 0;
	xfer->xfer_max_cnt = 0;
	xfer->busy = 0U;
#if USBH_VENDOR_DEBUG
	usb_os_mfree((void *)xfer->test_buf);
	xfer->test_buf = NULL;
	xfer->xfer_done = 0;
#endif
}

/**
  * @brief  Leave the transfer state ahead of a teardown.
  * @note   Taken under the critical section, so an ISOC completion running on another core sees
  *         IDLE once this returns and submits no further transfer; usbh_pipe_close() then waits it
  *         out before the buffers are released.
  * @retval None.
  */
static void usbh_vendor_stop_xfer(void)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;

	usb_os_enter_critical();
	vendor->state = VENDOR_STATE_IDLE;
	usb_os_exit_critical();
}

/**
  * @brief  Attach callback.
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_vendor_attach(usb_host_t *host)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_itf_t *itf_data;
	usbh_dev_id_t dev_id = {0,};
	int status;

	dev_id.bInterfaceClass = VENDOR_CLASS_CODE;
	dev_id.bInterfaceSubClass = VENDOR_SUBCLASS_CODE;
	dev_id.bInterfaceProtocol = VENDOR_PROTOCOL;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	/* Get interface index */
	itf_data = usbh_desc_find_itf(host, &dev_id);

	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get itf desc fail\n");

		return -RTK_ERR_BADARG;
	} else {
		vendor->host = host;

		/* Get data in/out endpoints. An endpoint the interface lacks keeps pipe_num 0,
		 * which the transfer API rejects, so a missing endpoint fails at the call.
		 * Only alternate setting 0 is used: the usbd_vendor peer puts every endpoint there,
		 * and SET_CONFIGURATION already left the interface on it (USB 2.0 9.4.5), so no
		 * SET_INTERFACE is sent. A device streaming on another alternate setting only is not
		 * supported. */
		status = usbh_vendor_get_endpoints(host, itf_data->itf_desc_array);
		if (status != RTK_SUCCESS) {
			vendor->host = NULL;
			return status;
		}

		/* No transfer is submitted before attach() returns, so no ISR can see the transfer state yet */
		vendor->state = VENDOR_STATE_XFER;

		if ((vendor->cb != NULL) && (vendor->cb->attached != NULL)) {
			vendor->cb->attached();
		}
		return RTK_SUCCESS;
	}
}

/**
  * @brief  Deinit all xfer.
  * @param  None.
  * @retval None.
  */
static void usbh_vendor_deinit_all_xfer(void)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usb_host_t *host = vendor->host;

	usbh_vendor_deinit_xfer(host, &vendor->isoc_in_xfer);
	usbh_vendor_deinit_xfer(host, &vendor->isoc_out_xfer);
	usbh_vendor_deinit_xfer(host, &vendor->bulk_in_xfer);
	usbh_vendor_deinit_xfer(host, &vendor->bulk_out_xfer);
	usbh_vendor_deinit_xfer(host, &vendor->intr_in_xfer);
	usbh_vendor_deinit_xfer(host, &vendor->intr_out_xfer);
}

/**
  * @brief  Detach callback.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_vendor_detach(usb_host_t *host)
{
	UNUSED(host);
	usbh_vendor_host_t *vendor = &usbh_vendor_host;

	usbh_vendor_stop_xfer();

	usbh_vendor_deinit_all_xfer();
	vendor->host = NULL;

	if ((vendor->cb != NULL) && (vendor->cb->detached != NULL)) {
		vendor->cb->detached();
	}
}

/**
  * @brief  Standard control requests handling callback
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_vendor_setup(usb_host_t *host)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;

	UNUSED(host);

	if ((vendor->cb != NULL) && (vendor->cb->setup != NULL)) {
		vendor->cb->setup();
	}

	return RTK_SUCCESS;
}

/**
  * @brief  ISOC IN/OUT completion, one service interval of the test loop
  * @note   Channel ISR: no blocking, allocation or logging. ISOC has no handshake and no retry,
  *         Ref USB 2.0 5.6.4: a failed interval is counted as lost and the loop goes on, the core
  *         issuing the next transfer bInterval after this one. The OUT payload of a later interval
  *         is the loop index, so the device side can check the order.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_vendor_isoc_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_vendor_xfer_t *isoc_xfer = (usbh_vendor_xfer_t *)xfer->priv;
	u8 is_in = xfer->pipe->ep_is_in;

#if USBH_VENDOR_DEBUG
	if (isoc_xfer->xfer_cnt < isoc_xfer->xfer_max_cnt) {
		/* A 0-byte packet is a valid ISOC result and records 0, a lost one 0xFF */
		if (xfer->status != RTK_SUCCESS) {
			isoc_xfer->test_buf[isoc_xfer->xfer_cnt] = 0xFFU;
		} else if ((is_in != 0U) && (xfer->actual_len == 0U)) {
			isoc_xfer->test_buf[isoc_xfer->xfer_cnt] = 0U;
		} else {
			isoc_xfer->test_buf[isoc_xfer->xfer_cnt] = xfer->buf[0];
		}
	}
#endif
	isoc_xfer->xfer_cnt++;

	if ((vendor->state == VENDOR_STATE_XFER) && (isoc_xfer->xfer_cnt < isoc_xfer->xfer_max_cnt)) {
		if (is_in == 0U) {
			usb_os_memset((void *)xfer->buf, (u8)(isoc_xfer->xfer_cnt & 0xFFU), xfer->len);
		}
		if (usbh_xfer_submit(host, xfer) == RTK_SUCCESS) {
			return;
		}
	}

	/* Loop done, or stopped by a detach or a refused submit */
#if USBH_VENDOR_DEBUG
	usb_os_enter_critical();
	isoc_xfer->xfer_done = 1U;
	usb_os_exit_critical();
	/* Logging is forbidden here: the next usbh_vendor_start_xfer() of the pipe reports the finished loop */
#endif
	usbh_vendor_release(isoc_xfer);
	if (vendor->cb == NULL) {
		return;
	}
	if (is_in != 0U) {
		if (vendor->cb->received != NULL) {
			vendor->cb->received(USB_CH_EP_TYPE_ISOC, NULL, 0, RTK_SUCCESS);
		}
	} else if (vendor->cb->transmitted != NULL) {
		vendor->cb->transmitted(USB_CH_EP_TYPE_ISOC);
	}
}

/**
  * @brief  BULK/INTR IN completion
  * @note   Host task. A BULK IN filling an N*MPS request is ended by a ZLP, Ref USB 2.0 5.8.3: its
  *         data is reported first, then the ZLP is received into the same buffer and reported as
  *         the end of the transfer.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_vendor_rx_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_vendor_xfer_t *in_xfer = (usbh_vendor_xfer_t *)xfer->priv;
	u8 ep_type = xfer->pipe->ep_type;
	/* Latched before the pipe is released: the next caller may then re-arm the xfer */
	u8 *buf = xfer->buf;
	u32 len = xfer->actual_len;
	int status = xfer->status;

	if (status == RTK_SUCCESS) {
		if ((ep_type == USB_CH_EP_TYPE_BULK) && (xfer->len != 0U) && (len == xfer->len) && ((len % xfer->pipe->ep_mps) == 0U)) {
			if ((vendor->cb != NULL) && (vendor->cb->received != NULL)) {
				vendor->cb->received(ep_type, buf, len, status);
			}
			xfer->len = 0U;
			status = usbh_xfer_submit(host, xfer);
			if (status == RTK_SUCCESS) {
				return;
			}
		} else {
			in_xfer->xfer_cnt++;
			usbh_vendor_release(in_xfer);
			if ((vendor->cb != NULL) && (vendor->cb->received != NULL)) {
				vendor->cb->received(ep_type, buf, len, status);
			}
			return;
		}
	}

	/* Report once and free the pipe, the caller decides whether to try again. The user sees
	 * RTK_FAIL as before, the log tells the cause. */
	RTK_LOGS(TAG, RTK_LOG_ERROR, "%s RX fail %d\n", usbh_vendor_get_xfer_type_text(ep_type), status);
	usbh_vendor_release(in_xfer);
	if ((vendor->cb != NULL) && (vendor->cb->received != NULL)) {
		vendor->cb->received(ep_type, NULL, 0, RTK_FAIL);
	}
}

/**
  * @brief  BULK/INTR OUT completion
  * @note   Host task. The core already ended an N*MPS BULK OUT with a ZLP.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_vendor_tx_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_vendor_xfer_t *out_xfer = (usbh_vendor_xfer_t *)xfer->priv;
	u8 ep_type = xfer->pipe->ep_type;

	UNUSED(host);

	if (xfer->status == RTK_SUCCESS) {
		out_xfer->xfer_cnt++;
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s TX fail %d\n", usbh_vendor_get_xfer_type_text(ep_type), xfer->status);
	}

	/* The sender is released either way */
	usbh_vendor_release(out_xfer);
	if ((vendor->cb != NULL) && (vendor->cb->transmitted != NULL)) {
		vendor->cb->transmitted(ep_type);
	}
}

/**
  * @brief  Start a transfer loop on one pipe
  * @note   The check and the claim are one step under the critical section: two callers,
  *         possibly on different cores, could otherwise both see the pipe free and overwrite
  *         each other's buffer. The pipe stays claimed until its completion is reported.
  * @param  xfer: Pipe xfer
  * @param  buf: Data buffer
  * @param  len: Data length
  * @param  count: ISOC service intervals to move, ignored for BULK and INTR
  * @retval RTK_SUCCESS when started, -RTK_ERR_BADARG for a bad argument, a buffer not cache line
  *         aligned or an endpoint the device does not have, -RTK_ERR_BUSY while the pipe is still
  *         in use or no device is attached
  */
static int usbh_vendor_start_xfer(usbh_vendor_xfer_t *xfer, u8 *buf, u32 len, u32 count)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usb_host_t *host = vendor->host;
	usbh_pipe_t *pipe = &xfer->pipe;
	u32 buf_len;
	u32 isoc_max;
	int ret = -RTK_ERR_BUSY;

	/* An unopened pipe has pipe_num 0, which is EP0: arming it would never complete */
	if ((host == NULL) || (buf == NULL) || (pipe->pipe_num == 0U)) {
		return -RTK_ERR_BADARG;
	}

	/* The HAL would only fail the DMA later, on every loop, as an opaque transfer error */
	if (!USB_IS_MEM_DMA_ALIGNED(buf)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Buf unaligned\n");
		return -RTK_ERR_BADARG;
	}

	if ((pipe->ep_type == USB_CH_EP_TYPE_ISOC) && (count == 0U)) {
		return -RTK_ERR_BADARG;
	}

	if (pipe->ep_is_in != 0U) {
		buf_len = len;
		/* The controller receives whole packets, each adjusted to the DWORD boundary: ask for no
		 * more than the packets that fit in buf */
		len = usb_get_max_payload_len(buf_len, pipe->ep_mps);
		if (len == 0U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "RX buf %u < mps %u\n", buf_len, pipe->ep_mps);
			return -RTK_ERR_BADARG;
		}
	} else {
		buf_len = 0U;
	}

	/* One ISOC transfer is one service interval, of up to ep_trans packets at HS and of a single
	 * packet otherwise, Ref USB 2.0 5.6.3: a longer request is cut to it in both directions */
	if (pipe->ep_type == USB_CH_EP_TYPE_ISOC) {
		isoc_max = (u32)pipe->ep_mps * pipe->ep_trans;
		if (len > isoc_max) {
			len = isoc_max;
		}
	}

#if USBH_VENDOR_DEBUG
	usbh_vendor_report_finish(xfer);
#endif

	usb_os_enter_critical();
	if ((vendor->state == VENDOR_STATE_XFER) && (xfer->busy == 0U) && usbh_pipe_is_idle(pipe)
#if USBH_VENDOR_DEBUG
		&& (xfer->xfer_done == 0U)
#endif
	   ) {
		xfer->busy = 1U;
		ret = RTK_SUCCESS;
	}
	usb_os_exit_critical();
	if (ret != RTK_SUCCESS) {
		return ret;
	}

#if USBH_VENDOR_DEBUG
	if (pipe->ep_type == USB_CH_EP_TYPE_ISOC) {
		/* test_buf holds one verification byte per loop, so count is also its size. */
		usb_os_mfree((void *)xfer->test_buf);
		xfer->test_buf = (u8 *)usb_os_malloc(count);
		if (xfer->test_buf == NULL) {
			usbh_vendor_release(xfer);
			return -RTK_ERR_BUSY;
		}
	}
#endif

	usb_os_enter_critical();
	if (vendor->state != VENDOR_STATE_XFER) {
		/* Detached while the claim was being prepared */
		xfer->busy = 0U;
		ret = -RTK_ERR_BUSY;
	} else {
		xfer->xfer_max_cnt = count;
		/* Per-run state: the loop index doubles as the test_buf subscript, so it must restart at 0
		 * together with the freshly sized buffer */
		xfer->xfer_cnt = 0;
	}
	usb_os_exit_critical();

	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* The core ends an N*MPS BULK OUT with a ZLP; an ISOC loop goes on from its completion */
	xfer->xfer.buf = buf;
	xfer->xfer.len = len;
	xfer->xfer.buf_len = buf_len;
	ret = usbh_xfer_submit(host, &xfer->xfer);
	if (ret != RTK_SUCCESS) {
		usbh_vendor_release(xfer);
	}

	return ret;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Init vendor class
  * @param  cb: User callback
  * @retval Status
  */
int usbh_vendor_init(const usbh_vendor_cb_t *cb)
{
	int ret = RTK_SUCCESS;
	usbh_vendor_host_t *vendor = &usbh_vendor_host;

	if (cb == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	/* cb is only set by a successful init and cleared by deinit: a second init would wipe the pipes
	   still bound to host channels and register the driver twice */
	if (vendor->cb != NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Already init\n");
		return -RTK_ERR_BADARG;
	}

	usb_os_memset((void *)vendor, 0x00, sizeof(usbh_vendor_host_t));
	vendor->cb = cb;
	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "User init err %d\n", ret);
			vendor->cb = NULL;
			return ret;
		}
	}

	ret = usbh_class_register(&usbh_vendor_driver);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Register class fail %d\n", ret);
		if (cb->deinit != NULL) {
			cb->deinit();
		}
		vendor->cb = NULL;
		return ret;
	}

	return ret;
}

/**
  * @brief  Deinit vendor class
  */
void usbh_vendor_deinit(void)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;

	/* First, before anything is freed: on RTK_SUCCESS no attach/setup/detach of this
	 * class runs any more and an EP0 request it left in flight is halted; an ISOC completion
	 * still running on another core is waited out by usbh_pipe_close(). Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_vendor_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

	if ((vendor->cb != NULL) && (vendor->cb->deinit != NULL)) {
		vendor->cb->deinit();
	}
	usbh_vendor_stop_xfer();

	usbh_vendor_deinit_all_xfer();
	vendor->host = NULL;
	vendor->cb = NULL;
}

/**
  * @brief  Start to transfer bulk data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval Status
  */
int usbh_vendor_bulk_transmit(u8 *buf, u32 len)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	return usbh_vendor_start_xfer(&vendor->bulk_out_xfer, buf, len, 1U);
}

/**
  * @brief  Start to receive bulk data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval Status
  */
int usbh_vendor_bulk_receive(u8 *buf, u32 len)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	return usbh_vendor_start_xfer(&vendor->bulk_in_xfer, buf, len, 1U);
}

/**
  * @brief  Start to transfer intr data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval Status
  */
int usbh_vendor_intr_transmit(u8 *buf, u32 len)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	return usbh_vendor_start_xfer(&vendor->intr_out_xfer, buf, len, 1U);
}

/**
  * @brief  Start to receive intr data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval Status
  */
int usbh_vendor_intr_receive(u8 *buf, u32 len)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	return usbh_vendor_start_xfer(&vendor->intr_in_xfer, buf, len, 1U);
}

/**
  * @brief  Start to transfer ISOC data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @param  count: Number of service intervals to move, one packet each
  * @retval Status
  */
int usbh_vendor_isoc_transmit(u8 *buf, u32 len, u32 count)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	return usbh_vendor_start_xfer(&vendor->isoc_out_xfer, buf, len, count);
}

/**
  * @brief  Start to receive ISOC data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @param  count: Number of service intervals to move, one packet each
  * @retval Status
  */
int usbh_vendor_isoc_receive(u8 *buf, u32 len, u32 count)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	return usbh_vendor_start_xfer(&vendor->isoc_in_xfer, buf, len, count);
}

/**
  * @brief  Get the BULK IN max packet size
  * @retval Max packet size
  */
u16 usbh_vendor_get_bulk_ep_mps(void)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_vendor_xfer_t *xfer = &vendor->bulk_in_xfer;
	return xfer->pipe.ep_mps;
}

/**
  * @brief  Get the INTR IN max packet size
  * @retval Max packet size
  */
u16 usbh_vendor_get_intr_ep_mps(void)
{
	usbh_vendor_host_t *vendor = &usbh_vendor_host;
	usbh_vendor_xfer_t *xfer = &vendor->intr_in_xfer;
	return xfer->pipe.ep_mps;
}
