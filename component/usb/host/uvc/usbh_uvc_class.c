/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_uvc.h"
#include "usbh_uvc_class.h"
#include "usbh_uvc_parse.h"
#include "usbh_uvc_stream.h"

/* Private defines -----------------------------------------------------------*/

/* Probe/Commit size of UVC 1.0, the shortest one: it ends with dwMaxPayloadTransferSize */
#define USBH_UVC_PROBE_MIN_LEN                 (26U)

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int usbh_uvc_attach(usb_host_t *host);
static void usbh_uvc_detach(usb_host_t *host);
static int usbh_uvc_setup(usb_host_t *host);
static int usbh_uvc_set_alt_done(usbh_uvc_host_t *uvc, usbh_uvc_stream_t *stream, u8 restart);
static int usbh_uvc_set_alt(usbh_uvc_host_t *uvc, usbh_uvc_stream_t *stream, u8 restart);
static void usbh_uvc_probe_update(usbh_uvc_host_t *uvc, usbh_uvc_stream_t *stream);
/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UVC";

/* USB UVC device identification */
static const usbh_dev_id_t uvc_devs[] = {
	{
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS,
		.idVendor = 0x0BDA,
		.bInterfaceClass = USB_VIDEO_CLASS_CODE,
	},
	{
	},
};

/* USB Host UVC class driver */
static const usbh_class_driver_t usbh_uvc_driver = {
	.id_table = uvc_devs,
	.attach = usbh_uvc_attach,
	.detach = usbh_uvc_detach,
	.setup = usbh_uvc_setup,
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Attach callback.
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_uvc_attach(usb_host_t *host)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	usbh_uvc_stream_t *stream = NULL;
	usbh_uvc_setting_t *cur_set = NULL;
	usbh_uvc_alt_t *alt_set = NULL;
	usbh_uvc_vs_t *vs_intf = NULL;
	usbh_ep_desc_t *ep = NULL;
	usbh_pipe_t *pipe = NULL;
	int status = RTK_SUCCESS;
	u32 xfer_len = 0;
	u8 i;

	uvc->host = host;

	usbh_uvc_desc_init();
	status = usbh_uvc_parse_cfgdesc(host);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Parse cfg desc fail\n");
		/* Roll back whatever usbh_uvc_parse_cfgdesc() already built before it
		 * failed (any already-parsed VS format arrays).
		 * attach() failure means core never marks this class attached, so
		 * detach() will never run to do this cleanup for us. */
		usbh_uvc_desc_deinit();
		for (i = 0U; i < uvc->uvc_desc.vs_num; i ++) {
			vs_intf = uvc->stream[i].vs_intf;
			if (vs_intf != NULL) {
				usb_os_mfree((void *)vs_intf->format);
				vs_intf->format = NULL;
				vs_intf->format_num = 0U;
				uvc->stream[i].vs_intf = NULL;
			}
		}
		uvc->uvc_desc.vs_num = 0U;
		return status;
	}

	/* find the first alt setting and endpoint as default for each vs interface */
	for (i = 0U; i < uvc->uvc_desc.vs_num; i ++) {
		stream = &uvc->stream[i];
		cur_set = &stream->cur_setting;
		cur_set->cur_vs_intf = &uvc->uvc_desc.vs_intf[i];
		/* Start from this interface with no usable alt, so that a stream skipped below never
		 * keeps the interface number or the endpoint of a previous attach */
		cur_set->bInterfaceNumber = cur_set->cur_vs_intf->bInterfaceNumber;
		cur_set->bAlternateSetting = 0U;
		cur_set->altsetting = NULL;
		cur_set->valid = 0U;
		pipe = &cur_set->pipe;
		pipe->ep_addr = 0U;
		pipe->ep_mps = 0U;
		cur_set->xfer_len = 0U;

		/* Alt 0 is never recorded, and an alt keeps a NULL endpoint unless it streams through
		 * an isochronous IN one, refer to usbh_uvc_parse_vs() */
		alt_set = &cur_set->cur_vs_intf->altsetting[0];
		if (alt_set->p == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "S[%d] no alt\n", i);
			continue;
		}
		cur_set->altsetting = alt_set;
		cur_set->bAlternateSetting = ((usbh_itf_desc_t *)alt_set->p)->bAlternateSetting;

		ep = alt_set->endpoint;
		if (ep == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "S[%d] %d/%d no ep\n", i, cur_set->bInterfaceNumber, cur_set->bAlternateSetting);
			continue;
		}
		xfer_len = ep->wMaxPacketSize;

		if (usbh_dev_get_speed(host) == USB_SPEED_HIGH) {
			/* 11b additional transactions is reserved, Ref USB 2.0 9.6.6 Table 9-13 */
			if ((xfer_len & USB_EP_MPS_TRANS_MASK) == USB_EP_MPS_TRANS_MASK) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "S[%d] %d/%d bad mult\n", i, cur_set->bInterfaceNumber, cur_set->bAlternateSetting);
				continue;
			}
			xfer_len = (xfer_len & USB_EP_MPS_SIZE_MASK) * (1U + ((xfer_len & USB_EP_MPS_TRANS_MASK) >> USB_EP_MPS_TRANS_POS));
		} else {
			xfer_len = xfer_len & USB_EP_MPS_SIZE_MASK;
		}

		//Note: vc may has a interrupt endpoint, vs may has a bulk endpoint for still image data. not support now.
		pipe->ep_addr = ep->bEndpointAddress;
		pipe->ep_mps = ep->wMaxPacketSize & USB_EP_MPS_SIZE_MASK;
		pipe->ep_interval = ep->bInterval;
		pipe->ep_type = ep->bmAttributes & USB_EP_XFER_TYPE_MASK;
		cur_set->xfer_len = xfer_len;
		cur_set->valid = 1;

#if USBH_UVC_DEBUG
		RTK_LOGS(TAG, RTK_LOG_INFO, "S[%d] Itf/alt:%d/%d ", i, cur_set->bInterfaceNumber, cur_set->bAlternateSetting);
		RTK_LOGS(TAG, RTK_LOG_INFO, "EP:%d-%d-%d-%d-%d\n", pipe->ep_addr, cur_set->xfer_len, pipe->ep_mps, pipe->ep_interval, pipe->ep_type);
#endif
	}

	if ((uvc->cb != NULL) && (uvc->cb->attached != NULL)) {
		uvc->cb->attached();
	}

	return status;
}

/**
  * @brief  Detach callback.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_uvc_detach(usb_host_t *host)
{
	usbh_uvc_host_t *uvc = &uvc_host;

	UNUSED(host);

	usbh_uvc_class_release_dev(uvc);

	if ((uvc->cb != NULL) && (uvc->cb->detached != NULL)) {
		uvc->cb->detached();
	}
}

/**
  * @brief	Release what the attached device left in the class: halt and free the streaming
  *         channels, then free the descriptor tree parsed at attach
  * @note   Host task context from detach(), or the deinit caller once usbh_uvc_class_deinit()
  *         succeeded: either way no callback of this class runs on any core. ctrl_lock waits out
  *         an application control sequence, which uses the pipes and the descriptors; the core
  *         already ended its request with -RTK_ERR_IO and refuses new ones. Every stream is
  *         stopped before its channel is halted, and the channel before its URBs are freed,
  *         since a transfer submitted just before may still be DMAing into one of them.
  * @param	uvc: UVC host handle
  * @retval None
  */
void usbh_uvc_class_release_dev(usbh_uvc_host_t *uvc)
{
	usbh_uvc_stream_t *stream;
	usbh_uvc_vs_t *vs_intf;
	u8 vs_num;
	u8 locked = 0U;
	u8 i;

	if ((uvc->ctrl_lock != NULL) && (usb_os_lock(uvc->ctrl_lock) == RTK_SUCCESS)) {
		locked = 1U;
	}

	vs_num = uvc->uvc_desc.vs_num;
	for (i = 0U; i < vs_num; i ++) {
		stream = &uvc->stream[i];
		stream->alt_active = 0U;
		/* The setting names this device's descriptors, freed below: it must be found again */
		stream->cur_setting.valid = 0U;
		if (stream->stream_state == UVC_STREAM_ACTIVE) {
			usbh_uvc_stream_stop(stream);
		}
		/* On a re-enumeration the core closes only EP0, so the channel would stay enabled.
		 * usbh_pipe_close() also zeroes pipe_num, so the next find_alt cannot close a
		 * recycled channel. */
		if (stream->cur_setting.pipe.pipe_num != 0U) {
			usbh_pipe_close(uvc->host, &stream->cur_setting.pipe);
		}
#if (USBH_UVC_USE_HW == 0)
		/* The URBs are sized for this device's alt: a later device must not inherit them,
		 * refer to the allocation in usbh_uvc_set_alt_done() */
		if (stream->urb_buffer != NULL) {
			usbh_uvc_stream_free_urb_buffer(stream);
		}
#endif
	}

	usbh_uvc_desc_deinit();

	for (i = 0U; i < vs_num; i ++) {
		vs_intf = uvc->stream[i].vs_intf;
		if (vs_intf != NULL) {
			usb_os_mfree((void *)vs_intf->format);
			vs_intf->format = NULL;
			vs_intf->format_num = 0U;
			uvc->stream[i].vs_intf = NULL;
		}
	}

	/* Reset VS count so a re-enumeration re-parses fully instead of hitting the
	 * "Ovrl vs" early-return and leaving format=NULL / format_num stale (Data Abort
	 * on hot-replug when usbh_uvc_dump_dev_info walks &vs->format[i]). */
	uvc->uvc_desc.vs_num = 0U;

	uvc->host = NULL;

	if (locked != 0U) {
		usb_os_unlock(uvc->ctrl_lock);
	}
}

/**
  * @brief	Get the bytes an isochronous endpoint moves per (micro)frame
  * @param	host: Host handle
  * @param	ep: Endpoint descriptor
  * @retval Bytes per interval, 0 for an endpoint that cannot be used
  */
static u32 usbh_uvc_get_ep_xfer_len(const usb_host_t *host, const usbh_ep_desc_t *ep)
{
	u32 mps = ep->wMaxPacketSize;
	u32 xfer_len;

	if (usbh_dev_get_speed(host) == USB_SPEED_HIGH) {
		/* 11b additional transactions is reserved, Ref USB 2.0 9.6.6 Table 9-13 */
		if ((mps & USB_EP_MPS_TRANS_MASK) == USB_EP_MPS_TRANS_MASK) {
			xfer_len = 0U;
		} else {
			xfer_len = (mps & USB_EP_MPS_SIZE_MASK) * (1U + ((mps & USB_EP_MPS_TRANS_MASK) >> USB_EP_MPS_TRANS_POS));
		}
	} else {
		xfer_len = mps & USB_EP_MPS_SIZE_MASK;
	}

	return xfer_len;
}

/**
  * @brief	Find out best alt setting
  * @note   The smallest alt carrying dwMaxPayloadTransferSize is taken, Ref UVC 1.5 4.3.1.1.
  *         When no alt carries it, or the device never reported it (GET_CUR(PROBE) failed,
  *         leaving 0), the largest alt is taken, so the stream is never short of bandwidth.
  * @param	stream: uvc stream interface
  * @retval None
  */
static void usbh_uvc_find_alt(usbh_uvc_stream_t *stream)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	usb_host_t *host = uvc->host;
	usbh_uvc_setting_t *cur_set = &stream->cur_setting;
	usbh_pipe_t *pipe = &cur_set->pipe;
	usbh_ep_desc_t *ep = NULL;
	u32 xfer_len;
	u32 fit_len = UINT_MAX;
	u32 max_len = 0U;
	u32 XferSize = stream->stream_ctrl.dwMaxPayloadTransferSize;
	u8 fit_idx = 0U;
	u8 max_idx = 0U;
	u8 sel_idx;
	u8 i;

	cur_set->valid = 0;

	for (i = 0U; i < stream->vs_intf->alt_num; i++) {
		ep = stream->vs_intf->altsetting[i].endpoint;
		if (ep == NULL) {
			continue;
		}

		xfer_len = usbh_uvc_get_ep_xfer_len(host, ep);
		if (xfer_len == 0U) {
			continue;
		}

		if ((XferSize != 0U) && (xfer_len >= XferSize) && (xfer_len <= fit_len)) {
			fit_len = xfer_len;
			fit_idx = i;
		}
		if (xfer_len > max_len) {
			max_len = xfer_len;
			max_idx = i;
		}
	}

	/* No alt with an endpoint: valid stays 0 and set_alt() reports the failure */
	if (max_len == 0U) {
		return;
	}

	sel_idx = (fit_len != UINT_MAX) ? fit_idx : max_idx;

	ep = stream->vs_intf->altsetting[sel_idx].endpoint;
	cur_set->altsetting = &stream->vs_intf->altsetting[sel_idx];
	cur_set->bAlternateSetting = ((usbh_itf_desc_t *)cur_set->altsetting->p)->bAlternateSetting;
	cur_set->bInterfaceNumber = cur_set->cur_vs_intf->bInterfaceNumber;
	cur_set->valid = 1U;

	if (fit_len == UINT_MAX) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Fallback alt %d req %u mps %u\n",
				 cur_set->bAlternateSetting, XferSize, max_len);
	}

	pipe->ep_addr = ep->bEndpointAddress;
	pipe->ep_mps = ep->wMaxPacketSize & USB_EP_MPS_SIZE_MASK;
	pipe->ep_interval = ep->bInterval;
	pipe->ep_type = ep->bmAttributes & USB_EP_XFER_TYPE_MASK;
	cur_set->xfer_len = usbh_uvc_get_ep_xfer_len(host, ep);

	if (pipe->pipe_num != 0U) {
		usbh_pipe_close(host, pipe);
		pipe->pipe_num = 0U;
	}

#if USBH_UVC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO, "F Itf/alt:%d/%d\n", cur_set->bInterfaceNumber, cur_set->bAlternateSetting);
#endif
}

/**
  * @brief  Standard control requests handling callback
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_uvc_setup(usb_host_t *host)
{
	usbh_uvc_host_t *uvc = &uvc_host;

	UNUSED(host);

	if ((uvc->cb != NULL) && (uvc->cb->setup != NULL)) {
		uvc->cb->setup();
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Bring a stream up on the alt selected by find_alt(): open its pipe, and on a restart resume the data path
  * @note   The only URB allocation and pipe-open point of every path to the streaming alt.
  * @param  uvc: UVC host handle
  * @param  stream: uvc stream interface
  * @param  restart: 1 when issued by usbh_uvc_start(), which resumes the data path usbh_uvc_stop() halted
  * @retval RTK_SUCCESS, -RTK_ERR_NOMEM if the URBs cannot be allocated, -RTK_ERR_IO otherwise
  */
static int usbh_uvc_set_alt_done(usbh_uvc_host_t *uvc, usbh_uvc_stream_t *stream, u8 restart)
{
	usbh_uvc_setting_t *cur_set = &stream->cur_setting;

	stream->alt_active = 0U;
	if (cur_set->valid != 1U) {
		return -RTK_ERR_IO;
	}

#if (USBH_UVC_USE_HW == 0)
	/* The URBs are sized from cur_setting.xfer_len of this alt: a negotiation freed the old ones,
	 * a start() restart kept them. Allocated here, on every path to the streaming alt, so
	 * that the ISOC IN xfer never receives into a missing URB. */
	if ((stream->urb_buffer == NULL) && (usbh_uvc_stream_alloc_urb_buffer(stream) != RTK_SUCCESS)) {
		return -RTK_ERR_NOMEM;
	}
#endif
	if (usbh_pipe_open(uvc->host, &cur_set->pipe, cur_set->altsetting->endpoint, &usbh_uvc_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open isoc pipe fail\n");
		return -RTK_ERR_IO;
	}
#if USBH_UVC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO,
			 "Alt %d: ep_addr=0x%02x, mps=%d, interval=%d, type=%d, xfer_len=%d\n",
			 cur_set->bAlternateSetting,
			 cur_set->pipe.ep_addr,
			 cur_set->pipe.ep_mps,
			 cur_set->pipe.ep_interval,
			 cur_set->pipe.ep_type,
			 cur_set->xfer_len);
#endif
	stream->alt_active = 1U;
	if (restart != 0U) {
		/* Interface is back on its streaming alt: resume the data path that usbh_uvc_stop()
		 * halted. Resources were kept, so this only re-arms it. */
		return usbh_uvc_stream_start(stream);
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Put a stream on the alt selected by find_alt() through SET_INTERFACE, then bring it up
  * @note   Task context, not the host task, under ctrl_lock. A device with a single alt may STALL
  *         SET_INTERFACE, USB 2.0 9.4.10; any other failure is retried, as some cameras NAK the
  *         status stage for seconds. On a final failure the interface is reset to alt 0 to release
  *         the isochronous bandwidth.
  * @param  uvc: UVC host handle
  * @param  stream: uvc stream interface
  * @param  restart: 1 when issued by usbh_uvc_start(), see usbh_uvc_set_alt_done()
  * @retval Status, refer to usbh_uvc_set_alt_done()
  */
static int usbh_uvc_set_alt(usbh_uvc_host_t *uvc, usbh_uvc_stream_t *stream, u8 restart)
{
	usbh_uvc_setting_t *cur_set = &stream->cur_setting;
	u8 retry = 0U;
	int ret;

	if (cur_set->valid != 1U) {
		/* No alt with an endpoint: nothing to select, no clear needed */
		stream->alt_active = 0U;
		return -RTK_ERR_IO;
	}

	for (;;) {
		ret = usbh_ctrl_set_itf_alt(uvc->host, cur_set->bInterfaceNumber, cur_set->bAlternateSetting);
		/* Fallback for an isoc device with one alt, a bulk device (bAlternateSetting 0) is not supported yet */
		if ((ret == RTK_SUCCESS) || (stream->vs_intf->alt_num == 1U)) {
			return usbh_uvc_set_alt_done(uvc, stream, restart);
		}
		/* A device that left fails every request at once: no retry */
		if ((retry >= USBH_UVC_SET_ALT_RETRY_MAX) || !usbh_uvc_class_dev_is_configured(uvc)) {
			break;
		}
		retry++;
	}

	RTK_LOGS(TAG, RTK_LOG_ERROR, "Set %d/%d err %d\n", cur_set->bInterfaceNumber, cur_set->bAlternateSetting, ret);
	stream->alt_active = 0U;
	if (usbh_uvc_class_dev_is_configured(uvc)) {
		ret = usbh_ctrl_set_itf_alt(uvc->host, cur_set->bInterfaceNumber, 0U);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Set %d/0 err %d\n", cur_set->bInterfaceNumber, ret);
		}
	}

	return -RTK_ERR_IO;
}

/**
  * @brief  Read back the Probe control the device settled on, GET_CUR(PROBE)
  * @param  uvc: UVC host handle
  * @param  stream: uvc stream interface
  * @retval None: a failed or short reply keeps the host values
  */
static void usbh_uvc_probe_update(usbh_uvc_host_t *uvc, usbh_uvc_stream_t *stream)
{
	usbh_uvc_stream_control_t *ctrl = &stream->stream_ctrl;
	u32 rx_len = 0U;
	u32 copy_len;
	u16 size;
	int ret;

	ret = usbh_uvc_stream_ctrl_get_video(stream, 1U, USBH_UVC_GET_CUR, &rx_len);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "P2 err %d\n", ret);
		return;
	}

	/* The tail of request_buf still holds the SET_CUR just sent: only what the device returned
	 * may be taken. Below the UVC 1.0 size, dwMaxPayloadTransferSize is missing, so the reply is
	 * handled as a failed GET_CUR, ref UVC 1.5 4.3.1.1 */
	if (rx_len < USBH_UVC_PROBE_MIN_LEN) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "P2 short %d\n", rx_len);
		return;
	}

	size = usbh_uvc_get_ctrl_len_by_version(uvc->uvc_desc.vc_intf.vcheader->bcdUVC);
	copy_len = MIN(MIN(rx_len, (u32)size), (u32)sizeof(usbh_uvc_stream_control_t));
	DCache_Invalidate((u32)uvc->request_buf, size);
	usb_os_memcpy((void *)ctrl, (const void *)uvc->request_buf, copy_len);
#if USBH_UVC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO, "bmHint: %d\n", ctrl->bmHint);
	RTK_LOGS(TAG, RTK_LOG_INFO, "bFormatIndex: %d\n", ctrl->bFormatIndex);
	RTK_LOGS(TAG, RTK_LOG_INFO, "bFrameIndex: %d\n", ctrl->bFrameIndex);
	RTK_LOGS(TAG, RTK_LOG_INFO, "dwFrameInterval: %d\n", ctrl->dwFrameInterval);
	RTK_LOGS(TAG, RTK_LOG_INFO, "wKeyFrameRate: %d\n", ctrl->wKeyFrameRate);
	RTK_LOGS(TAG, RTK_LOG_INFO, "wPFrameRate: %d\n", ctrl->wPFrameRate);
	RTK_LOGS(TAG, RTK_LOG_INFO, "wCompQuality: %d\n", ctrl->wCompQuality);
	RTK_LOGS(TAG, RTK_LOG_INFO, "wCompWindowSize: %d\n", ctrl->wCompWindowSize);
	RTK_LOGS(TAG, RTK_LOG_INFO, "dwMaxVideoFrameSize: %d\n", ctrl->dwMaxVideoFrameSize);
	RTK_LOGS(TAG, RTK_LOG_INFO, "dwMaxPayloadTransferSize: %d\n", ctrl->dwMaxPayloadTransferSize);
	RTK_LOGS(TAG, RTK_LOG_INFO, "dwClockFrequency: %d\n", ctrl->dwClockFrequency);
	RTK_LOGS(TAG, RTK_LOG_INFO, "bmFramingInfo: %d\n", ctrl->bmFramingInfo);
	RTK_LOGS(TAG, RTK_LOG_INFO, "bPreferredVersion: %d\n", ctrl->bPreferredVersion);
	RTK_LOGS(TAG, RTK_LOG_INFO, "bMinVersion: %d\n", ctrl->bMinVersion);
	RTK_LOGS(TAG, RTK_LOG_INFO, "bMaxVersion: %d\n", ctrl->bMaxVersion);
#endif
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Negotiate the parameters of a stream and put it on its streaming alt
  * @note   Task context, not the host task, under ctrl_lock, see usbh_uvc_set_param(). The flow is
  *         STREAMOFF, SET_INTERFACE(0), Probe SET_CUR / GET_CUR / SET_CUR, Commit SET_CUR, then
  *         SET_INTERFACE(alt). Every step but the last may fail without failing the whole: the final
  *         SET_INTERFACE is the authoritative indicator.
  * @param  stream: uvc stream interface
  * @retval Status, refer to usbh_uvc_set_alt_done()
  */
int usbh_uvc_class_set_param(usbh_uvc_stream_t *stream)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	int ret;

	/* 1. STREAMOFF: stop stream, halt its channel, free old URBs, then SET_INTERFACE(0).
	 * The channel is closed before the URBs are freed: a transfer submitted just before
	 * the stop may still be DMAing into one of them. find_alt() then sees pipe_num 0. */
	usbh_uvc_stream_stop(stream);
	if (stream->cur_setting.pipe.pipe_num != 0U) {
		usbh_pipe_close(uvc->host, &stream->cur_setting.pipe);
	}
	stream->alt_active = 0U;
#if (USBH_UVC_USE_HW == 0)
	usbh_uvc_stream_free_urb_buffer(stream);
#endif

	/* May fail, e.g. a device already at alt 0 */
	ret = usbh_ctrl_set_itf_alt(uvc->host, stream->cur_setting.bInterfaceNumber, 0U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Set %d/0 err %d\n", stream->cur_setting.bInterfaceNumber, ret);
	}

	/* 2. Probe/Commit */
	ret = usbh_uvc_stream_ctrl_set_video(stream, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "P1 err %d\n", ret);
	}

	usbh_uvc_probe_update(uvc, stream);

	ret = usbh_uvc_stream_ctrl_set_video(stream, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "P3 err %d\n", ret);
	}

	ret = usbh_uvc_stream_ctrl_set_video(stream, 0U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "C err %d\n", ret);
	} else if (stream->stream_ctrl.dwMaxVideoFrameSize > stream->frame_buffer_size) {
		/* The frame buffers were sized at usbh_uvc_init() time, long before the device reported
		 * dwMaxVideoFrameSize in PROBE/COMMIT, so they can no longer grow here. Warn only: many
		 * cameras over-report dwMaxVideoFrameSize and still stream fine, so failing the commit
		 * would reject working devices. */
		RTK_LOGS(TAG, RTK_LOG_WARN, "Dev frm size %d > buf %d, frames may be dropped\n",
				 stream->stream_ctrl.dwMaxVideoFrameSize, stream->frame_buffer_size);
	} else {
		/* Committed */
	}

	/* 3. SET_INTERFACE(alt) */
	usbh_uvc_find_alt(stream);
	return usbh_uvc_set_alt(uvc, stream, 0U);
}

/**
  * @brief  Put a stopped stream back on its streaming alt and resume its data path
  * @note   Task context, not the host task, under ctrl_lock, see usbh_uvc_start(). The negotiated
  *         parameters and the selected alt are still valid, so Probe/Commit is not re-run.
  * @param  stream: uvc stream interface
  * @retval Status, refer to usbh_uvc_set_alt_done()
  */
int usbh_uvc_class_restart(usbh_uvc_stream_t *stream)
{
	return usbh_uvc_set_alt(&uvc_host, stream, 1U);
}

/**
  * @brief  Take a stopped stream down to alt 0, so the camera stops sending and the bandwidth is released
  * @note   Task context, under ctrl_lock, see usbh_uvc_stop(). Alt 0 of a VS interface carries no
  *         isochronous endpoint (USB 2.0 9.6.5) and the bandwidth is released with it (5.6.4), so the
  *         streaming pipe is closed here and re-established by usbh_uvc_class_restart().
  * @param  stream: uvc stream interface
  * @retval None
  */
void usbh_uvc_class_reset_alt(usbh_uvc_stream_t *stream)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	int ret;

	/* pipe_num 0 is the core's control channel - never close that one */
	if (stream->cur_setting.pipe.pipe_num != 0U) {
		usbh_pipe_close(uvc->host, &stream->cur_setting.pipe);
	}
	stream->alt_active = 0U;

	ret = usbh_ctrl_set_itf_alt(uvc->host, stream->cur_setting.bInterfaceNumber, 0U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Set %d/0 err %d\n", stream->cur_setting.bInterfaceNumber, ret);
	}
}

/**
  * @brief  Tell whether the device of the class is configured, see the header
  * @param  uvc: UVC host handle
  * @retval true if the device is configured, being set up or set up
  */
bool usbh_uvc_class_dev_is_configured(const usbh_uvc_host_t *uvc)
{
	/* Read once: a detach in the host task on another core may clear it */
	const usb_host_t *host = uvc->host;

	return (host != NULL) && (usbh_dev_is_ready(host) || (usbh_dev_get_state(host) == USBH_STATE_ATTACH));
}

/**
  * @brief  Init UVC class
  * @param  cb: User callback
  * @retval Status
  */
int usbh_uvc_class_init(void)
{
	int ret = RTK_SUCCESS;
	ret = usbh_class_register(&usbh_uvc_driver);

	return ret;
}

/**
  * @brief  Deinit UVC class
  * @retval Result of usbh_class_unregister(): on anything but RTK_SUCCESS nothing was released
  */
int usbh_uvc_class_deinit(void)
{
	return usbh_class_unregister(&usbh_uvc_driver);
}

