/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_cdc_acm.h"

/* Private defines -----------------------------------------------------------*/

/* BUSY budget of a BULK transfer in host ticks, after which the core retries a NAKed one, see
 * usbh_pipe_t::max_timeout_tick. The INTR IN keeps 0, so the core polls it every bInterval. */
#define USB_BULK_OUT_MAX_TIMEOUT_TICK          8000
#define USB_BULK_IN_MAX_TIMEOUT_TICK           100
/* Polls a notification may stay unanswered before the user gets notify(NULL, 0) */
#define USB_INTR_RETRY_MAX_CNT                 10U

/* SET_CONTROL_LINE_STATE wValue: D0 = DTR, D1 = RTS, D15..D2 reserved (Ref PSTN 1.2 6.3.12) */
#define USBH_CDC_ACM_CTRL_LINE_STATE_MASK           0x0003U

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int usbh_cdc_acm_attach(usb_host_t *host);
static void usbh_cdc_acm_detach(usb_host_t *host);
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
static void usbh_cdc_acm_intr_in_done(usb_host_t *host, usbh_xfer_t *xfer);
#endif
static int usbh_cdc_acm_setup(usb_host_t *host);
static bool usbh_cdc_acm_dev_is_configured(const usb_host_t *host);
static int usbh_cdc_acm_ctrl(usb_host_t *host, u8 request, u16 value, u8 *buf, u16 len, u32 *rx_len);
static int usbh_cdc_acm_ctrl_get_line_coding(usb_host_t *host);
static void usbh_cdc_acm_bulk_out_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_acm_bulk_in_done(usb_host_t *host, usbh_xfer_t *xfer);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "ACMH";

/* USB CDC ACM device identification */
static const usbh_dev_id_t cdc_acm_devs[] = {
	{
		/* Match the CDC communication interface down to the ACM subclass so a
		 * composite device (e.g. ACM + ECM, both class 0x02) does not have its
		 * ECM comm interface wrongly claimed by this driver. The ACM data
		 * interface (class 0x0A) carries no distinguishing class, so it is not
		 * matched by any id_table; attach() reaches it by CDC topology and
		 * opens its endpoints directly. */
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS,
		.bInterfaceClass = USB_CDC_CLASS_CODE,
		.bInterfaceSubClass = USB_CDC_SUBCLASS_ACM,
	},
#if CONFIG_USBH_CDC_ACM_4G_DONGLE
	{
		/* Some 4G dongles (e.g. Quectel EG91) expose their AT command
		 * interface as a vendor-specific interface (bInterfaceClass=0xFF,
		 * bInterfaceSubClass=0x00, bInterfaceProtocol=0x00) rather than
		 * using the standard CDC-ACM descriptor (class 0x02 / subclass 0x02).
		 * This entry ensures Phase-1 claims that interface so attach() can
		 * locate and open its bulk endpoints via the vendor-specific path
		 * (usbh_cdc_acm_attach_quectel). Bound to the Quectel VID, the only
		 * vendor taking that path: a vendor-specific interface of any other
		 * device belongs to another driver (e.g. usbh_vendor), and claiming it
		 * here would keep it from that driver after attach() rejects it. */
		.mMatchFlags = USBH_DEV_ID_MATCH_VID | USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS,
		.idVendor = USBH_CDC_ACM_QUECTEL_DONGLE_VID,
		.bInterfaceClass = 0xFF,
		.bInterfaceSubClass = 0x00,
	},
#endif
	{
	},
};

/* USB Host CDC ACM class driver */
static const usbh_class_driver_t usbh_cdc_acm_driver = {
	.id_table = cdc_acm_devs,
	.attach = usbh_cdc_acm_attach,
	.detach = usbh_cdc_acm_detach,
	.setup = usbh_cdc_acm_setup,
};

static usbh_cdc_acm_host_t usbh_cdc_acm_host;

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Dump the CDC ACM pipe (endpoint) information for debugging.
  *         Only active when USBH_CDC_ACM_DEBUG is enabled; compiles to an
  *         empty function otherwise so callers pay no runtime cost.
  * @retval void
  */
static void usbh_cdc_acm_dump_desc(void)
{
#if defined(USBH_CDC_ACM_DEBUG) && USBH_CDC_ACM_DEBUG
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usbh_pipe_t *pipe_info;

	RTK_LOGS(TAG, RTK_LOG_INFO, "--------------------ACM Dump Descriptor Start------------------\n");

	/* Dump CDC control(INTR) pipe info */
	pipe_info = &(cdc->intr_in);
	RTK_LOGS(TAG, RTK_LOG_INFO, "INTR pipe(%d)interval(%d)\n", pipe_info->pipe_num, pipe_info->ep_interval);

	/* Dump ACM data pipe info */
	pipe_info = &(cdc->bulk_out);
	RTK_LOGS(TAG, RTK_LOG_INFO, "BULK out:pipe(%d)interval(%d)\n", pipe_info->pipe_num, pipe_info->ep_interval);

	pipe_info = &(cdc->bulk_in);
	RTK_LOGS(TAG, RTK_LOG_INFO, "BULK in:pipe(%d)interval(%d)\n", pipe_info->pipe_num, pipe_info->ep_interval);

	RTK_LOGS(TAG, RTK_LOG_INFO, "---------------------Dump End-----------------------------\n");
#endif
}

/**
  * @brief  Validate a line coding before it is sent in SET_LINE_CODING
  * @note   Ref PSTN 1.2 Table 17: bDataBits is one of 5/6/7/8/16, bCharFormat selects
  *         1 / 1.5 / 2 stop bits, and bParityType is none/odd/even/mark/space. A value
  *         outside those sets would be sent verbatim, so it is rejected by the caller.
  * @param  data_bits: bDataBits
  * @param  char_format: bCharFormat
  * @param  parity_type: bParityType
  * @retval RTK_SUCCESS when the line coding is legal, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_acm_check_line_coding(u8 data_bits, u8 char_format, u8 parity_type)
{
	if ((data_bits != 5U) && (data_bits != 6U) && (data_bits != 7U) &&
		(data_bits != 8U) && (data_bits != 16U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid data bits %d\n", data_bits);
		return -RTK_ERR_BADARG;
	}

	if (char_format > LINE_CODING_CHAR_FORMAT_2_STOP_BITS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid char format %d\n", char_format);
		return -RTK_ERR_BADARG;
	}

	if (parity_type > LINE_CODING_PARITY_SPACE) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid parity %d\n", parity_type);
		return -RTK_ERR_BADARG;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Load the default line coding, 115200 8N1, for a device that does not report its own
  * @retval None
  */
static void usbh_cdc_acm_set_default_line_coding(void)
{
	usb_cdc_acm_line_coding_t *lc = usbh_cdc_acm_host.line_coding;

	lc->b.dwDteRate = USBH_CDC_ACM_DEFAULT_DTE_RATE;
	lc->b.bCharFormat = LINE_CODING_CHAR_FORMAT_1_STOP_BITS;
	lc->b.bParityType = LINE_CODING_PARITY_NO;
	lc->b.bDataBits = USBH_CDC_ACM_DEFAULT_DATA_BITS;
}

/**
  * @brief  Load the line coding and the control line state setup() applies from the configuration
  * @note   Called by init and again by every attach: a new device starts from the configuration, not from
  *         what an API call set for the previous one, and detach clears the control line state.
  *         char_format/parity_type are used as given because 0 is a valid encoding for both.
  * @retval None
  */
static void usbh_cdc_acm_load_config(void)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	const usbh_cdc_acm_config_t *cfg = cdc->cfg;

	cdc->user_line_coding->b.dwDteRate = (cfg->dte_rate != 0U) ? cfg->dte_rate : USBH_CDC_ACM_DEFAULT_DTE_RATE;
	cdc->user_line_coding->b.bCharFormat = cfg->char_format;
	cdc->user_line_coding->b.bParityType = cfg->parity_type;
	cdc->user_line_coding->b.bDataBits = (cfg->data_bits != 0U) ? cfg->data_bits : USBH_CDC_ACM_DEFAULT_DATA_BITS;
	cdc->ctrl_line_state = cfg->ctrl_line_state;
}

/**
  * @brief  Close every pipe of the class that is open
  * @note   Guarded with pipe_num: an unopened pipe has pipe_num 0, and closing it would halt the control pipe.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_acm_close_pipes(usb_host_t *host)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;

	if (cdc->intr_in.pipe_num != 0U) {
		usbh_pipe_close(host, &cdc->intr_in);
	}
	if (cdc->bulk_in.pipe_num != 0U) {
		usbh_pipe_close(host, &cdc->bulk_in);
	}
	if (cdc->bulk_out.pipe_num != 0U) {
		usbh_pipe_close(host, &cdc->bulk_out);
	}
}

/**
  * @brief  Open one BULK endpoint of the data interface
  * @note   Only a BULK endpoint carries ACM data (Ref CDC 1.2 3.3.2), and each direction is opened once: a second
  *         endpoint of the same direction would overwrite the pipe of the first and leak its channel.
  * @param  host: Host handle
  * @param  ep_desc: Endpoint descriptor
  * @retval RTK_SUCCESS when opened or skipped as not BULK, -RTK_ERR_BADARG on a duplicate direction or an open failure
  */
static int usbh_cdc_acm_open_bulk_ep(usb_host_t *host, usbh_ep_desc_t *ep_desc)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usbh_pipe_t *pipe;
	u32 timeout;

	if ((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) != USB_CH_EP_TYPE_BULK) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Skip EP%02x type %d\n", ep_desc->bEndpointAddress, ep_desc->bmAttributes);
		return RTK_SUCCESS;
	}

	if (USB_EP_IS_IN(ep_desc->bEndpointAddress)) {
		pipe = &cdc->bulk_in;
		timeout = USB_BULK_IN_MAX_TIMEOUT_TICK;
	} else {
		pipe = &cdc->bulk_out;
		timeout = USB_BULK_OUT_MAX_TIMEOUT_TICK;
	}

	if (pipe->pipe_num != 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Dup EP%02x\n", ep_desc->bEndpointAddress);
		return -RTK_ERR_BADARG;
	}

	if (usbh_pipe_open(host, pipe, ep_desc, &usbh_cdc_acm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open EP%02x fail\n", ep_desc->bEndpointAddress);
		return -RTK_ERR_BADARG;
	}
	pipe->max_timeout_tick = timeout;

	return RTK_SUCCESS;
}

/**
  * @brief  Check that both BULK pipes are open
  * @note   ACM data needs a BULK IN and a BULK OUT (Ref CDC 1.2 3.3.2). A path that opened neither, or only
  *         one, would leave pipe_num 0, which is EP0, and ep_mps 0 to the transmit/receive length math.
  * @retval RTK_SUCCESS when both are open, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_acm_check_bulk_pipes(void)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;

	if ((cdc->bulk_in.pipe_num == 0U) || (cdc->bulk_out.pipe_num == 0U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Missing bulk pipe\n");
		return -RTK_ERR_BADARG;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Release a data pipe claimed by an API caller
  * @note   Taken under the critical section so the stores that finished the transfer are visible to the other core
  *         before it can claim again.
  * @param  flag: Busy flag to clear
  * @retval None
  */
static void usbh_cdc_acm_release(u8 *flag)
{
	usb_os_enter_critical();
	*flag = 0U;
	usb_os_exit_critical();
}

/**
  * @brief  Atomically claim an idle data pipe and submit one transfer on it
  * @note   The check and the claim must be one step: two callers, possibly on different cores, could both see the
  *         pipe idle and overwrite each other's buffer. The busy flag keeps the pipe owned until the completion has
  *         been reported to the user; the xfer is only written once it is claimed.
  * @param  host: Host handle
  * @param  xfer: Transfer of that pipe
  * @param  busy: Busy flag of that pipe
  * @param  buf: Transfer buffer
  * @param  len: Transfer length
  * @param  buf_len: Capacity of buf, refer to usbh_xfer_t buf_len
  * @retval RTK_SUCCESS when submitted, RTK_FAIL when the pipe is not open or still in use, the usbh_xfer_submit()
  *         error otherwise
  */
static int usbh_cdc_acm_submit(usb_host_t *host, usbh_xfer_t *xfer, u8 *busy, u8 *buf, u32 len, u32 buf_len)
{
	int ret;

	usb_os_enter_critical();
	/* An unopened pipe has pipe_num 0, which is EP0, and ep_mps 0 */
	if ((xfer->pipe->pipe_num == 0U) || (*busy != 0U)) {
		usb_os_exit_critical();
		return RTK_FAIL;
	}
	*busy = 1U;
	usb_os_exit_critical();

	/* The core ends an N*MPS BULK OUT with a ZLP, see USBH_XFER_ZLP */
	xfer->buf = buf;
	xfer->len = len;
	xfer->buf_len = buf_len;
	ret = usbh_xfer_submit(host, xfer);
	if (ret != RTK_SUCCESS) {
		usbh_cdc_acm_release(busy);
	}

	return ret;
}

/**
  * @brief  Publish line_coding as filled, to usbh_cdc_acm_get_line_coding()
  * @note   Taken under the critical section so the line coding stored before is visible to the other core first.
  * @retval None
  */
static void usbh_cdc_acm_set_line_coding_valid(void)
{
	usb_os_enter_critical();
	usbh_cdc_acm_host.line_coding_valid = 1U;
	usb_os_exit_critical();
}

/**
  * @brief  Tell whether the device of the class is configured, Ref USB 2.0 9.1.1.5
  * @note   True from setup() on, not only once the core marks the device ready: usbh_cdc_acm_cb_t::setup runs
  *         at the end of setup(), once the requests of the class are done, and the application starts its
  *         requests from there.
  * @param  host: Host handle the caller read
  * @retval true if the device is configured, being set up or set up
  */
static bool usbh_cdc_acm_dev_is_configured(const usb_host_t *host)
{
	return (host != NULL) && (usbh_dev_is_ready(host) || (usbh_dev_get_state(host) == USBH_STATE_ATTACH));
}

/**
  * @brief  Release the class requests of the application, see usbh_cdc_acm_claim_ctrl()
  * @retval None
  */
static void usbh_cdc_acm_release_ctrl(void)
{
	usb_os_enter_critical();
	usbh_cdc_acm_host.ctrl_busy = 0U;
	usb_os_exit_critical();
}

/**
  * @brief  Claim the class requests of the application, one at a time
  * @note   The claim keeps the line codings, the data stage of SET/GET_LINE_CODING, owned until
  *         usbh_cdc_acm_release_ctrl(). It is refused once detach or deinit dropped the host handle.
  * @param  host: Host handle the caller read
  * @retval RTK_SUCCESS when claimed, -RTK_ERR_BUSY while another request runs, -RTK_ERR_BADARG without device
  */
static int usbh_cdc_acm_claim_ctrl(usb_host_t *host)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	int ret = -RTK_ERR_BUSY;

	usb_os_enter_critical();
	if ((cdc->host != host) || (!usbh_cdc_acm_dev_is_configured(host))) {
		ret = -RTK_ERR_BADARG;
	} else if (cdc->ctrl_busy == 0U) {
		cdc->ctrl_busy = 1U;
		ret = RTK_SUCCESS;
	} else {
		/* Another request runs */
	}
	usb_os_exit_critical();

	return ret;
}

#if !CONFIG_USBH_CDC_ACM_4G_DONGLE
/**
  * @brief  Find the data interface bound to a comm interface by its Union Functional Descriptor
  * @note   Ref CDC 1.2 5.2.3.2: bControlInterface names the comm interface and bSubordinateInterface0 its data
  *         interface. The bytes come from the device, so every descriptor is bounds-checked before it is read.
  * @param  itf_data: Comm interface data, raw_data covers its CS descriptors
  * @param  comm_itf_num: bInterfaceNumber of that comm interface
  * @retval bInterfaceNumber of the data interface, 0xFF when no matching Union is present
  */
static u8 usbh_cdc_acm_get_union_data_itf(const usbh_itf_t *itf_data, u8 comm_itf_num)
{
	const u8 *end;
	const u8 *desc;

	if (itf_data->raw_data == NULL) {
		return 0xFFU;
	}

	end = itf_data->raw_data + itf_data->raw_data_len;
	desc = usbh_desc_find(itf_data->raw_data, end, USB_CDC_CS_INTERFACE, USB_CDC_FUNC_DESC_UNION);
	while (desc != NULL) {
		if ((desc[0] >= USB_CDC_UNION_FUNC_DESC_MIN_SIZE) && (desc[3] == comm_itf_num)) {
			return desc[4];
		}
		desc = usbh_desc_find(usbh_desc_next(desc, end), end, USB_CDC_CS_INTERFACE, USB_CDC_FUNC_DESC_UNION);
	}

	return 0xFFU;
}
#endif

#if CONFIG_USBH_CDC_ACM_4G_DONGLE

/**
  * @brief  Look up the 4G-dongle parameter entry that matches the device VID/PID.
  */
static const usbh_cdc_acm_param_t *usbh_cdc_acm_find_param(const usbh_cdc_acm_param_t *list, u16 vid, u16 pid)
{
	const usbh_cdc_acm_param_t *item = list;

	while ((item != NULL) && (item->vid != 0U)) {
		if ((item->vid == vid) && (item->pid == pid)) {
			return item;
		}
		item++;
	}
	return NULL;
}

/**
  * @brief  Find an interface descriptor by interface number and alternate setting,
  *         walking the same-class chain returned by usbh_desc_find_itf.
  */
static usbh_itf_desc_t *usbh_cdc_acm_find_itf(usbh_itf_t *itf_data, u8 itf_num, u8 alt_setting)
{
	usbh_itf_desc_t *itf_desc;
	u8 alt_idx;

	while (itf_data != NULL) {
		if ((itf_data->itf_desc_array != NULL) && (itf_data->alt_setting_cnt > 0) &&
			(itf_data->itf_desc_array[0].bInterfaceNumber == itf_num)) {
			for (alt_idx = 0; alt_idx < itf_data->alt_setting_cnt; alt_idx++) {
				itf_desc = &itf_data->itf_desc_array[alt_idx];
				if (itf_desc->bAlternateSetting == alt_setting) {
					return itf_desc;
				}
			}
		}
		itf_data = itf_data->next;
	}
	return NULL;
}

/**
  * @brief  Open the BULK in/out pipes of a CDC data interface descriptor
  * @param  host: Host handle
  * @param  itf_desc: Data interface descriptor
  * @retval RTK_SUCCESS when both BULK pipes are open, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_acm_open_data_eps(usb_host_t *host, usbh_itf_desc_t *itf_desc)
{
	u8 i;

	for (i = 0U; i < itf_desc->bNumEndpoints; i++) {
		if (usbh_cdc_acm_open_bulk_ep(host, &itf_desc->ep_desc_array[i]) != RTK_SUCCESS) {
			return -RTK_ERR_BADARG;
		}
	}

	return usbh_cdc_acm_check_bulk_pipes();
}

/**
  * @brief  Open all endpoints (BULK in/out + INTR in) carried by a Quectel-style
  *         vendor-specific interface.
  * @param  host: Host handle
  * @param  cdc: Class handle
  * @param  itf_desc: Vendor interface descriptor
  * @retval RTK_SUCCESS when both BULK pipes are open, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_acm_open_quectel_eps(usb_host_t *host, usbh_cdc_acm_host_t *cdc, usbh_itf_desc_t *itf_desc)
{
	usbh_ep_desc_t *ep_desc;
	u8 i;

	for (i = 0U; i < itf_desc->bNumEndpoints; i++) {
		ep_desc = &itf_desc->ep_desc_array[i];

		if ((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) == USB_CH_EP_TYPE_INTR) {
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
			/* Only open INTR IN when notification support is enabled; otherwise
			 * the pipe would be opened but never polled or closed (leaked),
			 * because the notify completion / detach() paths are compiled out. */
			if (USB_EP_IS_IN(ep_desc->bEndpointAddress) && (cdc->intr_in.pipe_num == 0U)) {
				if (usbh_pipe_open(host, &cdc->intr_in, ep_desc, &usbh_cdc_acm_driver) != RTK_SUCCESS) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Open intr in pipe fail\n");
					return -RTK_ERR_BADARG;
				}
			}
#else
			UNUSED(cdc);
#endif
		} else if (usbh_cdc_acm_open_bulk_ep(host, ep_desc) != RTK_SUCCESS) {
			return -RTK_ERR_BADARG;
		} else {
			/* BULK opened, or any other type skipped */
		}
	}

	return usbh_cdc_acm_check_bulk_pipes();
}

/**
  * @brief  Attach handler for the standard CDC-ACM 4G topology: comm interface
  *         (param at_line_idx) carries INTR, data interface (comm+1) carries BULK.
  */
static int usbh_cdc_acm_attach_acm_4g(usb_host_t *host, usbh_cdc_acm_host_t *cdc)
{
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	usbh_pipe_t *intr_in = &cdc->intr_in;
	usbh_ep_desc_t *ep_desc;
#endif
	usbh_itf_t *itf_data;
	usbh_itf_desc_t *itf_desc;

	usbh_dev_id_t dev_id_info = {0,};
	u8 comm_itf_num = cdc->param_item->at_line_idx;

	dev_id_info.bInterfaceClass = USB_CDC_COMM_INTERFACE_CLASS_CODE;
	dev_id_info.bInterfaceSubClass = USB_CDC_SUBCLASS_ACM;
	dev_id_info.bInterfaceProtocol = USB_CDC_CTRL_PROTOCOL_COMMON_AT_COMMAND;
	dev_id_info.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;

	itf_data = usbh_desc_find_itf(host, &dev_id_info);
	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get comm itf fail\n");
		return RTK_FAIL;
	}

	itf_desc = usbh_cdc_acm_find_itf(itf_data, comm_itf_num, 0);
	if ((itf_desc == NULL) || (itf_desc->bNumEndpoints != 1)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No comm itf %d\n", comm_itf_num);
		return RTK_FAIL;
	}

	/* Communication interface: already claimed by the core's Phase 1 match
	 * (id_table matches class 0x02 + subclass ACM). */
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	/* Open INTR IN only when notification support is enabled; otherwise
	 * the pipe would be opened but never polled or closed (leaked),
	 * because the notify completion / detach() paths are compiled out. */
	ep_desc = &itf_desc->ep_desc_array[0];
	if (USB_EP_IS_IN(ep_desc->bEndpointAddress) && ((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) == USB_CH_EP_TYPE_INTR)) {
		if (usbh_pipe_open(host, intr_in, ep_desc, &usbh_cdc_acm_driver) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Open intr in pipe fail\n");
			return -RTK_ERR_BADARG;
		}
	}
#endif

	dev_id_info.bInterfaceClass = USB_CDC_DATA_INTERFACE_CLASS_CODE;
	dev_id_info.bInterfaceSubClass = USB_CDC_SUBCLASS_RESERVED;
	dev_id_info.bInterfaceProtocol = USB_CDC_CTRL_PROTOCOL_NO_CLASS_SPECIFIC;
	dev_id_info.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;

	itf_data = usbh_desc_find_itf(host, &dev_id_info);
	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get data itf fail\n");
		return RTK_FAIL;
	}

	itf_desc = usbh_cdc_acm_find_itf(itf_data, comm_itf_num + 1, 1);
	if (itf_desc == NULL) {
		itf_desc = usbh_cdc_acm_find_itf(itf_data, comm_itf_num + 1, 0);
	}
	if (itf_desc == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No data itf with BULK EP\n");
		return RTK_FAIL;
	}
	cdc->data_itf_num = itf_desc->bInterfaceNumber;
	cdc->data_itf_alt = itf_desc->bAlternateSetting;
	cdc->comm_itf_num = comm_itf_num;

	return usbh_cdc_acm_open_data_eps(host, itf_desc);
}

/**
  * @brief  Attach handler for Quectel dongles: a single vendor-specific
  *         interface carries INTR + BULK in + BULK out.
  */
static int usbh_cdc_acm_attach_quectel(usb_host_t *host, usbh_cdc_acm_host_t *cdc)
{
	usbh_itf_t *itf_data;
	usbh_itf_desc_t *itf_desc;
	usbh_dev_id_t dev_id_info = {0,};

	dev_id_info.bInterfaceClass = 0xFF;
	dev_id_info.bInterfaceSubClass = 0x00;
	dev_id_info.bInterfaceProtocol = 0x00;
	dev_id_info.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;

	itf_data = usbh_desc_find_itf(host, &dev_id_info);
	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get vendor itf fail\n");
		return RTK_FAIL;
	}

	itf_desc = usbh_cdc_acm_find_itf(itf_data, cdc->param_item->at_line_idx, 0);
	if ((itf_desc == NULL) || (itf_desc->bNumEndpoints != 3)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No itf %d or EP count err\n", cdc->param_item->at_line_idx);
		return RTK_FAIL;
	}
	cdc->data_itf_num = itf_desc->bInterfaceNumber;
	cdc->data_itf_alt = itf_desc->bAlternateSetting;
	cdc->comm_itf_num = itf_desc->bInterfaceNumber;

	return usbh_cdc_acm_open_quectel_eps(host, cdc, itf_desc);
}

#endif /* CONFIG_USBH_CDC_ACM_4G_DONGLE */

/**
  * @brief  Attach callback.
  * @param  host: Host handle
  * @retval RTK_SUCCESS on success, others on failure.
  */
static int usbh_cdc_acm_attach(usb_host_t *host)
{
	int status = RTK_FAIL;
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;

#if CONFIG_USBH_CDC_ACM_4G_DONGLE
	/* 4G LTE dongle path: recognise the device by VID/PID and use the
	 * vendor-specific topology (Quectel single interface, or param-driven ACM). */
	u16 vid = usbh_dev_get_desc(host)->idVendor;
	u16 pid = usbh_dev_get_desc(host)->idProduct;
	int ret;

	cdc->param_item = usbh_cdc_acm_find_param(cdc->cfg->dongle_param, vid, pid);
	if (cdc->param_item == NULL) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "No 4G cfg for VID=0x%04x PID=0x%04x\n", vid, pid);
		return -RTK_ERR_BADARG;
	}

	if (vid == USBH_CDC_ACM_QUECTEL_DONGLE_VID) {
		ret = usbh_cdc_acm_attach_quectel(host, cdc);
	} else {
		ret = usbh_cdc_acm_attach_acm_4g(host, cdc);
	}
	if (ret != RTK_SUCCESS) {
		/* Roll back any pipe the 4G attach already opened. Otherwise a partial attach
		 * leaks them until physical unplug, since the core only calls detach() for
		 * attached slots. */
		usbh_cdc_acm_close_pipes(host);
		return ret;
	}
	UNUSED(status);
#else
	usbh_itf_t *itf_data;
	usbh_itf_desc_t *comm_itf_desc;
	usbh_itf_desc_t *data_itf_desc;
	usbh_dev_id_t dev_id = {0,};
	usbh_itf_t *node;
	u8 comm_itf_num;
	u8 union_itf_num;
	u8 i;
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	usbh_ep_desc_t *ep_desc;
	usbh_pipe_t *intr_in = &cdc->intr_in;
#endif

	/* Standard CDC-ACM topology: a communication interface (optional INTR
	 * endpoint) immediately followed by a data interface (BULK in/out).
	 *
	 * Match the communication interface by class+subclass only — the ACM
	 * control protocol (bInterfaceProtocol) varies across spec-compliant
	 * devices (0x00 none / 0x01 AT-V.250 / 0x02-0x06 / 0xFF vendor) and does
	 * not identify the interface (PSTN §6.3), so matching a fixed protocol
	 * would reject valid ACM devices.
	 *
	 * Limitation: usbh_desc_find_itf() returns the FIRST matching
	 * comm interface. On a composite device that exposes multiple ACM
	 * functions (e.g. AT + PPP), only the first one is used; the rest are
	 * left claimed by the core (hcd->active_class_driver[]) but never
	 * opened. Use the 4G-dongle path (CONFIG_USBH_CDC_ACM_4G_DONGLE) with a
	 * dongle_param.at_line_idx to select a specific ACM comm interface. */
	dev_id.bInterfaceClass = USB_CDC_COMM_INTERFACE_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_SUBCLASS_ACM;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get comm itf fail\n");
		return -RTK_ERR_BADARG;
	}
	comm_itf_desc = itf_data->itf_desc_array;
	comm_itf_num = comm_itf_desc->bInterfaceNumber;
	cdc->comm_itf_num = comm_itf_num;
	union_itf_num = usbh_cdc_acm_get_union_data_itf(itf_data, comm_itf_num);

	/* Communication interface: already claimed by the core's Phase 1 match
	 * (id_table matches class 0x02 + subclass ACM), no need to re-claim. */

#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	/* The comm interface may legally carry 0 endpoints (no notify INTR EP). */
	if (comm_itf_desc->bNumEndpoints >= 1U) {
		ep_desc = &comm_itf_desc->ep_desc_array[0];
		if (USB_EP_IS_IN(ep_desc->bEndpointAddress) &&
			((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) == USB_CH_EP_TYPE_INTR)) {
			if (usbh_pipe_open(host, intr_in, ep_desc, &usbh_cdc_acm_driver) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Open intr pipe fail\n");
			}
		}
	}
#endif

	/* Get Data Interface */
	dev_id.bInterfaceClass = USB_CDC_DATA_INTERFACE_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_SUBCLASS_RESERVED;
	dev_id.bInterfaceProtocol = USB_CDC_CTRL_PROTOCOL_NO_CLASS_SPECIFIC;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	if (itf_data == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get data itf fail\n");
		status = -RTK_ERR_BADARG;
		goto open_fail;
	}

	/* In a composite device several CDC_DATA interfaces may exist (e.g. ACM
	 * data + ECM data), and taking a foreign one would open another function's
	 * endpoints. The Union Functional Descriptor names this function's data
	 * interface exactly (Ref CDC 1.2 5.2.3.2), so it wins. Without one, use the
	 * standard layout (comm_itf_num + 1), and only as a last resort a data
	 * interface that is the sole one on the device, where no other function can
	 * own it. Anything else is ambiguous and fails the attach. */
	if (union_itf_num == 0xFFU) {
		union_itf_num = (u8)(comm_itf_num + 1U);
	}
	data_itf_desc = NULL;
	for (node = itf_data; node != NULL; node = node->next) {
		if ((node->itf_desc_array != NULL) && (node->itf_desc_array[0].bInterfaceNumber == union_itf_num)) {
			data_itf_desc = node->itf_desc_array;
			break;
		}
	}
	if ((data_itf_desc == NULL) && (itf_data->next == NULL)) {
		data_itf_desc = itf_data->itf_desc_array;
	}
	if (data_itf_desc == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No data itf %d\n", union_itf_num);
		status = -RTK_ERR_BADARG;
		goto open_fail;
	}

	/* Data endpoints of the default setting (Ref CDC 1.2 3.3.2): only BULK ones, one per direction */
	for (i = 0U; i < data_itf_desc->bNumEndpoints; i++) {
		if (usbh_cdc_acm_open_bulk_ep(host, &data_itf_desc->ep_desc_array[i]) != RTK_SUCCESS) {
			status = -RTK_ERR_BADARG;
			goto open_fail;
		}
	}

	/* Both bulk pipes are mandatory for CDC ACM data transfer */
	status = usbh_cdc_acm_check_bulk_pipes();
	if (status != RTK_SUCCESS) {
		goto open_fail;
	}

	/* No SET_INTERFACE: the data endpoints are those of the default setting. The line coding is
	   only sent when the configuration asks for one, see usbh_cdc_acm_setup(). */
#endif

	/* Common tail: shared by the 4G-dongle and the standard CDC-ACM paths. */
	usbh_cdc_acm_load_config();
	cdc->host = host;
	cdc->bulk_out_busy = 0U;
	cdc->bulk_in_busy = 0U;
	cdc->intr_in_busy = 0U;
	cdc->line_coding_valid = 0U;

#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	/* A legal MPS below the 10-byte SERIAL_STATE splits it over two packets (Ref USB 2.0 5.7.3), but a notify
	   transfer receives one packet, so such a notification is reported as notify(NULL, 0).
	   FIXME: when ep_mps < USB_CDC_ACM_INTR_IN_PACKET_SIZE, reassemble the notification in the class: store each
	   packet, re-arm the pipe for the next one, and deliver once the header plus wLength bytes, or a short packet,
	   have arrived. */
	if ((cdc->intr_in.pipe_num != 0U) && (cdc->intr_in.ep_mps < USB_CDC_ACM_INTR_IN_PACKET_SIZE)) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "INTR MPS %d < %d, SERIAL_STATE lost\n", cdc->intr_in.ep_mps, USB_CDC_ACM_INTR_IN_PACKET_SIZE);
	}
#endif

	usbh_cdc_acm_dump_desc();

	if ((cdc->cb != NULL) && (cdc->cb->attached != NULL)) {
		cdc->cb->attached();
	}

	return RTK_SUCCESS;

#if !CONFIG_USBH_CDC_ACM_4G_DONGLE
open_fail:
	/* Roll back any pipe already opened */
	usbh_cdc_acm_close_pipes(host);
	return status;
#endif
}

/**
  * @brief  Detach callback.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_acm_detach(usb_host_t *host)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;

	if ((cdc->cb != NULL) && (cdc->cb->detached != NULL)) {
		cdc->cb->detached();
	}

	usbh_cdc_acm_close_pipes(host);

	/* Device gone: drop the stale host handle and reset state so post-detach
	   transmit/receive calls are rejected by their host/usbh_cdc_acm_dev_is_configured() checks. The closed
	   pipes withdrew their transfers, so no completion clears the busy flags. An application class
	   request in flight was ended by the core with -RTK_ERR_IO before this detach, its caller
	   releases ctrl_busy. */
	usb_os_enter_critical();
	cdc->host = NULL;
	usb_os_exit_critical();
	cdc->bulk_out_busy = 0U;
	cdc->bulk_in_busy = 0U;
	cdc->intr_in_busy = 0U;
	cdc->line_coding_valid = 0U;
	cdc->comm_itf_num = 0U;
	cdc->ctrl_line_state = 0U;
#if CONFIG_USBH_CDC_ACM_4G_DONGLE
	cdc->param_item = NULL;
#endif
}

/**
  * @brief  One class request on the comm interface, waited for
  * @param  host: Host handle
  * @param  request: bRequest, GET_LINE_CODING the only D2H one
  * @param  value: wValue
  * @param  buf: Data stage, NULL for none
  * @param  len: wLength
  * @param  rx_len: Data stage bytes moved, NULL if not needed
  * @retval The usbh_ctrl_xfer() status
  */
static int usbh_cdc_acm_ctrl(usb_host_t *host, u8 request, u16 value, u8 *buf, u16 len, u32 *rx_len)
{
	usbh_setup_req_t setup;

	setup.req.bmRequestType = (u8)(((request == USB_CDC_ACM_GET_LINE_CODING) ? USB_D2H : USB_H2D) | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE);
	setup.req.bRequest = request;
	setup.req.wValue = value;
	setup.req.wIndex = usbh_cdc_acm_host.comm_itf_num;
	setup.req.wLength = len;

	return usbh_ctrl_xfer(host, &setup, buf, rx_len, 0U);
}

/**
  * @brief  GET_LINE_CODING into line_coding
  * @param  host: Host handle
  * @retval RTK_SUCCESS with a whole line coding, -RTK_ERR_IO for a reply shorter than a line coding, the
  *         usbh_ctrl_xfer() error otherwise
  */
static int usbh_cdc_acm_ctrl_get_line_coding(usb_host_t *host)
{
	u32 len = 0U;
	int ret;

	ret = usbh_cdc_acm_ctrl(host, USB_CDC_ACM_GET_LINE_CODING, 0U, usbh_cdc_acm_host.line_coding->d8, USB_CDC_ACM_LINE_CODING_SIZE, &len);
	/* A short reply or a ZLP completes the request too, but leaves the fields it did not carry unset:
	   a line coding is 7 bytes (Ref PSTN 1.2 6.3.11), anything shorter reports none */
	if ((ret == RTK_SUCCESS) && (len < USB_CDC_ACM_LINE_CODING_SIZE)) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Line coding len %d\n", len);
		ret = -RTK_ERR_IO;
	}

	return ret;
}

/**
  * @brief  Setup callback: SET_INTERFACE (data alt, 4G dongle only), SET_LINE_CODING, GET_LINE_CODING and
  *         SET_CONTROL_LINE_STATE, each waited for in place
  * @note   A refused SET_INTERFACE of a non-zero alternate setting is terminal: the BULK endpoints live in that
  *         setting and stay inactive without it. Alternate setting 0 is the one already selected by
  *         SET_CONFIGURATION, and an interface with no other setting may STALL the request (Ref USB 2.0
  *         9.4.10), so it is no error. The line coding and control line requests are only required of a device
  *         that manages a real serial line (Ref PSTN 1.2 6.3.10 - 6.3.12): a refused one is reported and the
  *         sequence goes on, a refused GET_LINE_CODING leaving the default line coding, as ACM-like interfaces
  *         commonly STALL it and retrying cannot make it supported.
  *         SET_LINE_CODING is sent by the 4G path always, by the standard path only for a configured dte_rate,
  *         so a device otherwise keeps the line coding it runs with. SET_CONTROL_LINE_STATE is sent only for a
  *         configured non-zero bitmap: both lines deasserted is the state a device starts in, and deasserting DTR
  *         may end a data call on a 4G module.
  * @param  host: Host handle
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG when the data interface can not be selected
  */
static int usbh_cdc_acm_setup(usb_host_t *host)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	u8 set_line_coding = (cdc->cfg->dte_rate != 0U) ? 1U : 0U;
	int ret;
#if CONFIG_USBH_CDC_ACM_4G_DONGLE
	ret = usbh_ctrl_set_itf_alt(host, cdc->data_itf_num, cdc->data_itf_alt);
	if ((ret != RTK_SUCCESS) && (cdc->data_itf_alt != 0U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Set itf %d alt %d err %d\n", cdc->data_itf_num, cdc->data_itf_alt, ret);
		return -RTK_ERR_BADARG;
	}
	set_line_coding = 1U;
#endif

	if (set_line_coding != 0U) {
		ret = usbh_cdc_acm_ctrl(host, USB_CDC_ACM_SET_LINE_CODING, 0U, cdc->user_line_coding->d8, USB_CDC_ACM_LINE_CODING_SIZE, NULL);
		if (ret != RTK_SUCCESS) {
			/* GET_LINE_CODING may still report what the device runs with */
			RTK_LOGS(TAG, RTK_LOG_WARN, "Set line coding err %d\n", ret);
		}
	}

	ret = usbh_cdc_acm_ctrl_get_line_coding(host);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Get line coding err %d, use default\n", ret);
		usbh_cdc_acm_set_default_line_coding();
	} else if ((cdc->cb != NULL) && (cdc->cb->line_coding_changed != NULL)) {
		cdc->cb->line_coding_changed(cdc->line_coding);
	} else {
		/* No user to tell */
	}

	if (cdc->ctrl_line_state != 0U) {
		ret = usbh_cdc_acm_ctrl(host, USB_CDC_ACM_SET_CONTROL_LINE_STATE, cdc->ctrl_line_state, NULL, 0U, NULL);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Set ctrl line state err %d\n", ret);
		}
	}

	usbh_cdc_acm_set_line_coding_valid();
	if ((cdc->cb != NULL) && (cdc->cb->setup != NULL)) {
		cdc->cb->setup();
	}

	return RTK_SUCCESS;
}

/**
  * @brief  BULK OUT completion
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_acm_bulk_out_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	int status = xfer->status;

	UNUSED(host);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BULK TX fail: %d\n", status);
	}

	/* Release before the callback so the user can submit the next transfer from it */
	usbh_cdc_acm_release(&cdc->bulk_out_busy);
	if ((cdc->cb != NULL) && (cdc->cb->transmitted != NULL)) {
		cdc->cb->transmitted(status);
	}
}

/**
  * @brief  BULK IN completion
  * @note   A request filled with N*MPS bytes ends with a ZLP (Ref USB 2.0 5.8.3), which the core does not fetch
  *         for an IN: the data is reported at once and the pipe stays owned until the ZLP, reported with length 0,
  *         has been read. xfer->len 0 marks that ZLP, receive() never asks for 0 bytes.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_acm_bulk_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	/* Latched before the release: once released, the callback may submit the next transfer on xfer */
	u8 *buf = xfer->buf;
	u32 len = xfer->actual_len;
	int status = xfer->status;

	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BULK RX fail: %d\n", status);
		buf = NULL;
		len = 0U;
	} else if ((len != 0U) && (len == xfer->len) && ((len % xfer->pipe->ep_mps) == 0U)) {
		if ((cdc->cb != NULL) && (cdc->cb->received != NULL)) {
			cdc->cb->received(buf, len, status);
		}
		xfer->len = 0U;
		status = usbh_xfer_submit(host, xfer);
		if (status == RTK_SUCCESS) {
			return;
		}
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BULK RX ZLP fail: %d\n", status);
		buf = NULL;
		len = 0U;
	} else {
		/* Short packet, or the trailing ZLP */
	}

	usbh_cdc_acm_release(&cdc->bulk_in_busy);
	if ((cdc->cb != NULL) && (cdc->cb->received != NULL)) {
		cdc->cb->received(buf, len, status);
	}
}

#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
/**
  * @brief  Deliver one received notification to the user
  * @note   The callback carries no notification code, so only SERIAL_STATE, the one notification an ACM
  *         device sends with data (Ref PSTN 1.2 6.5.4), hands its payload over. Every other code, and a
  *         packet too short to hold the 8-byte header (Ref CDC 1.2 6.3), is reported as notify(NULL, 0)
  *         so the user still re-arms the pipe but never parses a payload of another layout.
  * @param  buf: Received data
  * @param  len: Received length
  * @param  status: Transfer status
  * @retval None
  */
static void usbh_cdc_acm_report_notify(u8 *buf, u32 len, int status)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	u32 data_len;

	if ((len >= USB_CDC_NOTIFY_HDR_LEN) && (buf[0] == (USB_D2H | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE)) &&
		(buf[1] == USB_CDC_ACM_NOTIFY_SERIAL_STATE)) {
		/* SERIAL_STATE always carries the 2-byte UART state bitmap, any other wLength is malformed */
		data_len = (u32)buf[6] | ((u32)buf[7] << 8U);
		if ((data_len == USB_CDC_ACM_INTR_IN_DATA_SIZE) && (len >= (USB_CDC_NOTIFY_HDR_LEN + data_len))) {
			cdc->cb->notify(&buf[USB_CDC_NOTIFY_HDR_LEN], data_len, status);
			return;
		}
	}

	cdc->cb->notify(NULL, 0U, status);
}

/**
  * @brief  INTR IN completion
  * @note   The core polls the NAKed endpoint again every bInterval, so the transfer stays pending for as long as
  *         the device has nothing to report.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_acm_intr_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	/* Latched before the release, see usbh_cdc_acm_bulk_in_done() */
	u8 *buf = xfer->buf;
	u32 len = xfer->actual_len;
	int status = xfer->status;

	UNUSED(host);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "INTR RX fail: %d\n", status);
	}

	usbh_cdc_acm_release(&cdc->intr_in_busy);
	if ((cdc->cb != NULL) && (cdc->cb->notify != NULL)) {
		if (status == RTK_SUCCESS) {
			usbh_cdc_acm_report_notify(buf, len, status);
		} else {
			cdc->cb->notify(NULL, 0U, status);
		}
	}
}
#endif

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Init CDC ACM class
  * @param  cb: User callback
  * @param  cfg: Class configuration
  * @retval Status
  */
int usbh_cdc_acm_init(const usbh_cdc_acm_cb_t *cb, const usbh_cdc_acm_config_t *cfg)
{
	int ret = RTK_SUCCESS;
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;

	if (cb == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	if (cfg == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cfg\n");
		return -RTK_ERR_BADARG;
	}

	/* line_coding is only allocated by a successful init and freed by deinit: a second init would leak it and
	   register the driver twice */
	if (cdc->line_coding != NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Already init\n");
		return -RTK_ERR_BADARG;
	}

	/* The line coding is what the device is actually programmed with, so an illegal
	   combination has to be rejected here rather than being sent on the wire
	   (Ref PSTN 1.2 Table 17). */
	if (usbh_cdc_acm_check_line_coding((cfg->data_bits != 0U) ? cfg->data_bits : USBH_CDC_ACM_DEFAULT_DATA_BITS,
									   cfg->char_format, cfg->parity_type) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	if ((cfg->ctrl_line_state & ~USBH_CDC_ACM_CTRL_LINE_STATE_MASK) != 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid ctrl line state %02x\n", cfg->ctrl_line_state);
		return -RTK_ERR_BADARG;
	}

	RTK_LOGS(TAG, RTK_LOG_DEBUG, "Config:\n");
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* dte_rate: %d\n", cfg->dte_rate);
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* data_bits: %d\n", cfg->data_bits);
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* char_format: %d\n", cfg->char_format);
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* parity_type: %d\n", cfg->parity_type);
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* ctrl_line_state: %02x\n", cfg->ctrl_line_state);

	/* Published before anything that reads it: attach() resolves the 4G dongle table
	   through cdc->cfg. */
	cdc->cfg = cfg;

	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "User init err %d\n", ret);
			return ret;
		}
	}

	/* GET_LINE_CODING returns 7 bytes, but its data stage reserves a whole EP0 packet */
	cdc->line_coding = (usb_cdc_acm_line_coding_t *)usb_os_malloc(USB_MAX_EP0_SIZE);
	if (cdc->line_coding == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Malloc line code fail\n");
		ret = -RTK_ERR_NOMEM;
		goto init_fail;
	}
	cdc->user_line_coding = (usb_cdc_acm_line_coding_t *)usb_os_malloc(sizeof(usb_cdc_acm_line_coding_t));
	if (cdc->user_line_coding == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Malloc user line code fail\n");
		ret = -RTK_ERR_NOMEM;
		goto init_fail;
	}

	usbh_cdc_acm_load_config();
	cdc->cb = cb;

	/* Each data pipe carries one transfer the core drives, see usbh_cdc_acm_submit() */
	cdc->bulk_out_xfer.pipe = &cdc->bulk_out;
	cdc->bulk_out_xfer.complete = usbh_cdc_acm_bulk_out_done;
	cdc->bulk_out_xfer.flags = USBH_XFER_ZLP;
	cdc->bulk_in_xfer.pipe = &cdc->bulk_in;
	cdc->bulk_in_xfer.complete = usbh_cdc_acm_bulk_in_done;
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	cdc->intr_in_xfer.pipe = &cdc->intr_in;
	cdc->intr_in_xfer.complete = usbh_cdc_acm_intr_in_done;
#endif

#if CONFIG_USBH_CDC_ACM_4G_DONGLE
	cdc->param_item = NULL;
#endif

	/* Last: once registered, the host task may attach and read everything set above */
	ret = usbh_class_register(&usbh_cdc_acm_driver);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Register class fail %d\n", ret);
		goto init_fail;
	}

	return RTK_SUCCESS;

init_fail:
	/* Undo in reverse order, user resources last as they were taken first */
	usb_os_mfree((void *)cdc->user_line_coding);
	cdc->user_line_coding = NULL;
	usb_os_mfree((void *)cdc->line_coding);
	cdc->line_coding = NULL;
	cdc->cb = NULL;
	cdc->cfg = NULL;
	if (cb->deinit != NULL) {
		cb->deinit();
	}
	return ret;
}

/**
  * @brief  Deinit CDC ACM class
  */
void usbh_cdc_acm_deinit(void)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;

	/* First, before anything is freed: on RTK_SUCCESS no attach/setup/detach or
	 * completion of this class runs any more and an EP0 request it left in flight is halted.
	 * Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_cdc_acm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

	if ((cdc->cb != NULL) && (cdc->cb->deinit != NULL)) {
		cdc->cb->deinit();
	}

	/* Refuse new application class requests, then wait out one still running: it ends within its
	 * timeout, and the line codings it uses are freed below */
	usb_os_enter_critical();
	cdc->host = NULL;
	usb_os_exit_critical();
	while (cdc->ctrl_busy != 0U) {
		usb_os_sleep_ms(1U);
	}

	if (host != NULL) {
		cdc->bulk_out_busy = 0U;
		cdc->bulk_in_busy = 0U;
		cdc->intr_in_busy = 0U;
		cdc->line_coding_valid = 0U;
		usbh_cdc_acm_close_pipes(host);
	}

	usb_os_mfree((void *)cdc->line_coding);
	cdc->line_coding = NULL;
	usb_os_mfree((void *)cdc->user_line_coding);
	cdc->user_line_coding = NULL;
}

/**
* @brief  Set the control line status (PSTN §6.3.12), waited for
* @param  bitmap: Control Signal Bitmap: D0=DTR, D1=RTS
* @retval RTK_SUCCESS on success, others on failure.
*/
int usbh_cdc_acm_set_control_line_state(u16 bitmap)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;
	int ret;

	if ((host == NULL) || ((bitmap & ~USBH_CDC_ACM_CTRL_LINE_STATE_MASK) != 0U)) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_cdc_acm_claim_ctrl(host);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ret = usbh_cdc_acm_ctrl(host, USB_CDC_ACM_SET_CONTROL_LINE_STATE, bitmap, NULL, 0U, NULL);
	if (ret == RTK_SUCCESS) {
		cdc->ctrl_line_state = bitmap;
	}
	usbh_cdc_acm_release_ctrl();

	return ret;
}

/**
* @brief  Send break signal (PSTN §6.3.13), waited for
* @param  duration_ms: Break duration in ms; 0xFFFF = continuous; 0x0000 = end break
* @retval RTK_SUCCESS on success, others on failure.
*/
int usbh_cdc_acm_send_break(u16 duration_ms)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;
	int ret;

	if (host == NULL) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_cdc_acm_claim_ctrl(host);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ret = usbh_cdc_acm_ctrl(host, USB_CDC_ACM_SEND_BREAK, duration_ms, NULL, 0U, NULL);
	usbh_cdc_acm_release_ctrl();

	return ret;
}

/**
* @brief  Set the line coding parameters (PSTN §6.3.10 SET_LINE_CODING) and read back the one in effect
*         (PSTN §6.3.11 GET_LINE_CODING), waited for
* @param  line_coding: Line coding data to apply
* @retval RTK_SUCCESS on success, others on failure.
*/
int usbh_cdc_acm_set_line_coding(usb_cdc_acm_line_coding_t *line_coding)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;
	usb_cdc_acm_line_coding_t *lc;
	usb_cdc_acm_line_coding_t *ulc;
	int ret;

	if ((host == NULL) || (line_coding == NULL)) {
		return -RTK_ERR_BADARG;
	}

	/* Rejected here as in init, rather than sent and STALLed */
	if (usbh_cdc_acm_check_line_coding(line_coding->b.bDataBits, line_coding->b.bCharFormat, line_coding->b.bParityType) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_cdc_acm_claim_ctrl(host);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	lc = cdc->line_coding;
	ulc = cdc->user_line_coding;
	ulc->b.dwDteRate = line_coding->b.dwDteRate;
	ulc->b.bCharFormat = line_coding->b.bCharFormat;
	ulc->b.bParityType = line_coding->b.bParityType;
	ulc->b.bDataBits = line_coding->b.bDataBits;

	ret = usbh_cdc_acm_ctrl(host, USB_CDC_ACM_SET_LINE_CODING, 0U, ulc->d8, USB_CDC_ACM_LINE_CODING_SIZE, NULL);
	if (ret == RTK_SUCCESS) {
		/* Report what the device now runs with, which it may have adjusted from the request (Ref PSTN 1.2
		   6.3.11), so the user always learns the line coding actually in effect */
		if (usbh_cdc_acm_ctrl_get_line_coding(host) != RTK_SUCCESS) {
			/* No usable line coding back, and a short reply may have overwritten part of line_coding: what
			   the device runs with is the line coding it accepted */
			lc->b.dwDteRate = ulc->b.dwDteRate;
			lc->b.bCharFormat = ulc->b.bCharFormat;
			lc->b.bParityType = ulc->b.bParityType;
			lc->b.bDataBits = ulc->b.bDataBits;
		}
		/* Not for a device that left meanwhile */
		if ((cdc->host == host) && (cdc->cb != NULL) && (cdc->cb->line_coding_changed != NULL)) {
			cdc->cb->line_coding_changed(lc);
		}
	}
	usbh_cdc_acm_release_ctrl();

	return ret;
}

/**
* @brief  Get the line coding the device runs with, as last read by the class setup or usbh_cdc_acm_set_line_coding()
* @param  line_coding: Pointer to store the retrieved line coding data
* @retval RTK_SUCCESS on success, others on failure.
*/
int usbh_cdc_acm_get_line_coding(usb_cdc_acm_line_coding_t *line_coding)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;
	int ret = RTK_FAIL;

	if ((host == NULL) || (line_coding == NULL)) {
		return -RTK_ERR_BADARG;
	}

	if (usbh_cdc_acm_dev_is_configured(host)) {
		usb_cdc_acm_line_coding_t *lc = cdc->line_coding;
		usb_cdc_acm_line_coding_t *ulc = line_coding;
		/* line_coding is the DMA target of GET_LINE_CODING: a copy taken while usbh_cdc_acm_set_line_coding()
		   runs could mix old and new bytes. Until setup() has filled it, during ATTACH, it holds nothing. */
		usb_os_enter_critical();
		if ((cdc->line_coding_valid == 0U) || (cdc->ctrl_busy != 0U)) {
			ret = -RTK_ERR_BUSY;
		} else {
			ulc->b.dwDteRate = lc->b.dwDteRate;
			ulc->b.bCharFormat = lc->b.bCharFormat;
			ulc->b.bParityType = lc->b.bParityType;
			ulc->b.bDataBits = lc->b.bDataBits;
			ret = RTK_SUCCESS;
		}
		usb_os_exit_critical();
	}

	return ret;
}

/**
  * @brief  Start to transfer data via BULK OUT pipe
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval RTK_SUCCESS on success, others on failure.
  */
int usbh_cdc_acm_transmit(u8 *buf, u32 len)
{
	int ret = RTK_FAIL;
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;

	if ((host == NULL) || (buf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	/* The HAL would only fail the DMA later as an opaque transfer error */
	if (!USB_IS_MEM_DMA_ALIGNED(buf)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "TX buf unaligned\n");
		return -RTK_ERR_BADARG;
	}

	if (usbh_cdc_acm_dev_is_configured(host)) {
		ret = usbh_cdc_acm_submit(host, &cdc->bulk_out_xfer, &cdc->bulk_out_busy, buf, len, len);
	}

	return ret;
}

/**
  * @brief  Start to receive data via BULK IN pipe
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval RTK_SUCCESS on success, others on failure.
  */
int usbh_cdc_acm_receive(u8 *buf, u32 len)
{
	int ret = RTK_FAIL;
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;
	usbh_pipe_t *pipe = &cdc->bulk_in;
	u32 xfer_len;

	if ((host == NULL) || (buf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	if (!USB_IS_MEM_DMA_ALIGNED(buf)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "RX buf unaligned\n");
		return -RTK_ERR_BADARG;
	}

	if (usbh_cdc_acm_dev_is_configured(host)) {
		/* The controller receives whole packets, each adjusted to the DWORD boundary, so ask for
		   no more than the packets that fit in buf; the device keeps the rest for the next one */
		xfer_len = usb_get_max_payload_len(len, pipe->ep_mps);
		if (xfer_len == 0U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "RX buf %u < mps %u\n", len, pipe->ep_mps);
			return -RTK_ERR_BADARG;
		}
		ret = usbh_cdc_acm_submit(host, &cdc->bulk_in_xfer, &cdc->bulk_in_busy, buf, xfer_len, len);
	}

	return ret;
}

#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
/**
  * @brief  Start to receive notify data via INTERRUPT IN pipe
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval RTK_SUCCESS on success, others on failure.
  */
int usbh_cdc_acm_receive_notification(u8 *buf, u32 len)
{
	int ret = RTK_FAIL;
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	usb_host_t *host = cdc->host;
	usbh_pipe_t *pipe = &cdc->intr_in;
	u32 xfer_len;

	if ((host == NULL) || (buf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	if (!USB_IS_MEM_DMA_ALIGNED(buf)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Notify buf unaligned\n");
		return -RTK_ERR_BADARG;
	}

	/* An unopened pipe has pipe_num == 0; arming it would target the control pipe. */
	if (pipe->pipe_num == 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No intr in pipe\n");
		return -RTK_ERR_BADARG;
	}

	if (usbh_cdc_acm_dev_is_configured(host)) {
		/* One notification fits in one MPS packet, and the controller may fill all of it */
		xfer_len = pipe->ep_mps;
		if (len < usb_get_dma_len(xfer_len, pipe->ep_mps)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Notify buf %u < mps %u\n", len, xfer_len);
			return -RTK_ERR_BADARG;
		}
		/* ep_interval is in host ticks, 125 us at HS and 1 ms otherwise */
		cdc->intr_in_xfer.timeout_ms = USB_INTR_RETRY_MAX_CNT * MAX((u32)pipe->ep_interval / ((usbh_dev_get_speed(host) == USB_SPEED_HIGH) ? 8U : 1U), 1U);
		ret = usbh_cdc_acm_submit(host, &cdc->intr_in_xfer, &cdc->intr_in_busy, buf, xfer_len, len);
	}

	return ret;
}
#endif

/**
  * @brief  Get the BULK IN max packet size
  * @retval Max packet size
  */
u16 usbh_cdc_acm_get_bulk_ep_mps(void)
{
	usbh_cdc_acm_host_t *cdc = &usbh_cdc_acm_host;
	return cdc->bulk_in.ep_mps;
}
