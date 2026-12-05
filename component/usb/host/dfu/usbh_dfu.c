/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_dfu.h"

/* Private defines -----------------------------------------------------------*/

/* DFU 1.0 Functional Descriptor length: the DFU 1.1 one without bcdDFUVersion */
#define USBH_DFU_FUNC_DESC_SIZE_V10         7U

/* Private types -------------------------------------------------------------*/

/* Step of a download or upload, run in its caller thread by usbh_dfu_run() */
typedef enum {
	USBH_DFU_STEP_GET_STATUS = 0,      /* Issuing DFU_GETSTATUS to query device state */
	USBH_DFU_STEP_CLR_STATUS,          /* Issuing DFU_CLRSTATUS to clear an error */
	USBH_DFU_STEP_RECOVER,             /* Issuing DFU_ABORT to return a device left mid-transfer to dfuIDLE */
	USBH_DFU_STEP_DNLOAD_BLOCK,        /* Fetching a block from the application and sending DFU_DNLOAD */
	USBH_DFU_STEP_DNLOAD_FINAL,        /* Sending the zero-length DFU_DNLOAD to signal end-of-firmware */
	USBH_DFU_STEP_MANIFEST_POLL,       /* Polling via GETSTATUS until the device finishes manifesting */
	USBH_DFU_STEP_UPLOAD_BLOCK,        /* Issuing DFU_UPLOAD to receive one block from the device */
} usbh_dfu_step_t;

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int usbh_dfu_attach(usb_host_t *host);
static void usbh_dfu_detach(usb_host_t *host);
static int usbh_dfu_setup(usb_host_t *host);
static int usbh_dfu_ctrl_request(usb_host_t *host, u8 bm_request_type, u8 request, u16 value, u8 *buf, u16 len, u32 *rx_len);
static int usbh_dfu_req_getstatus(usb_host_t *host, u32 *rx_len);
static int usbh_dfu_req_clrstatus(usb_host_t *host);
static int usbh_dfu_req_dnload(usb_host_t *host, u16 block_num, u8 *buf, u16 len);
static int usbh_dfu_req_upload(usb_host_t *host, u16 block_num, u8 *buf, u16 len, u32 *rx_len);
static int usbh_dfu_req_abort(usb_host_t *host);
static int usbh_dfu_req_detach(usb_host_t *host, u16 timeout);
static int usbh_dfu_run(usbh_dfu_host_t *dfu, usb_host_t *host, u16 gen, u8 is_download);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "DFU";

/* USB DFU device identification table.
 * Always, also match Run-Time interfaces (Protocol=0x01)
 * so the host can initiate the DFU 1.1 §5 Reconfiguration Phase automatically. */
static const usbh_dev_id_t dfu_devs[] = {
	{
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO,
		.bInterfaceClass = USB_DFU_CLASS_CODE,
		.bInterfaceSubClass = USB_DFU_SUBCLASS_CODE,
		.bInterfaceProtocol = USB_DFU_PROTOCOL_DFU,
	},
	{
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO,
		.bInterfaceClass = USB_DFU_CLASS_CODE,
		.bInterfaceSubClass = USB_DFU_SUBCLASS_CODE,
		.bInterfaceProtocol = USB_DFU_PROTOCOL_RUNTIME,
	},
	{ },
};

/* USB Host DFU class driver: the transfers run in the caller threads */
static const usbh_class_driver_t usbh_dfu_driver = {
	.id_table = dfu_devs,
	.attach   = usbh_dfu_attach,
	.detach   = usbh_dfu_detach,
	.setup    = usbh_dfu_setup,
};

static usbh_dfu_host_t usbh_dfu_host;

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Publish the host handle to the API, once the class state it guards is set
  * @note   Taken under the critical section so the state stored before is visible to an API caller on the other
  *         core first.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_dfu_publish_host(usb_host_t *host)
{
	usb_os_enter_critical();
	usbh_dfu_host.host = host;
	usb_os_exit_critical();
}

/**
  * @brief  Send one DFU class request to the DFU interface and wait for it
  * @note   Task context: the caller thread of a transfer, or the host task from setup(), where the core runs EP0 in
  *         place. The data stage buffer is free again on return.
  * @param  host: Host handle
  * @param  bm_request_type: USB_D2H or USB_H2D, class request to the interface
  * @param  request: bRequest
  * @param  value: wValue
  * @param  buf: Data stage buffer, NULL for none
  * @param  len: wLength
  * @param  rx_len: Data stage bytes moved, NULL if not needed
  * @retval The usbh_ctrl_xfer() status
  */
static int usbh_dfu_ctrl_request(usb_host_t *host, u8 bm_request_type, u8 request, u16 value, u8 *buf, u16 len, u32 *rx_len)
{
	usbh_setup_req_t setup;

	setup.req.bmRequestType = bm_request_type | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest      = request;
	setup.req.wValue        = value;
	setup.req.wIndex        = usbh_dfu_host.itf_num;
	setup.req.wLength       = len;

	return usbh_ctrl_xfer(host, &setup, buf, rx_len, 0U);
}

/**
  * @brief  Attach callback — parse DFU Functional Descriptor and notify application.
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_dfu_attach(usb_host_t *host)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;
	usbh_itf_t *itf_data;
	usbh_dev_id_t dev_id = {0,};
	u8 *buf;
	u16 remaining;
	u16 offset;
	u8 is_runtime;

	/* Retrieve the DFU interface descriptor raw data.
	 * Always, probe Run-Time protocol (0x01) first;
	 * fall back to DFU mode (0x02) if not found. */
	dev_id.mMatchFlags       = USBH_DEV_ID_MATCH_ITF_INFO;
	dev_id.bInterfaceClass    = USB_DFU_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_DFU_SUBCLASS_CODE;
	dev_id.bInterfaceProtocol = USB_DFU_PROTOCOL_RUNTIME;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	if (itf_data != NULL) {
		is_runtime = 1U;
	} else {
		dev_id.bInterfaceProtocol = USB_DFU_PROTOCOL_DFU;
		itf_data = usbh_desc_find_itf(host, &dev_id);
		is_runtime = 0U;
	}
	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get DFU itf fail\n");
		return RTK_FAIL;
	}
	dfu->itf_num = itf_data->itf_desc_array[0].bInterfaceNumber;

	/*
	 * Scan the raw interface descriptor data for the DFU Functional Descriptor
	 * (bDescriptorType == 0x21).  The raw data starts at the interface descriptor
	 * itself and includes all class-specific and endpoint descriptors that follow.
	 */
	buf       = itf_data->raw_data;
	remaining = itf_data->raw_data_len;
	offset    = 0U;

	usb_os_memset((void *)&dfu->func_desc, 0, sizeof(dfu->func_desc));

	while (offset + 2U <= remaining) {
		u8 desc_len  = buf[offset];
		u8 desc_type = buf[offset + 1U];

		if (desc_len == 0U) {
			break;
		}

		if (desc_type == USB_DFU_FUNC_DESC_TYPE) {
			/* Parse within the descriptor's own bLength, not just the raw data: DFU 1.1 4.1.3
			 * fixes it to 9, a DFU 1.0 device sends 7 and has no bcdDFUVersion. */
			if ((desc_len >= USBH_DFU_FUNC_DESC_SIZE_V10) && ((u16)(offset + desc_len) <= remaining)) {
				dfu->func_desc.bmAttributes   = buf[offset + 2U];
				dfu->func_desc.wDetachTimeOut = (u16)(buf[offset + 3U] | ((u16)buf[offset + 4U] << 8));
				dfu->func_desc.wTransferSize  = (u16)(buf[offset + 5U] | ((u16)buf[offset + 6U] << 8));
				if (desc_len >= USB_DFU_FUNC_DESC_SIZE) {
					dfu->func_desc.bcdDFUVersion = (u16)(buf[offset + 7U] | ((u16)buf[offset + 8U] << 8));
				} else {
					dfu->func_desc.bcdDFUVersion = 0x0100U;
				}
				RTK_LOGS(TAG, RTK_LOG_INFO,
						 "DFU func: attr=0x%02x detach=%u xferSize=%u ver=0x%04x\n",
						 dfu->func_desc.bmAttributes,
						 dfu->func_desc.wDetachTimeOut,
						 dfu->func_desc.wTransferSize,
						 dfu->func_desc.bcdDFUVersion);
			} else {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Bad DFU func desc len %u\n", desc_len);
			}
			break;
		}

		offset += desc_len;
	}

	/* Clamp wTransferSize to the driver's internal buffer limit */
	if ((dfu->func_desc.wTransferSize == 0U) ||
		(dfu->func_desc.wTransferSize > dfu->xfer_size)) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Clamp wTransferSize %u -> %u\n",
				 dfu->func_desc.wTransferSize, (u16)dfu->xfer_size);
		dfu->func_desc.wTransferSize = (u16)dfu->xfer_size;
	}

	if (is_runtime != 0U) {
		/* DFU 1.1 §5 Reconfiguration Phase: setup() sends DFU_DETACH to
		 * switch the device from Run-Time mode to DFU mode.
		 * cb->attached() is NOT called yet; it will be called after the device
		 * re-enumerates with Protocol=0x02. */
		RTK_LOGS(TAG, RTK_LOG_INFO, "Run-Time DFU device: starting reconfiguration\n");
		/* Mark the reconfiguration in progress here, not after DFU_DETACH succeeds:
		 * cb->attached() is deliberately not called for a Run-Time interface, so a
		 * disconnect from now until the device re-enumerates in DFU mode must not
		 * deliver cb->detached() either (DFU 1.1 5). The device may drop off the
		 * bus before setup() sends DFU_DETACH. */
		dfu->reconf_pending = 1U;
		usbh_dfu_publish_host(host);
		return RTK_SUCCESS;
	}
	/* DFU mode device (Protocol=0x02): may be a fresh DFU-only device or a
	 * Run-Time device that completed reconfiguration and re-enumerated. */
	dfu->reconf_pending = 0U;

	usbh_dfu_publish_host(host);
	if ((dfu->cb != NULL) && (dfu->cb->attached != NULL)) {
		dfu->cb->attached();
	}

	return RTK_SUCCESS;
}


/**
  * @brief  Detach callback.
  * @note   Host task. A transfer running in its caller thread sees gen change and returns -RTK_ERR_IO: its request in
  *         flight is ended by the core, a bwPollTimeout wait by wake_sema.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_dfu_detach(usb_host_t *host)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;

	UNUSED(host);

	/* Under the lock the API claims a transfer with, so a download()/upload() racing this either
	 * was accepted before (and sees gen change) or sees no device */
	usb_os_enter_critical();
	dfu->host = NULL;
	dfu->gen++;
	usb_os_exit_critical();
	usb_os_sema_give(dfu->wake_sema);

	if (dfu->xfer_active != 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Detach in transfer\n");
	}

	if (dfu->reconf_pending != 0U) {
		/* Disconnect is part of the Run-Time → DFU reconfiguration sequence;
		 * suppress cb->detached() since the application never received cb->attached(). */
		RTK_LOGS(TAG, RTK_LOG_INFO, "Run-Time reconfiguration: waiting for DFU re-enumeration\n");
		return;
	}

	if ((dfu->cb != NULL) && (dfu->cb->detached != NULL)) {
		dfu->cb->detached();
	}
}

/**
  * @brief  Setup callback: DFU 1.1 §5 Reconfiguration Phase of a Run-Time device, nothing for a DFU-mode one.
  * @note   Host task: DFU_DETACH is waited for in place. Send DFU_DETACH to the Run-Time device so it switches
  *         to DFU mode.
  *         bitWillDetach=1 (our device): the device performs bus detach/attach itself; the host simply waits for
  *           the natural re-enumeration.
  *         bitWillDetach=0: the device waits in appDETACH for a USB reset and falls back to appIDLE if none comes
  *           within wDetachTimeOut (DFU 1.1 5.1), so the host resets it now. The core runs the reset once
  *           setup() has returned, detaching this class; reconf_pending keeps that detach from reaching the
  *           application, which is told only of the DFU-mode device.
  * @param  host: Host handle
  * @retval RTK_SUCCESS: a failed reconfiguration leaves the device in Run-Time mode, it does not fail the class
  */
static int usbh_dfu_setup(usb_host_t *host)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;
	int ret;

	if (dfu->reconf_pending == 0U) {
		return RTK_SUCCESS;
	}

	ret = usbh_dfu_req_detach(host, dfu->func_desc.wDetachTimeOut);
	if (ret == RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_INFO,
				 "DFU_DETACH sent (wDetachTimeOut=%u ms)\n",
				 dfu->func_desc.wDetachTimeOut);
		if ((dfu->func_desc.bmAttributes & USB_DFU_ATTR_WILL_DETACH) != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO,
					 "bitWillDetach=1: waiting for device to re-enumerate in DFU mode\n");
		} else {
			ret = usbh_dev_reset();
			if (ret != RTK_SUCCESS) {
				/* Same outcome as a device that never re-enumerates in DFU mode, see the
				 * DFU_DETACH failure branch below. */
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reset after DFU_DETACH fail %d\n", ret);
			}
		}
		/* reconf_pending was already set in attach(): it marks "cb->attached() not
		 * delivered", which holds from attach until the DFU-mode re-enumeration. */
	} else {
		/* The reconfiguration simply did not happen: leave the device in Run-Time mode. reconf_pending stays
		 * set, so a later disconnect still suppresses cb->detached(), and the application keeps waiting on
		 * cb->attached() - the same observable outcome as a device that never re-enumerated in DFU mode. */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "DFU_DETACH failed (%d)\n", ret);
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Send DFU_GETSTATUS request (D2H, 6-byte response).
  * @param  host: Host handle
  * @param  rx_len: Bytes received in xfer_buf
  * @retval Status
  */
static int usbh_dfu_req_getstatus(usb_host_t *host, u32 *rx_len)
{
	return usbh_dfu_ctrl_request(host, USB_D2H, USB_DFU_REQ_GETSTATUS, 0U, usbh_dfu_host.xfer_buf, USB_DFU_STATUS_PKT_SIZE, rx_len);
}

/**
  * @brief  Validate and parse the DFU_GETSTATUS response held in xfer_buf.
  * @note   DFU 1.1 6.1.2: the GETSTATUS payload is always 6 bytes. A device answering
  *         short would leave xfer_buf holding stale firmware bytes, which must never be
  *         parsed as dev_state/bwPollTimeout. bwPollTimeout is the minimum wait before the
  *         next GETSTATUS and is never shortened: a value past USBH_DFU_MAX_POLL_TIMEOUT
  *         fails the response instead, see that define.
  * @param  len: Bytes received
  * @retval Status
  */
static int usbh_dfu_parse_status(u32 len)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;
	const u8 *buf = dfu->xfer_buf;
	u32 poll;

	if (len != USB_DFU_STATUS_PKT_SIZE) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Bad GETSTATUS len %u\n", len);
		return -RTK_ERR_BADARG;
	}

	poll = (u32)buf[1] | ((u32)buf[2] << 8) | ((u32)buf[3] << 16);
	if (poll > USBH_DFU_MAX_POLL_TIMEOUT) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "PollT %u > %u\n", poll, USBH_DFU_MAX_POLL_TIMEOUT);
		return -RTK_ERR_BADARG;
	}

	dfu->dev_status   = buf[0];
	dfu->poll_timeout = poll;
	dfu->dev_state    = buf[4];

	return RTK_SUCCESS;
}

/**
  * @brief  Whether the device a transfer was claimed for has left, or the class is being de-initialized
  * @param  dfu: DFU host instance
  * @param  gen: gen when the transfer was claimed
  * @retval true once a detach or the deinit ran since
  */
static bool usbh_dfu_is_gone(const usbh_dfu_host_t *dfu, u16 gen)
{
	return (dfu->gen != gen);
}

/**
  * @brief  Wait a device-reported bwPollTimeout.
  * @note   Caller thread of a transfer. DFU 1.1 6.1.2 makes bwPollTimeout the *minimum* interval between two
  *         DFU_GETSTATUS requests, and a device polled inside dfuDNBUSY stalls the request and enters dfuERROR
  *         (DFU 1.1 A.2.5): the wait is measured against a timestamp, one ms more than the plain difference since
  *         both timestamps are truncated to whole ms. A detach or the deinit gives wake_sema to cut it short.
  * @param  dfu: DFU host instance
  * @param  gen: gen when the transfer was claimed
  * @param  timeout: Device-reported bwPollTimeout in ms, already bounded by parse_status
  * @retval RTK_SUCCESS once waited, -RTK_ERR_IO if the device left meanwhile
  */
static int usbh_dfu_poll_wait(usbh_dfu_host_t *dfu, u16 gen, u32 timeout)
{
	u32 wait = (timeout > USBH_DFU_POLL_MIN_MS) ? timeout : USBH_DFU_POLL_MIN_MS;
	u32 start = usb_os_get_timestamp_ms();
	u32 elapsed;

	for (;;) {
		if (usbh_dfu_is_gone(dfu, gen)) {
			return -RTK_ERR_IO;
		}
		elapsed = usb_os_get_timestamp_ms() - start;
		if (elapsed > wait) {
			return RTK_SUCCESS;
		}
		/* A give only wakes the wait early: the loop tells a detach from a stale give */
		if (usb_os_sema_take(dfu->wake_sema, wait - elapsed + 1U) == RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Poll wait woken\n");
		}
	}
}

/**
  * @brief  Send DFU_CLRSTATUS request (H2D, wLength=0).
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_dfu_req_clrstatus(usb_host_t *host)
{
	return usbh_dfu_ctrl_request(host, USB_H2D, USB_DFU_REQ_CLRSTATUS, 0U, NULL, 0U, NULL);
}

/**
  * @brief  Send DFU_DNLOAD request (H2D, firmware data block).
  * @param  host:      Host handle
  * @param  block_num: Block number (wValue)
  * @param  buf:       Data to send (may be NULL for zero-length final block)
  * @param  len:       Byte count (0 for final block)
  * @retval Status
  */
static int usbh_dfu_req_dnload(usb_host_t *host, u16 block_num, u8 *buf, u16 len)
{
	return usbh_dfu_ctrl_request(host, USB_H2D, USB_DFU_REQ_DNLOAD, block_num, buf, len, NULL);
}

/**
  * @brief  Send DFU_UPLOAD request (D2H, read one firmware block from device).
  * @param  host:      Host handle
  * @param  block_num: Block number (wValue)
  * @param  buf:       Receive buffer
  * @param  len:       Requested byte count
  * @param  rx_len:    Bytes received
  * @retval Status
  */
static int usbh_dfu_req_upload(usb_host_t *host, u16 block_num, u8 *buf, u16 len, u32 *rx_len)
{
	return usbh_dfu_ctrl_request(host, USB_D2H, USB_DFU_REQ_UPLOAD, block_num, buf, len, rx_len);
}

/**
  * @brief  Send DFU_ABORT request (H2D, wLength=0).
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_dfu_req_abort(usb_host_t *host)
{
	return usbh_dfu_ctrl_request(host, USB_H2D, USB_DFU_REQ_ABORT, 0U, NULL, 0U, NULL);
}

/**
  * @brief  Send DFU_DETACH request (H2D, wValue=wDetachTimeOut, wLength=0).
  *         Valid only while device is in Run-Time appIDLE state.
  * @param  host:    Host handle
  * @param  timeout: wDetachTimeOut from the DFU Functional Descriptor (ms)
  * @retval Status
  */
static int usbh_dfu_req_detach(usb_host_t *host, u16 timeout)
{
	return usbh_dfu_ctrl_request(host, USB_H2D, USB_DFU_REQ_DETACH, timeout, NULL, 0U, NULL);
}

/**
  * @brief  Result of a failed request: the device left, or the request failed on a present device
  * @note   The core ends every control request with -RTK_ERR_IO before it detaches the class, so a request that
  *         failed that way reports the device gone even if detach() has not bumped gen yet.
  * @param  dfu: DFU host instance
  * @param  gen: gen when the transfer was claimed
  * @param  status: usbh_ctrl_xfer() status of the failed request
  * @retval -RTK_ERR_IO once the device left or the bus failed, RTK_FAIL otherwise
  */
static int usbh_dfu_fail(const usbh_dfu_host_t *dfu, u16 gen, int status)
{
	return (usbh_dfu_is_gone(dfu, gen) || (status == -RTK_ERR_IO)) ? -RTK_ERR_IO : RTK_FAIL;
}

/**
  * @brief  Run one download or upload to its end, in the caller thread.
  * @note   Each step issues at most one DFU request, waited for. An abort asked by usbh_dfu_abort() is served
  *         between two steps, so after a bwPollTimeout owed to the device, which DFU 1.1 6.1.2 forbids cutting short.
  * @param  dfu: DFU host instance
  * @param  host: Host handle the transfer was claimed on
  * @param  gen: gen when the transfer was claimed
  * @param  is_download: 1 for a download, 0 for an upload
  * @retval Status, see usbh_dfu_download()
  */
static int usbh_dfu_run(usbh_dfu_host_t *dfu, usb_host_t *host, u16 gen, u8 is_download)
{
	usbh_dfu_step_t step = USBH_DFU_STEP_GET_STATUS;
	u8 *buf = dfu->xfer_buf;
	u32 rx_len = 0U;
	u32 dnload_poll_ms = 0U;   /* Start of the DNBUSY poll of the current block, 0 = not started yet */
	u16 block_num = 0U;
	u16 last_good_block = 0xFFFFU; /* No block confirmed yet: a CLRSTATUS retry restarts at block 0 */
	u8 retry_cnt = 0U;         /* Consecutive write failures at the same block, reset on each confirmed write */
	u8 manifest_retry_cnt = 0U;
	u8 starting = 1U;          /* 1 until the first GETSTATUS has found the device in dfuIDLE */
	u8 prev_state;
	int block_len;
	int ret = -RTK_ERR_BUSY;

	while (ret == -RTK_ERR_BUSY) {
		if (usbh_dfu_is_gone(dfu, gen)) {
			ret = -RTK_ERR_IO;
			break;
		}
		if (dfu->abort_req != 0U) {
			ret = usbh_dfu_req_abort(host);
			if (ret == RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "ABORT OK\n");
			} else {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "ABORT failed (%d)\n", ret);
			}
			ret = usbh_dfu_fail(dfu, gen, ret);
			break;
		}

		switch (step) {
		case USBH_DFU_STEP_RECOVER:
			/* DFU 1.1 A.2.7/A.2.9: DFU_ABORT returns dfuDNLOAD-IDLE or dfuUPLOAD-IDLE to dfuIDLE, where the
			 * requested transfer starts with a fresh GETSTATUS. Bounded by the transfer retry budget. */
			ret = usbh_dfu_req_abort(host);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Recover ABORT failed (%d)\n", ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
			} else if (++retry_cnt > USBH_DFU_MAX_RETRY) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Recover dev state %u fail\n", dfu->dev_state);
				ret = RTK_FAIL;
			} else {
				step = USBH_DFU_STEP_GET_STATUS;
				ret = -RTK_ERR_BUSY;
			}
			break;

		case USBH_DFU_STEP_GET_STATUS:
			ret = usbh_dfu_req_getstatus(host, &rx_len);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "GETSTATUS failed (%d)\n", ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
				break;
			}

			/* Parse the 6-byte GETSTATUS response */
			if (usbh_dfu_parse_status(rx_len) != RTK_SUCCESS) {
				ret = RTK_FAIL;
				break;
			}
			ret = -RTK_ERR_BUSY;

			RTK_LOGS(TAG, RTK_LOG_DEBUG,
					 "GETSTATUS: status=0x%02x state=%u pollT=%u\n",
					 dfu->dev_status, dfu->dev_state, dfu->poll_timeout);

			switch (dfu->dev_state) {
			case USB_DFU_STATE_DFU_IDLE:
				/* Device is idle — start the requested operation */
				starting = 0U;
				step = (is_download != 0U) ? USBH_DFU_STEP_DNLOAD_BLOCK : USBH_DFU_STEP_UPLOAD_BLOCK;
				break;

			case USB_DFU_STATE_DNLOAD_SYNC:
			case USB_DFU_STATE_DNBUSY:
				/* Device is still programming — honour bwPollTimeout then check again */
				ret = usbh_dfu_poll_wait(dfu, gen, dfu->poll_timeout);
				if (ret != RTK_SUCCESS) {
					break;
				}
				ret = -RTK_ERR_BUSY;
				/* First poll for this block: start the wall-clock budget. A timestamp of exactly
				 * 0 re-reads it one poll later, which only extends the budget by one interval. */
				if (dnload_poll_ms == 0U) {
					dnload_poll_ms = usb_os_get_timestamp_ms();
				}
				if ((usb_os_get_timestamp_ms() - dnload_poll_ms) > USBH_DFU_DNLOAD_POLL_BUDGET_MS) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "DNBUSY timeout at blk %u\n", (u32)block_num);
					ret = -RTK_ERR_TIMEOUT;
				}
				break;

			case USB_DFU_STATE_DNLOAD_IDLE:
				if ((starting != 0U) || (is_download == 0U)) {
					/* Left over from an earlier download that did not finish: continuing it would
					 * write this transfer's blocks into that one, or turn an upload into a download */
					RTK_LOGS(TAG, RTK_LOG_WARN, "Dev in dnload-idle, recover\n");
					step = USBH_DFU_STEP_RECOVER;
					break;
				}
				/* Block confirmed written: update resume checkpoint. wBlockNum wraps from
				 * 65535 to 0 (DFU 1.1 6.1.1), so a block_num of 0 here confirmed 65535:
				 * the u16 wrap is the right answer, and its +1 resumes at block 0. */
				last_good_block = (u16)(block_num - 1U);
				retry_cnt       = 0U;
				/* Block written: the DNBUSY poll budget restarts for the next one. */
				dnload_poll_ms  = 0U;
				step = USBH_DFU_STEP_DNLOAD_BLOCK;
				break;

			case USB_DFU_STATE_UPLOAD_IDLE:
				/* This step only starts a transfer, an upload checks each block itself in UPLOAD_BLOCK:
				 * dfuUPLOAD-IDLE here is an earlier upload left mid-way, and a transfer starting at
				 * block 0 needs the device back in dfuIDLE first */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Dev in upload-idle, recover\n");
				if (starting != 0U) {
					step = USBH_DFU_STEP_RECOVER;
				} else {
					ret = RTK_FAIL;
				}
				break;

			case USB_DFU_STATE_MANIFEST_SYNC:
			case USB_DFU_STATE_MANIFEST:
				/* Device is manifesting the firmware — honour bwPollTimeout first */
				ret = usbh_dfu_poll_wait(dfu, gen, dfu->poll_timeout);
				if (ret == RTK_SUCCESS) {
					ret = -RTK_ERR_BUSY;
					step = USBH_DFU_STEP_MANIFEST_POLL;
				}
				break;

			case USB_DFU_STATE_ERROR:
				/* Device error — clear it before retrying */
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "Device in error state (status=0x%02x), clearing\n",
						 dfu->dev_status);
				step = USBH_DFU_STEP_CLR_STATUS;
				break;

			default:
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "Unexpected dev_state %u, aborting\n", dfu->dev_state);
				ret = RTK_FAIL;
				break;
			}
			break;

		case USBH_DFU_STEP_CLR_STATUS:
			ret = usbh_dfu_req_clrstatus(host);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "CLRSTATUS failed (%d)\n", ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
			} else if (++retry_cnt > USBH_DFU_MAX_RETRY) {
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "Max retries (%u) at blk %u, aborting\n",
						 USBH_DFU_MAX_RETRY,
						 (u32)(last_good_block + 1U));
				ret = RTK_FAIL;
			} else {
				/* DFU_CLRSTATUS leaves the device in dfuIDLE (DFU 1.1 A.2.10), so the transfer has started:
				 * a dfuDNLOAD-IDLE after the next block is its own, not one left over. Resume from first
				 * unconfirmed block (0xFFFF+1=0 for fresh start). */
				starting  = 0U;
				block_num = (u16)(last_good_block + 1U);
				/* Fresh attempt at that block: restart its DNBUSY poll budget. The
				 * overall retry count (retry_cnt) still bounds this loop. */
				dnload_poll_ms = 0U;
				RTK_LOGS(TAG, RTK_LOG_INFO,
						 "Retry %u/%u from blk %u\n",
						 retry_cnt, USBH_DFU_MAX_RETRY, (u32)block_num);
				step = (is_download != 0U) ? USBH_DFU_STEP_DNLOAD_BLOCK : USBH_DFU_STEP_UPLOAD_BLOCK;
				ret = -RTK_ERR_BUSY;
			}
			break;

		case USBH_DFU_STEP_DNLOAD_BLOCK:
			if ((dfu->cb == NULL) || (dfu->cb->get_block == NULL)) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "No get_block callback\n");
				ret = RTK_FAIL;
				break;
			}

			block_len = dfu->cb->get_block(block_num, buf, (u32)dfu->func_desc.wTransferSize);
			/* Longer than the buffer it was given: the DNLOAD would read past xfer_buf */
			if ((block_len < 0) || ((u32)block_len > (u32)dfu->func_desc.wTransferSize)) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "get_block() error (%d) at blk %u\n",
						 block_len, (u32)block_num);
				ret = RTK_FAIL;
				break;
			}
			if (block_len == 0) {
				/* End of firmware — send zero-length final DNLOAD */
				step = USBH_DFU_STEP_DNLOAD_FINAL;
				break;
			}

			ret = usbh_dfu_req_dnload(host, block_num, buf, (u16)block_len);
			if (ret == RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_DEBUG, "DNLOAD block %u (%u B) OK\n",
						 block_num, (u32)block_len);
				block_num++;
				step = USBH_DFU_STEP_GET_STATUS;
				ret = -RTK_ERR_BUSY;
			} else {
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "DNLOAD block %u failed (%d)\n", block_num, ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
			}
			break;

		case USBH_DFU_STEP_DNLOAD_FINAL:
			/* Send zero-length DNLOAD to indicate end-of-firmware */
			ret = usbh_dfu_req_dnload(host, block_num, NULL, 0U);
			if (ret == RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "DNLOAD final (block %u) OK\n",
						 block_num);
				step = USBH_DFU_STEP_MANIFEST_POLL;
				manifest_retry_cnt = 0U;
				ret = -RTK_ERR_BUSY;
			} else {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "DNLOAD final failed (%d)\n", ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
			}
			break;

		case USBH_DFU_STEP_MANIFEST_POLL:
			/* The state the previous poll reported, to tell progress from a device repeating itself */
			prev_state = dfu->dev_state;
			ret = usbh_dfu_req_getstatus(host, &rx_len);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "GETSTATUS during manifest failed (%d)\n", ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
				break;
			}

			if (usbh_dfu_parse_status(rx_len) != RTK_SUCCESS) {
				ret = RTK_FAIL;
				break;
			}
			ret = -RTK_ERR_BUSY;

			RTK_LOGS(TAG, RTK_LOG_DEBUG,
					 "MANIFEST_POLL: status=0x%02x state=%u pollT=%u\n",
					 dfu->dev_status, dfu->dev_state, dfu->poll_timeout);

			if (dfu->dev_state == USB_DFU_STATE_DFU_IDLE) {
				/* Manifestation complete — firmware has been accepted */
				ret = RTK_SUCCESS;
			} else if ((dfu->dev_state == USB_DFU_STATE_MANIFEST) || (dfu->dev_state == USB_DFU_STATE_MANIFEST_SYNC)) {
				/* Only dfuMANIFEST -> dfuMANIFEST-SYNC is progress (DFU 1.1 A.2.6/A.2.7) and restarts the
				 * count; a device repeating either state is bounded. The bound is checked before the
				 * wait, so an exhausted poll does not spend another bwPollTimeout before failing. */
				if ((dfu->dev_state == USB_DFU_STATE_MANIFEST_SYNC) && (prev_state == USB_DFU_STATE_MANIFEST)) {
					manifest_retry_cnt = 0U;
				}
				if (++manifest_retry_cnt > USBH_DFU_MAX_MANIFEST_RETRY) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Manifest timeout after %u retries\n",
							 manifest_retry_cnt);
					ret = -RTK_ERR_TIMEOUT;
				} else {
					/* Still manifesting — wait poll_timeout and poll again */
					ret = usbh_dfu_poll_wait(dfu, gen, dfu->poll_timeout);
					if (ret == RTK_SUCCESS) {
						ret = -RTK_ERR_BUSY;
					}
				}
			} else if (dfu->dev_state == USB_DFU_STATE_MANIFEST_WAIT_RESET) {
				/* DFU 1.1 §7: device is in dfuMANIFEST-WAIT-RESET.
				 * bitWillDetach=1: device generates its own detach-attach sequence.
				 * bitWillDetach=0: the new firmware only runs once the host resets the
				 *                  device, so a download is not complete without it. */
				if ((dfu->func_desc.bmAttributes & USB_DFU_ATTR_WILL_DETACH) != 0U) {
					RTK_LOGS(TAG, RTK_LOG_INFO,
							 "MANIFEST-WAIT-RESET: device will self-detach\n");
					ret = RTK_SUCCESS;
				} else {
					/* The reset is run by the host task, which detaches this class: the result is
					 * returned now, the device is gone right after */
					ret = usbh_dev_reset();
					if (ret == RTK_SUCCESS) {
						RTK_LOGS(TAG, RTK_LOG_INFO, "MANIFEST-WAIT-RESET: reset device\n");
					} else {
						RTK_LOGS(TAG, RTK_LOG_ERROR, "MANIFEST-WAIT-RESET: reset fail %d\n", ret);
						ret = RTK_FAIL;
					}
				}
			} else if (dfu->dev_state == USB_DFU_STATE_ERROR) {
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "Device error during manifest (status=0x%02x)\n",
						 dfu->dev_status);
				ret = RTK_FAIL;
			} else {
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "Unexpected state %u during manifest\n", dfu->dev_state);
				ret = RTK_FAIL;
			}
			break;

		case USBH_DFU_STEP_UPLOAD_BLOCK:
			/* DFU 1.1 6.2: DFU_UPLOAD is repeated from dfuUPLOAD-IDLE until the device returns a short
			 * block, so no GETSTATUS is needed between blocks. A device in dfuERROR STALLs the next one. */
			ret = usbh_dfu_req_upload(host, block_num, buf, dfu->func_desc.wTransferSize, &rx_len);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR,
						 "UPLOAD block %u failed (%d)\n", block_num, ret);
				ret = usbh_dfu_fail(dfu, gen, ret);
				break;
			}
			/* Pass the actual received byte count, so the last (short or ZLP) block is not
			 * padded with stale buffer data up to wTransferSize. */
			if ((dfu->cb != NULL) && (dfu->cb->recv_block != NULL)) {
				ret = dfu->cb->recv_block(block_num, buf, rx_len);
				if (ret != RTK_SUCCESS) {
					/* The application refused the data: the upload failed */
					RTK_LOGS(TAG, RTK_LOG_ERROR,
							 "recv_block returned %d, aborting upload\n", ret);
					ret = RTK_FAIL;
					break;
				}
			}
			block_num++;
			/* DFU 1.1 6.2: a short block is the end-of-transfer signal */
			ret = (rx_len < (u32)dfu->func_desc.wTransferSize) ? RTK_SUCCESS : -RTK_ERR_BUSY;
			break;

		default:
			ret = RTK_FAIL;
			break;
		}
	}

	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Transfer error %d (is_download=%u)\n", ret, is_download);
	}

	return ret;
}

/**
  * @brief  Claim the class for one download, upload or abort
  * @note   The check and the claim are one step under the critical section a detach withdraws the host with: two
  *         callers, possibly on different cores, could otherwise both run a transfer on the same device and buffer.
  *         A Run-Time device still being reconfigured refuses the claim too.
  * @param  dfu: DFU host instance
  * @param  attr: bmAttributes capability the transfer needs, 0 for none
  * @param  host: [out] Host handle the transfer runs on
  * @param  gen: [out] gen of the claim, see usbh_dfu_is_gone()
  * @retval RTK_SUCCESS when claimed, -RTK_ERR_IO with no DFU-mode device, -RTK_ERR_BADARG when the device lacks the
  *         capability, -RTK_ERR_BUSY while another transfer runs
  */
static int usbh_dfu_claim(usbh_dfu_host_t *dfu, u8 attr, usb_host_t **host, u16 *gen)
{
	int ret = RTK_SUCCESS;

	usb_os_enter_critical();
	*host = dfu->host;
	*gen = dfu->gen;
	if ((*host == NULL) || (dfu->reconf_pending != 0U)) {
		ret = -RTK_ERR_IO;
	} else if ((dfu->func_desc.bmAttributes & attr) != attr) {
		ret = -RTK_ERR_BADARG;
	} else if (dfu->xfer_active != 0U) {
		ret = -RTK_ERR_BUSY;
	} else {
		dfu->xfer_active = 1U;
		dfu->abort_req   = 0U;
	}
	usb_os_exit_critical();

	if (ret == RTK_SUCCESS) {
		/* A give of a detach or deinit that found no transfer waiting: gen tells a real one */
		if (usb_os_sema_take(dfu->wake_sema, 0U) == RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Stale wake\n");
		}
	} else if (ret == -RTK_ERR_BADARG) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Device does not support DFU_%s\n", (attr == USB_DFU_ATTR_CAN_DNLOAD) ? "DNLOAD" : "UPLOAD");
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "DFU busy or not connected\n");
	}

	return ret;
}

/**
  * @brief  Release the class claimed by usbh_dfu_claim()
  * @param  dfu: DFU host instance
  * @retval None
  */
static void usbh_dfu_release(usbh_dfu_host_t *dfu)
{
	usb_os_enter_critical();
	dfu->abort_req   = 0U;
	dfu->xfer_active = 0U;
	usb_os_exit_critical();
}

/**
  * @brief  Run one download or upload in the caller thread
  * @param  is_download: 1 for a download, 0 for an upload
  * @retval Status, see usbh_dfu_download()
  */
static int usbh_dfu_xfer(u8 is_download)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;
	usb_host_t *host;
	u16 gen;
	int ret;

	if (usb_os_is_in_interrupt()) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_dfu_claim(dfu, (is_download != 0U) ? USB_DFU_ATTR_CAN_DNLOAD : USB_DFU_ATTR_CAN_UPLOAD, &host, &gen);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ret = usbh_dfu_run(dfu, host, gen, is_download);
	usbh_dfu_release(dfu);

	return ret;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Init DFU host class.
  * @param  cb: User callback table
  * @retval Status
  */
int usbh_dfu_init(const usbh_dfu_cb_t *cb, const usbh_dfu_config_t *cfg)
{
	int ret = RTK_SUCCESS;
	usbh_dfu_host_t *dfu = &usbh_dfu_host;

	if (cb == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	if (cfg == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cfg\n");
		return -RTK_ERR_BADARG;
	}

	/* xfer_buf is only allocated by a successful init and freed by deinit: a second init would leak it and
	   register the driver twice */
	if (dfu->xfer_buf != NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Already init\n");
		return -RTK_ERR_BADARG;
	}

	/* wTransferSize is a 16-bit descriptor field, so a larger buffer could never be
	   advertised by any device and would only waste heap. Checked before any field is written. */
	if (cfg->xfer_size > 0xFFFFU) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Xfer size %u exceeds u16\n", cfg->xfer_size);
		return -RTK_ERR_BADARG;
	}

	usb_os_memset((void *)dfu, 0, sizeof(usbh_dfu_host_t));
	dfu->cb = cb;

	/* Resolved after the memset so the default survives it, and before the allocation and
	   the attach-time wTransferSize clamp that both read it. */
	dfu->xfer_size = (cfg->xfer_size != 0U) ? cfg->xfer_size : (u32)USBH_DFU_DEFAULT_XFER_SIZE;

	RTK_LOGS(TAG, RTK_LOG_DEBUG, "Config:\n");
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* xfer_size: %d\n", dfu->xfer_size);

	/* Allocate the DMA-aligned transfer buffer. UPLOAD and GETSTATUS are D2H requests whose data
	   stage reserves whole EP0 packets, so round it up to the EP0 MPS, refer to usbh_ctrl_xfer_t::buf */
	dfu->xfer_buf = (u8 *)usb_os_malloc(usb_get_dma_len(dfu->xfer_size, USB_MAX_EP0_SIZE));
	if (dfu->xfer_buf == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Malloc xfer_buf fail\n");
		dfu->cb = NULL;
		return -RTK_ERR_NOMEM;
	}

	ret = usb_os_sema_create(&(dfu->wake_sema));
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
		goto exit_free;
	}

	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "User init err %d\n", ret);
			goto exit_sema;
		}
	}

	ret = usbh_class_register(&usbh_dfu_driver);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Register class fail %d\n", ret);
		goto exit_user_deinit;
	}

	return RTK_SUCCESS;

exit_user_deinit:
	if (cb->deinit != NULL) {
		cb->deinit();
	}
exit_sema:
	usb_os_sema_delete(dfu->wake_sema);
	dfu->wake_sema = NULL;
exit_free:
	usb_os_mfree((void *)dfu->xfer_buf);
	dfu->xfer_buf = NULL;
	dfu->cb = NULL;

	return ret;
}

/**
  * @brief  Deinit DFU host class.
  * @note   A download, upload or abort still running on another thread is told to leave through gen and wake_sema,
  *         and waited for without an upper bound: it uses xfer_buf and the user callbacks freed below.
  */
void usbh_dfu_deinit(void)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;

	/* First, before anything is freed: on RTK_SUCCESS no attach/setup/detach of this
	 * class runs any more, an EP0 request it left in flight is halted and an ISOC completion still
	 * running on another core is waited out. Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_dfu_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

	/* No detach follows a deinit while attached: withdraw the device from a caller the same way */
	usb_os_enter_critical();
	dfu->host = NULL;
	dfu->gen++;
	usb_os_exit_critical();
	if (dfu->wake_sema != NULL) {
		usb_os_sema_give(dfu->wake_sema);
	}
	/* Bounded by the step in progress, one control request at most */
	while (dfu->xfer_active != 0U) {
		usb_os_sleep_ms(1U);
	}

	if ((dfu->cb != NULL) && (dfu->cb->deinit != NULL)) {
		dfu->cb->deinit();
	}

	usb_os_mfree((void *)dfu->xfer_buf);
	dfu->xfer_buf = NULL;
	usb_os_sema_delete(dfu->wake_sema);
	dfu->wake_sema = NULL;

	usb_os_memset((void *)dfu, 0, sizeof(usbh_dfu_host_t));
}

/**
  * @brief  Run a DFU firmware download (host -> device) to its end.
  * @retval Status
  */
int usbh_dfu_download(void)
{
	return usbh_dfu_xfer(1U);
}

/**
  * @brief  Run a DFU firmware upload (device -> host) to its end.
  * @retval Status
  */
int usbh_dfu_upload(void)
{
	return usbh_dfu_xfer(0U);
}

/**
  * @brief  Send DFU_ABORT, or stop the download or upload in progress.
  * @note   While a transfer runs, only marks the request: the transfer sends DFU_ABORT after its current step and
  *         any bwPollTimeout owed, see usbh_dfu_run(). Rejected for a Run-Time device being reconfigured, which
  *         has no transfer to abort and whose DFU_DETACH must not be replaced.
  * @retval Status
  */
int usbh_dfu_abort(void)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;
	usb_host_t *host;
	u16 gen;
	int ret;

	if (usb_os_is_in_interrupt()) {
		return -RTK_ERR_BADARG;
	}

	usb_os_enter_critical();
	host = dfu->host;
	gen = dfu->gen;
	if ((host == NULL) || (dfu->reconf_pending != 0U)) {
		ret = -RTK_ERR_IO;
	} else if (dfu->xfer_active != 0U) {
		dfu->abort_req = 1U;
		ret = -RTK_ERR_BUSY;
	} else {
		dfu->xfer_active = 1U;
		ret = RTK_SUCCESS;
	}
	usb_os_exit_critical();

	if (ret == -RTK_ERR_BUSY) {
		/* Served by the running transfer */
		return RTK_SUCCESS;
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No DFU device connected\n");
		return ret;
	}

	ret = usbh_dfu_req_abort(host);
	if (ret == RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "ABORT OK\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ABORT failed (%d)\n", ret);
		ret = usbh_dfu_fail(dfu, gen, ret);
	}
	usbh_dfu_release(dfu);

	return ret;
}

/**
  * @brief  Get the DFU device's bmAttributes from the functional descriptor.
  * @retval bmAttributes byte, or 0 if no device is connected.
  */
u8 usbh_dfu_get_attr(void)
{
	usbh_dfu_host_t *dfu = &usbh_dfu_host;

	if (dfu->host == NULL) {
		return 0U;
	}

	return dfu->func_desc.bmAttributes;
}
