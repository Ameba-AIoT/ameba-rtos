/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usb_os.h"
#include "usbh_cdc_ncm.h"
#include "usbh_rtl815x.h"

/* Private defines -----------------------------------------------------------*/

/* ============================================================================
 * Buffer size configuration (tune here)
 * ----------------------------------------------------------------------------
 * All NCM host RX/TX buffer sizes are collected here for easy modification.
 * Increasing these raises throughput potential at the cost of more RAM.
 *
 * Direction reference (Host perspective):
 *   TX = BULK OUT (host → device)
 *   RX = BULK IN  (device → host)
 * ==========================================================================*/

/* RX: Single BULK IN receive buffer — holds one received NTB (device→host).
 * Also clamps ntb_in_max_size / ntb_out_max_size from device negotiation. */
#define USBH_CDC_NCM_RX_NTB_BUF_SIZE                    (2048U * 4U)   /* 8 KB */

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
/* TX (aggregation): Per ping‑pong buffer for coalescing multiple datagrams
 * before submitting one multi-frame NTB. Two buffers (tx_agg_buf[0/1])
 * each of this size. Larger RAM for higher burst throughput. */
#define USBH_CDC_NCM_TX_AGG_BUF_SIZE                    (2048U * 4U) /* 8 KB */
#else
/* TX (non‑aggregation): Single NTB buffer for one datagram per OUT transfer.
 * Small footprint — holds NTH16 + NDP16 + one Ethernet frame (~1514 B). */
#define USBH_CDC_NCM_TX_BUF_SIZE                        2048U        /* 2 KB */
#endif

/* Control-transfer string buffer length (MAC string descriptor). */
#define USBH_CDC_NCM_MAC_STR_BUF_LEN                          32U            /* String buffer length for MAC descriptor */

/* Consecutive non-STALL BULK errors: logged on the first and every LOG_STEP-th, the device is re-enumerated at MAX */
#define USBH_CDC_NCM_XFER_ERR_LOG_STEP                       100U
#define USBH_CDC_NCM_XFER_ERR_MAX_CNT                        1000U

/* BUSY budget of a BULK transfer in host ticks (125 us at HS), after which the core retries a NAKed
 * one, see usbh_pipe_t::max_timeout_tick */
#define USBH_CDC_NCM_BULK_OUT_BUSY_MAX_CNT                 (8U * 10U)
#define USBH_CDC_NCM_BULK_IN_IDLE_MAX_CNT                  (8U * 10U)

/* INTR IN poll period in host ticks while the link is down: fixed, independent of a tiny
 * bInterval, see usbh_pipe_t::max_timeout_tick */
#define USBH_CDC_NCM_INTR_POLL_MAX_CNT                     (8U * 5U)

/* INTR IN poll period in ms once the link is up, to check the link status less often */
#define USBH_CDC_NCM_ETH_STATUS_CHECK_TIME                  300U

/* CLEAR_FEATURE(ENDPOINT_HALT) attempts before the device is re-enumerated */
#define USBH_CDC_NCM_HALT_RETRY_MAX_CNT                    3U

/* A failed mandatory setup request is sent again after USBH_CDC_NCM_CTRL_RETRY_MS, within the setup budget of the core */
#define USBH_CDC_NCM_CTRL_RETRY_MS                         100U


/* Private types -------------------------------------------------------------*/

/**
 * @brief NCM dongle MAC source type.
 */
typedef enum {
	CDC_NCM_MAC_UNINIT = 0U,        /**< MAC not yet initialized */
	CDC_NCM_MAC_DONGLE_SUPPLY,      /**< Extracted from dongle iMACAddress string */
	CDC_NCM_MAC_UPPER_LAYER_SET,    /**< Provided by app via usbh_cdc_ncm_config_t::mac_value */
	CDC_NCM_MAC_RANDOM_SET,         /**< Randomly generated (dongle has no valid MAC) */
} usbh_cdc_ncm_dongle_mac_type_t;

/* NCM state */
typedef enum {
	CDC_NCM_STATE_IDLE = 0U,
	CDC_NCM_STATE_XFER,
	CDC_NCM_STATE_ERROR,      /* Clearing a halted endpoint, or given up and waiting for the re-enumeration */
} usbh_cdc_ncm_state_t;


/* Private macros ------------------------------------------------------------*/

/* Ethernet header length, the datagram payload starts this far into a datagram */
#define USB_CDC_NCM_ETH_HDR_LEN         14U

/* Private function prototypes -----------------------------------------------*/

static int usbh_cdc_ncm_attach(usb_host_t *host);
static void usbh_cdc_ncm_detach(usb_host_t *host);
static int usbh_cdc_ncm_setup(usb_host_t *host);
static void usbh_cdc_ncm_bulk_out_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_ncm_bulk_in_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_ncm_intr_in_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_ncm_start_rx(usb_host_t *host);
#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
static void usbh_cdc_ncm_agg_reset_buf(u8 b);
static int usbh_cdc_ncm_agg_launch(void);
#else
static int usbh_cdc_ncm_bulk_send(const u8 *buf, u32 len);
#endif
static int usbh_cdc_ncm_cb_intr_receive(u8 *buf, u32 length);
static int usbh_cdc_ncm_cb_bulk_send(int state);
static void usbh_cdc_ncm_tx_status_check(void);
static void usbh_cdc_ncm_deinit_all_pipe(void);
static void usbh_cdc_ncm_halt(usb_host_t *host, const usbh_pipe_t *pipe);
#if USBH_CDC_NCM_STATE_TRACE_ENABLE
static void usbh_cdc_ncm_trace_task_init(void);
static void usbh_cdc_ncm_trace_task_deinit(void);
#endif

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "NCMH";

/* USB CDC NCM device identification */
static const usbh_dev_id_t usbh_cdc_ncm_devs[] = {
	{
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO,
		.bInterfaceClass = USB_CDC_COMM_INTERFACE_CLASS_CODE,
		.bInterfaceSubClass = USB_CDC_NCM_SUBCLASS_CODE,
		.bInterfaceProtocol = 0x00,
	},
	{
	},
};

/* USB Host CDC NCM class driver */
static const usbh_class_driver_t usbh_cdc_ncm_driver = {
	.id_table = usbh_cdc_ncm_devs,
	.attach  = usbh_cdc_ncm_attach,
	.detach  = usbh_cdc_ncm_detach,
	.setup   = usbh_cdc_ncm_setup,
};

static usbh_cdc_ncm_host_t usbh_cdc_ncm_host;


/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/* USB basic functions */

static u16 usbh_cdc_ncm_get_eth_status_check_time(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	if ((cdc->host != NULL) && (usbh_dev_get_speed(cdc->host) == USB_SPEED_HIGH)) {
		return (u16)(8U * USBH_CDC_NCM_ETH_STATUS_CHECK_TIME);
	}

	return (u16)USBH_CDC_NCM_ETH_STATUS_CHECK_TIME;
}

/**
  * @brief  Check whether the device has completed enumeration.
  * @note   Any context, it only reads the device state.
  * @return RTK_SUCCESS if enumeration is complete, -RTK_ERR_BUSY otherwise.
  */
static int usbh_cdc_ncm_check_enum_status(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	if ((cdc->host != NULL) && (usbh_dev_is_ready(cdc->host))) {
		return RTK_SUCCESS;
	}

	return -RTK_ERR_BUSY;
}

/* Add parse to get the ethernet status */
static int usbh_cdc_ncm_cb_intr_receive(u8 *buf, u32 length)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	if ((buf != NULL) && (length >= 8U)) {
		/* A1 00 00 00 01 00 00 00 - Network Connection */
		if (length == 8 && buf[0] == 0xA1 && buf[1] == USB_CDC_NOTIFY_NETWORK_CONNECTION) {
			cdc->eth_hw_connect = buf[2];
			/* Polled less often while the link is up */
			cdc->intr_rx.pipe.max_timeout_tick = (cdc->eth_hw_connect != 0U) ? usbh_cdc_ncm_get_eth_status_check_time() :
												 USBH_CDC_NCM_INTR_POLL_MAX_CNT;
		}
		/* A1 2A 00 00 01 00 00 08  00 00 00 00 00 00 00 00 - Connection Speed Change: not used */
	}

	return RTK_SUCCESS;
}

/* USB CDC NCM control functions */

/**
  * @brief  Settle the MAC for a device that supplies no usable one
  * @note   A MAC the user supplied is kept. Otherwise a random locally administered unicast one is used (Ref IEEE
  *         802 9.2): I/G bit 0 so it is never a group address, U/L bit 1 so it can not clash with a vendor one.
  * @retval None
  */
static void usbh_cdc_ncm_set_fallback_mac(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	if (cdc->mac_src_type != CDC_NCM_MAC_UPPER_LAYER_SET) {
		if (usbh_cdc_mac_random(cdc->mac) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "TRNG fail, MAC from time\n");
		}
		cdc->mac_src_type = CDC_NCM_MAC_RANDOM_SET;
	}
	cdc->mac_valid = 1U;
	RTK_LOGS(TAG, RTK_LOG_WARN, "Fallback mac[%02x %02x %02x %02x %02x %02x]\n", cdc->mac[0], cdc->mac[1], cdc->mac[2], cdc->mac[3],
			 cdc->mac[4], cdc->mac[5]);
}

/**
  * @brief  Get mac string descriptor
  * @note   A device that refuses the string, or returns no usable MAC, gets the fallback rather than being retried:
  *         the answer does not change, and retrying only ran into the class setup timeout that drops the class.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ncm_read_mac_str(usb_host_t *host)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	u32 len = 0U;
	int status;

	if ((cdc->mac_src_type == CDC_NCM_MAC_UPPER_LAYER_SET)
		&& ((usbh_rtl815x_get_cap(cdc->vid, cdc->pid) & USBH_RTL815X_CAP_MAC) != 0U)) {
		/* Programmed into the dongle later, see usbh_cdc_ncm_config_dongle_mac() */
		RTK_LOGS(TAG, RTK_LOG_INFO, "Upper set mac[%02x %02x %02x %02x %02x %02x]\n",
				 cdc->mac[0], cdc->mac[1], cdc->mac[2],
				 cdc->mac[3], cdc->mac[4], cdc->mac[5]);
		return;
	}

	status = usbh_ctrl_get_str(host, cdc->iMACAddressStringId, cdc->dongle_ctrl_buf, USBH_CDC_NCM_MAC_STR_BUF_LEN, &len);
	if ((status == RTK_SUCCESS) && (usbh_cdc_str_desc_to_mac(cdc->dongle_ctrl_buf, len, cdc->mac) == RTK_SUCCESS)) {
		cdc->mac_src_type = CDC_NCM_MAC_DONGLE_SUPPLY;
		cdc->mac_valid = 1U;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Dongle mac[%02x %02x %02x %02x %02x %02x]\n",
				 cdc->mac[0], cdc->mac[1], cdc->mac[2],
				 cdc->mac[3], cdc->mac[4], cdc->mac[5]);
	} else {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Get MAC str %d err %d\n", cdc->iMACAddressStringId, status);
		usbh_cdc_ncm_set_fallback_mac();
	}
}

/**
  * @brief  Tell whether a failed mandatory setup request is sent again, after USBH_CDC_NCM_CTRL_RETRY_MS
  * @note   Host task, from setup(). Bounded by the setup budget of the core, USBH_CLASS_SETUP_TIMEOUT_MS: a request
  *         past it ends with -RTK_ERR_TIMEOUT. A transfer error, which the core already retried, or a device that
  *         left ends it at once.
  * @param  ret: Status of the failed request
  * @param  what: Request name for the log
  * @retval true to send it again
  */
static bool usbh_cdc_ncm_ctrl_retry_due(int ret, const char *what)
{
	RTK_LOGS(TAG, RTK_LOG_ERROR, "%s err %d\n", what, ret);
	if ((ret == -RTK_ERR_IO) || (ret == -RTK_ERR_TIMEOUT)) {
		return false;
	}
	usb_os_sleep_ms(USBH_CDC_NCM_CTRL_RETRY_MS);

	return true;
}

/**
  * @brief  Get NCM NTB Parameters into dongle_ctrl_buf, waited for
  * @param  host: Host handle
  * @retval The usbh_ctrl_xfer() status
  */
static int usbh_cdc_ncm_ctrl_get_ntb_parameters(usb_host_t *host)
{
	usbh_setup_req_t setup;
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	setup.req.bmRequestType = USB_D2H | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest = USB_CDC_NCM_GET_NTB_PARAMETERS;
	setup.req.wValue = 0U;
	/* Class-specific NCM requests target the Communication (control) interface */
	setup.req.wIndex = cdc->ctrl_itf_id;
	setup.req.wLength = sizeof(usb_cdc_ncm_ntb_parameters_t);

	return usbh_ctrl_xfer(host, &setup, cdc->dongle_ctrl_buf, NULL, 0U);
}

/**
  * @brief  Set NCM NTB Input Size, waited for
  * @param  host: Host handle
  * @retval The usbh_ctrl_xfer() status
  */
static int usbh_cdc_ncm_ctrl_set_ntb_input_size(usb_host_t *host)
{
	usbh_setup_req_t setup;
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	setup.req.bmRequestType = USB_H2D | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest = USB_CDC_NCM_SET_NTB_INPUT_SIZE;
	setup.req.wValue = 0U;
	/* Class-specific NCM requests target the Communication (control) interface */
	setup.req.wIndex = cdc->ctrl_itf_id;
	setup.req.wLength = 4U;

	/* Write ntb_in_max_size into dongle_ctrl_buf */
	cdc->dongle_ctrl_buf[0] = (u8)(cdc->ntb_in_max_size & 0xFF);
	cdc->dongle_ctrl_buf[1] = (u8)((cdc->ntb_in_max_size >> 8) & 0xFF);
	cdc->dongle_ctrl_buf[2] = (u8)((cdc->ntb_in_max_size >> 16) & 0xFF);
	cdc->dongle_ctrl_buf[3] = (u8)((cdc->ntb_in_max_size >> 24) & 0xFF);

	return usbh_ctrl_xfer(host, &setup, cdc->dongle_ctrl_buf, NULL, 0U);
}

/******************Realtek vendor-specific register access*********************/
/**
  * @brief  Read one dword register of a Realtek dongle into dongle_ctrl_buf, sent again while it fails, see
  *         usbh_cdc_ncm_ctrl_retry_due()
  * @param  host: Host handle
  * @param  reg: PLA register address, dword aligned
  * @param  what: Request name for the log
  * @retval The last usbh_rtl815x_read_reg() status
  */
static int usbh_cdc_ncm_rtl_reg_read(usb_host_t *host, u16 reg, const char *what)
{
	int ret;

	do {
		ret = usbh_rtl815x_read_reg(host, reg, usbh_cdc_ncm_host.dongle_ctrl_buf);
	} while ((ret != RTK_SUCCESS) && usbh_cdc_ncm_ctrl_retry_due(ret, what));

	return ret;
}

/**
  * @brief  Write the enabled bytes of one dword register of a Realtek dongle from dongle_ctrl_buf, sent again
  *         while it fails, see usbh_cdc_ncm_ctrl_retry_due()
  * @param  host: Host handle
  * @param  reg: PLA register address, dword aligned
  * @param  byte_en: USBH_RTL815X_BYTE_EN_xxx, the bytes of dongle_ctrl_buf actually written
  * @param  what: Request name for the log
  * @retval The last usbh_rtl815x_write_reg() status
  */
static int usbh_cdc_ncm_rtl_reg_write(usb_host_t *host, u16 reg, u16 byte_en, const char *what)
{
	int ret;

	do {
		ret = usbh_rtl815x_write_reg(host, reg, byte_en, usbh_cdc_ncm_host.dongle_ctrl_buf);
	} while ((ret != RTK_SUCCESS) && usbh_cdc_ncm_ctrl_retry_due(ret, what));

	return ret;
}

/******************Set MAC for Realtek dongle, Ref r8152 __rtl8152_set_mac_address() *****************/
/**
  * @brief  Program the MAC into a Realtek dongle, Ref r8152 __rtl8152_set_mac_address(), waited for
  * @param  host: Host handle
  * @retval RTK_SUCCESS, or the status of the step that kept failing
  */
static int usbh_cdc_ncm_config_dongle_mac(usb_host_t *host)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	int ret;

	if ((cdc->mac_src_type == CDC_NCM_MAC_DONGLE_SUPPLY) || ((usbh_rtl815x_get_cap(cdc->vid, cdc->pid) & USBH_RTL815X_CAP_MAC) == 0U)) {
		/* Non-Realtek dongle or MAC from dongle string: skip vendor write */
		return RTK_SUCCESS;
	}

	do {
		ret = usbh_rtl815x_set_mac(host, cdc->mac, cdc->dongle_ctrl_buf);
	} while ((ret != RTK_SUCCESS) && usbh_cdc_ncm_ctrl_retry_due(ret, "Set MAC"));
	if (ret == RTK_SUCCESS) {
		cdc->mac_valid = 1;
		RTK_LOGS(TAG, RTK_LOG_INFO, "MAC set success\n");
	}

	return ret;
}

/**
  * @brief  Run the NCM control sequence, each request waited for: the MAC, SET_INTERFACE, GET_NTB_PARAMETERS,
  *         SET_NTB_INPUT_SIZE, then the Realtek dongle settings (RCR, MAC)
  * @note   Host task, from setup(). SET_INTERFACE and the Realtek register accesses are sent again every
  *         USBH_CDC_NCM_CTRL_RETRY_MS while they fail, see usbh_cdc_ncm_ctrl_retry_due(), and fail the setup once that
  *         is spent. The MAC string and the NTB requests are optional: the fallback MAC and the default NTB sizes
  *         are used instead.
  * @param  host: Host handle
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG when a mandatory request kept failing
  */
static int usbh_cdc_ncm_ctrl_setting(usb_host_t *host)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usb_cdc_ncm_ntb_parameters_t *params = (usb_cdc_ncm_ntb_parameters_t *)cdc->dongle_ctrl_buf;
	int ret;

	/* No string index: there is nothing to read, the fallback MAC is set by the descriptor parsing */
	if (cdc->iMACAddressStringId != 0U) {
		usbh_cdc_ncm_read_mac_str(host);
	}

	do {
		ret = usbh_ctrl_set_itf_alt(host, cdc->data_itf_id, cdc->data_alt_set);
	} while ((ret != RTK_SUCCESS) && usbh_cdc_ncm_ctrl_retry_due(ret, "NCM alt setting"));
	if (ret != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_cdc_ncm_ctrl_get_ntb_parameters(host);
	if (ret == RTK_SUCCESS) {
		/* Store NTB parameters */
		cdc->ntb_params = *params;
		/* wNdpOutAlignment shall be a power of 2 and at least 4 (NCM 1.0 Table 6-3); the TX path
		   places the NDP by it, so fall back to the default for a value that breaks the rule */
		if ((cdc->ntb_params.wNdbOutAlignment < USB_CDC_NCM_DATAGRAM_ALIGN) ||
			((cdc->ntb_params.wNdbOutAlignment & (cdc->ntb_params.wNdbOutAlignment - 1U)) != 0U)) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Bad NDP align %d\n", cdc->ntb_params.wNdbOutAlignment);
			cdc->ntb_params.wNdbOutAlignment = USB_CDC_NCM_DATAGRAM_ALIGN;
		}
		cdc->ntb_in_max_size = params->dwNtbInMaxSize;
		cdc->ntb_out_max_size = params->dwNtbOutMaxSize;

		/* IN direction: we must never let the device send more than our RX buffer,
		 * so clamp before SET_NTB_INPUT_SIZE echoes the value back to the device.
		 * OUT direction: dwNtbOutMaxSize is the device's own limit and is only
		 * used to cap what we build, so keep it verbatim (the TX helpers clamp it
		 * against the local TX buffer). */
		if (cdc->ntb_in_max_size > USBH_CDC_NCM_RX_NTB_BUF_SIZE) {
			cdc->ntb_in_max_size = USBH_CDC_NCM_RX_NTB_BUF_SIZE;
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "NCM NTB: InMax=%d OutMax=%d\n",
				 cdc->ntb_in_max_size, cdc->ntb_out_max_size);
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get NTB params err\n");
		/* Use defaults, and drop the previous device's framing parameters: 0 selects the defaults too */
		usb_os_memset((void *)&cdc->ntb_params, 0, sizeof(usb_cdc_ncm_ntb_parameters_t));
		cdc->ntb_in_max_size = USB_CDC_NCM_DEFAULT_NTB_INPUT_SIZE;
		cdc->ntb_out_max_size = USB_CDC_NCM_DEFAULT_NTB_INPUT_SIZE;
	}

	ret = usbh_cdc_ncm_ctrl_set_ntb_input_size(host);
	if (ret == RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Set NTB Input Size: %d\n", cdc->ntb_in_max_size);
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Set NTB input size err\n");
	}

	if ((usbh_rtl815x_get_cap(cdc->vid, cdc->pid) & USBH_RTL815X_CAP_RCR) != 0U) {
		usb_os_memset((void *)cdc->rcr, 0, 4);
		ret = usbh_cdc_ncm_rtl_reg_read(host, USBH_RTL815X_PLA_RCR, "Get RCR");
		if (ret != RTK_SUCCESS) {
			return -RTK_ERR_BADARG;
		}
		usb_os_memcpy((void *)cdc->rcr, (const void *)cdc->dongle_ctrl_buf, CDC_NCM_CTRL_REG_BUF_LEN);

		/* Own unicast and broadcast, Ref r8152 rtl8152_set_rx_mode() without promiscuous or multicast mode:
		 * the multicast hash table (PLA_MAR) is never programmed, so RCR_AM is left off */
		cdc->rcr[0] = (u8)((cdc->rcr[0] & ~USBH_RTL815X_RCR_ACPT_ALL) | USBH_RTL815X_RCR_AB | USBH_RTL815X_RCR_APM);
		usb_os_memcpy((void *)cdc->dongle_ctrl_buf, (const void *)cdc->rcr, CDC_NCM_CTRL_REG_BUF_LEN);
		ret = usbh_cdc_ncm_rtl_reg_write(host, USBH_RTL815X_PLA_RCR, USBH_RTL815X_BYTE_EN_DWORD, "Set RCR");
		if (ret != RTK_SUCCESS) {
			return -RTK_ERR_BADARG;
		}
	}

	if (usbh_cdc_ncm_config_dongle_mac(host) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Find the Union Functional Descriptor of the comm interface, Ref CDC 1.2 5.2.3.2
  * @note   Only a Union whose bControlInterface names this interface is taken: a composite device may carry
  *         another function's.
  * @param  itf_data: Comm interface data
  * @retval The descriptor, NULL if absent or truncated
  */
static const u8 *usbh_cdc_ncm_find_union(const usbh_itf_t *itf_data)
{
	const u8 *end;
	const u8 *desc;

	if (itf_data->raw_data == NULL) {
		return NULL;
	}

	end = itf_data->raw_data + itf_data->raw_data_len;
	desc = usbh_desc_find(itf_data->raw_data, end, USB_CDC_CS_INTERFACE, USB_CDC_FUNC_DESC_UNION);
	while (desc != NULL) {
		if ((desc[0] >= USB_CDC_UNION_FUNC_DESC_MIN_SIZE) && (desc[3] == itf_data->itf_desc_array[0].bInterfaceNumber)) {
			return desc;
		}
		desc = usbh_desc_find(usbh_desc_next(desc, end), end, USB_CDC_CS_INTERFACE, USB_CDC_FUNC_DESC_UNION);
	}

	return NULL;
}

/**
  * @brief  Check that an interface descriptor carries exactly one BULK IN and one BULK OUT endpoint
  * @param  itf_desc: Interface descriptor (one alternate setting)
  * @param  bulk_in: Set to the BULK IN endpoint
  * @param  bulk_out: Set to the BULK OUT endpoint
  * @retval RTK_SUCCESS when both are present and no other endpoint is, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_ncm_check_data_eps(usbh_itf_desc_t *itf_desc, usbh_ep_desc_t **bulk_in, usbh_ep_desc_t **bulk_out)
{
	usbh_ep_desc_t *ep;
	u8 i;

	*bulk_in = NULL;
	*bulk_out = NULL;

	/* Ref NCM 1.0 5.3: the data interface carries one BULK IN and one BULK OUT, nothing else */
	if (itf_desc->bNumEndpoints != 2U) {
		return -RTK_ERR_BADARG;
	}

	for (i = 0U; i < itf_desc->bNumEndpoints; i++) {
		ep = &itf_desc->ep_desc_array[i];
		if ((ep->bmAttributes & USB_EP_XFER_TYPE_MASK) != USB_CH_EP_TYPE_BULK) {
			return -RTK_ERR_BADARG;
		}
		if (USB_EP_IS_IN(ep->bEndpointAddress)) {
			*bulk_in = ep;
		} else {
			*bulk_out = ep;
		}
	}

	return ((*bulk_in != NULL) && (*bulk_out != NULL)) ? RTK_SUCCESS : -RTK_ERR_BADARG;
}

/**
  * @brief  Locate the NCM function of the device
  * @note   Read only, shared by attach() and usbh_cdc_ncm_check_config() so a configuration that passes the
  *         check is one attach() takes. The comm interface carries one INTR IN endpoint (Ref NCM 1.0 5.2). The
  *         data interface has protocol 0x01 (NTB) and is the one its Union names, falling back to the only one
  *         present; its operational setting is the one with the BULK pair (Ref NCM 1.0 5.3, alternate setting 0
  *         has no endpoint). A device off these rules is refused on purpose rather than bound to a guessed
  *         interface.
  * @param  host: Host handle
  * @param  ctrl: Set to the comm interface data
  * @param  data: Set to the operational data interface setting
  * @retval RTK_SUCCESS when the whole function is found, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_ncm_find_function(usb_host_t *host, usbh_itf_t **ctrl, usbh_itf_desc_t **data)
{
	usbh_dev_id_t dev_id = {0U};
	usbh_itf_t *itf_data;
	usbh_itf_desc_t *itf_desc;
	usbh_ep_desc_t *ep;
	usbh_ep_desc_t *bulk_in;
	usbh_ep_desc_t *bulk_out;
	const u8 *union_desc;
	u8 data_itf_num = 0xFFU;
	u8 alt_idx;

	*data = NULL;

	dev_id.bInterfaceClass = USB_CDC_COMM_INTERFACE_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_NCM_SUBCLASS_CODE;
	dev_id.bInterfaceProtocol = 0x00U;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	if ((itf_data == NULL) || (itf_data->itf_desc_array == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get if fail\n");
		return -RTK_ERR_BADARG;
	}

	itf_desc = &itf_data->itf_desc_array[0];
	ep = &itf_desc->ep_desc_array[0];
	if ((itf_desc->bNumEndpoints != 1U) || ((ep->bmAttributes & USB_EP_XFER_TYPE_MASK) != USB_CH_EP_TYPE_INTR) ||
		!USB_EP_IS_IN(ep->bEndpointAddress)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Bad ctrl EP\n");
		return -RTK_ERR_BADARG;
	}
	*ctrl = itf_data;

	union_desc = usbh_cdc_ncm_find_union(itf_data);
	if (union_desc != NULL) {
		data_itf_num = union_desc[4];
	}

	/* Protocol 0x01 (NTB) keeps a composite device's other CDC-Data interface (e.g. ACM's, 0x00) out */
	dev_id.bInterfaceClass = USB_CDC_DATA_INTERFACE_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_SUBCLASS_RESERVED;
	dev_id.bInterfaceProtocol = USB_CDC_DATA_PROTOCOL_NETWORK_TRANSFER_BLOCK;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	/* Without a Union only a sole data interface is unambiguous */
	if ((data_itf_num == 0xFFU) && ((itf_data == NULL) || (itf_data->next != NULL))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No union\n");
		return -RTK_ERR_BADARG;
	}
	while ((itf_data != NULL) && (itf_data->itf_desc_array != NULL) && (data_itf_num != 0xFFU) &&
		   (itf_data->itf_desc_array[0].bInterfaceNumber != data_itf_num)) {
		itf_data = itf_data->next;
	}
	if ((itf_data == NULL) || (itf_data->itf_desc_array == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No data if %d\n", data_itf_num);
		return -RTK_ERR_BADARG;
	}

	for (alt_idx = 0U; alt_idx < itf_data->alt_setting_cnt; alt_idx++) {
		if (usbh_cdc_ncm_check_data_eps(&itf_data->itf_desc_array[alt_idx], &bulk_in, &bulk_out) == RTK_SUCCESS) {
			*data = &itf_data->itf_desc_array[alt_idx];
			return RTK_SUCCESS;
		}
	}

	RTK_LOGS(TAG, RTK_LOG_ERROR, "No bulk pair\n");
	return -RTK_ERR_BADARG;
}

/**
  * @brief  Take the endpoints and descriptor indices of the attached device
  * @note   Every field written here describes the device being attached, and is reset first so nothing of a
  *         previous device survives into this one.
  * @param  host: Host handle
  * @retval RTK_SUCCESS on success, -RTK_ERR_BADARG when the device is no usable NCM function
  */
static int usbh_cdc_ncm_parse_itf_desc(usb_host_t *host)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	const u8 *desc;
	usbh_itf_t *ctrl_itf;
	usbh_itf_desc_t *data_itf_desc;
	usbh_ep_desc_t *bulk_in;
	usbh_ep_desc_t *bulk_out;

	cdc->vid = usbh_dev_get_desc(host)->idVendor;
	cdc->pid = usbh_dev_get_desc(host)->idProduct;
	cdc->iMACAddressStringId = 0U;

	if (usbh_cdc_ncm_find_function(host, &ctrl_itf, &data_itf_desc) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	/* Save the Communication (control) interface number for class-specific requests */
	cdc->ctrl_itf_id = ctrl_itf->itf_desc_array[0].bInterfaceNumber;

	desc = usbh_desc_find_cs_itf(ctrl_itf, USB_CDC_FUNC_DESC_ETHERNET_NETWORKING, (u8)sizeof(usb_cdc_ncm_ethernet_function_desc_t));
	if (desc != NULL) {
		cdc->iMACAddressStringId = ((const usb_cdc_ncm_ethernet_function_desc_t *)(const void *)desc)->iMACAddress;
		RTK_LOGS(TAG, RTK_LOG_INFO, "NCM Mac string id(%d)\n", cdc->iMACAddressStringId);
	}

	desc = usbh_desc_find_cs_itf(ctrl_itf, USB_CDC_NCM_FUNC_DESC, (u8)sizeof(usb_cdc_ncm_function_desc_t));
	if (desc != NULL) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "NCM version 0x%04x caps 0x%02x\n", ((const usb_cdc_ncm_function_desc_t *)(const void *)desc)->bcdNcmVersion,
				 ((const usb_cdc_ncm_function_desc_t *)(const void *)desc)->bmNetworkCapabilities);
	}

	if (cdc->iMACAddressStringId == 0U) {
		/* No Ethernet Functional Descriptor (or no MAC string index): there is nothing to read, so setup()
		 * skips the MAC string and the user or a random MAC is used */
		RTK_LOGS(TAG, RTK_LOG_WARN, "No MAC str\n");
		usbh_cdc_ncm_set_fallback_mac();
	}

	usb_os_memcpy((void *)&cdc->intr_rx.ep_desc, (const void *)&ctrl_itf->itf_desc_array[0].ep_desc_array[0], sizeof(usbh_ep_desc_t));

	/* Already passed in usbh_cdc_ncm_find_function(), called again for the endpoint pointers */
	if (usbh_cdc_ncm_check_data_eps(data_itf_desc, &bulk_in, &bulk_out) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}
	usb_os_memcpy((void *)&cdc->bulk_rx.ep_desc, (const void *)bulk_in, sizeof(usbh_ep_desc_t));
	usb_os_memcpy((void *)&cdc->bulk_tx.ep_desc, (const void *)bulk_out, sizeof(usbh_ep_desc_t));

	cdc->data_itf_id = data_itf_desc->bInterfaceNumber;
	cdc->data_alt_set = data_itf_desc->bAlternateSetting;
	RTK_LOGS(TAG, RTK_LOG_INFO, "Get NCM data if(%d)alt(%d)\n", cdc->data_itf_id, cdc->data_alt_set);

	return RTK_SUCCESS;
}

/* Datagram alignment constraints for the NTBs the host sends (OUT direction).
 * NCM 1.0 Table 6-3 keeps separate In/Out sets and the device validates an OUT
 * NTB against the Out fields, so the TX path must never use the In ones. Each
 * helper falls back to the spec default only when the device reports 0. */
static u16 usbh_cdc_ncm_tx_divisor(void)
{
	u16 d = usbh_cdc_ncm_host.ntb_params.wNdbOutDivisor;
	return (d == 0U) ? USB_CDC_NCM_DATAGRAM_ALIGN : d;
}

/* Required residue of a datagram offset modulo the divisor. Ref NCM 1.0 3.3.4: wNdpOutPayloadRemainder
 * places the payload past the Ethernet header, so the datagram itself starts USB_CDC_NCM_ETH_HDR_LEN
 * earlier, Ref Linux cdc_ncm_setup() */
static u16 usbh_cdc_ncm_tx_remainder(void)
{
	u16 div = usbh_cdc_ncm_tx_divisor();
	u16 rem = usbh_cdc_ncm_host.ntb_params.wNdbOutPayloadRemainder;

	if (rem >= div) {
		rem = 0U;
	}
	return (u16)((rem + div - (USB_CDC_NCM_ETH_HDR_LEN % div)) % div);
}

/* NDP alignment required by the device (host-to-device), default 4 */
static u16 usbh_cdc_ncm_tx_ndp_align(void)
{
	u16 a = usbh_cdc_ncm_host.ntb_params.wNdbOutAlignment;
	return (a == 0U) ? USB_CDC_NCM_DATAGRAM_ALIGN : a;
}

/* Smallest offset >= off that satisfies (offset % divisor) == payload remainder */
static u32 usbh_cdc_ncm_tx_align_dg(u32 off)
{
	u16 div = usbh_cdc_ncm_tx_divisor();
	u16 rem = usbh_cdc_ncm_tx_remainder();
	u32 cur = off % div;

	if (cur == rem) {
		return off;
	}
	return (cur < rem) ? (off + (rem - cur)) : (off + div - (cur - rem));
}

/* Usable NTB size: never exceed the local buffer nor the device's dwNtbOutMaxSize */
static u32 usbh_cdc_ncm_tx_max_ntb(u32 buf_size)
{
	u32 limit = usbh_cdc_ncm_host.ntb_out_max_size;

	if ((limit == 0U) || (limit > buf_size)) {
		limit = buf_size;
	}
	return limit;
}

#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
/**
  * @brief  Build an NTB16 frame for transmission
  *         Wraps the Ethernet frame with NTH16 + NDP16 headers
  * @param  eth_buf: Ethernet frame data
  * @param  eth_len: Ethernet frame length
  * @param  ntb_buf: Output NTB buffer
  * @param  ntb_len: Output NTB length (returned)
  * @retval Status
  */
static int usbh_cdc_ncm_build_ntb16_frame(const u8 *eth_buf, u16 eth_len, u8 *ntb_buf, u16 *ntb_len)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usb_cdc_ncm_nth16_t *nth;
	usb_cdc_ncm_ndp16_t *ndp;
	u32 ndp_align;
	u32 ndp_offset;
	u32 datagram_offset;

	if ((eth_buf == NULL) || (eth_len == 0U) || (ntb_buf == NULL) || (ntb_len == NULL)) {
		return -RTK_ERR_BADARG;
	}

	/* Reject oversized frames before any memcpy into the static tx buffer. */
	if (eth_len > USB_CDC_NCM_MAX_ETHERNET_FRAME_SIZE) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "TX frame too large: %d\n", eth_len);
		return -RTK_ERR_BADARG;
	}

	/* NDP offset: right after the NTH16, aligned as the device requires */
	ndp_align = usbh_cdc_ncm_tx_ndp_align();
	ndp_offset = (USB_CDC_NCM_NTH16_LENGTH + (ndp_align - 1U)) & ~(ndp_align - 1U);

	/* Datagram offset: after the NDP, honoring wNdbOutDivisor / wNdbOutPayloadRemainder */
	datagram_offset = usbh_cdc_ncm_tx_align_dg(ndp_offset + USB_CDC_NCM_NDP16_MIN_LENGTH);

	/* Guard before any write: the offsets come from device parameters, and the framed NTB
	 * (the NDP lies below datagram_offset) must fit both the tx buffer and the device's
	 * dwNtbOutMaxSize, otherwise the device may drop the whole NTB. */
	if ((datagram_offset + eth_len) > usbh_cdc_ncm_tx_max_ntb(USBH_CDC_NCM_TX_BUF_SIZE)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "NTB too big: %d\n", datagram_offset + eth_len);
		return -RTK_ERR_BADARG;
	}

	/* NTH16 at start of NTB */
	nth = (usb_cdc_ncm_nth16_t *)ntb_buf;
	nth->dwSignature = USB_CDC_NCM_NTH16_SIGNATURE;
	nth->wHeaderLength = USB_CDC_NCM_NTH16_LENGTH;
	nth->wSequence = cdc->ntb_sequence;
	cdc->ntb_sequence++;

	/* NDP16 at ndp_offset */
	ndp = (usb_cdc_ncm_ndp16_t *)(ntb_buf + ndp_offset);
	ndp->dwSignature = USB_CDC_NCM_NDP16_NOCRC_SIGNATURE;
	ndp->wLength = USB_CDC_NCM_NDP16_MIN_LENGTH; /* 8-byte header + 1 datagram entry + 1 terminator entry */
	ndp->wNextFpIndex = 0; /* Last NDP */

	/* Fill NDP entries */
	ndp->aEntry[0].wDatagramIndex = (u16)datagram_offset;
	ndp->aEntry[0].wDatagramLength = eth_len;
	/* Terminator entry */
	ndp->aEntry[1].wDatagramIndex = 0;
	ndp->aEntry[1].wDatagramLength = 0;

	/* Copy Ethernet frame */
	usb_os_memcpy((void *)(ntb_buf + datagram_offset), (const void *)eth_buf, eth_len);

	/* Calculate total NTB length */
	*ntb_len = (u16)(datagram_offset + eth_len);

	/* Update NTH block length */
	nth->wBlockLength = *ntb_len;

	nth->wFpIndex = (u16)ndp_offset;

	return RTK_SUCCESS;
}
#endif /* !CONFIG_USBH_CDC_NCM_TX_AGGREGATION */

/**
  * @brief  Parse a received NTB16 block and deliver every Ethernet datagram it
  *         contains. An NTB may pack multiple datagrams across one or more NDPs,
  *         so the full NDP chain is walked and each datagram is passed to the
  *         upper layer in place (zero-copy).
  * @param  ntb_buf: Received NTB data
  * @param  ntb_len: Received NTB length (actual bytes transferred)
  * @retval Number of datagrams delivered, or negative on header error
  */
static int usbh_cdc_ncm_parse_ntb16_block(u8 *ntb_buf, u32 ntb_len)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usb_cdc_ncm_nth16_t *nth;
	usb_cdc_ncm_ndp16_t *ndp;
	const usb_cdc_ncm_ndp16_entry_t *entries;
	u16 ndp_offset;
	u16 prev_offset;
	u16 entry_cnt;
	u16 i;
	u32 block_len;
	int delivered = 0;

	if (ntb_buf == NULL || ntb_len < USB_CDC_NCM_NTH16_LENGTH) {
		return -RTK_ERR_BADARG;
	}

	nth = (usb_cdc_ncm_nth16_t *)ntb_buf;

	/* Verify NTH16 signature */
	if (nth->dwSignature != USB_CDC_NCM_NTH16_SIGNATURE) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "NTH sig mismatch 0x%08x\n", nth->dwSignature);
		return -RTK_ERR_BADARG;
	}

	/* Trust the actual transfer size; wBlockLength is only used to bound the walk */
	block_len = nth->wBlockLength;
	if ((block_len == 0) || (block_len > ntb_len)) {
		block_len = ntb_len;
	}

	/* Walk the NDP chain (wFpIndex -> wNextFpIndex, 0 terminates).
	 * The chain must strictly move forward: a device (or a corrupted NTB) pointing
	 * wNextFpIndex back at the current or an earlier NDP passes every bounds and
	 * signature check below, so without the progress test the same datagrams would
	 * be delivered forever and the host task would never return. */
	ndp_offset = nth->wFpIndex;
	prev_offset = 0;
	while (ndp_offset != 0) {
		/* Ref NCM 1.0 3.3.1/3.3.2: an NDP lies past the NTH16 on a 4-byte boundary, which also keeps the
		 * packed header reads below on their natural alignment */
		if ((ndp_offset < USB_CDC_NCM_NTH16_LENGTH) || ((ndp_offset & 0x3U) != 0U)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Bad NDP off %d\n", ndp_offset);
			break;
		}
		if (((u32)ndp_offset + USB_CDC_NCM_NDP16_MIN_LENGTH) > block_len) {
			break;
		}
		if (ndp_offset <= prev_offset) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "NDP chain loop: off=%d prev=%d\n", ndp_offset, prev_offset);
			break;
		}
		prev_offset = ndp_offset;

		ndp = (usb_cdc_ncm_ndp16_t *)(ntb_buf + ndp_offset);

		/* Verify NDP16 signature (no-CRC variant) */
		if (ndp->dwSignature != USB_CDC_NCM_NDP16_NOCRC_SIGNATURE) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "NDP sig mismatch 0x%08x\n", ndp->dwSignature);
			break;
		}

		/* Datagram entries = (wLength - NDP16 header) / 4; last entry is a 0,0 terminator */
		if (ndp->wLength < (USB_CDC_NCM_NDP16_MIN_LENGTH - USB_CDC_NCM_NDP16_ENTRY_LENGTH)) {
			break;
		}
		/* The whole NDP (header + entry array, wLength bytes) must lie within the
		 * block, otherwise reading aEntry[i] below would run past the buffer. */
		if (((u32)ndp_offset + ndp->wLength) > block_len) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "NDP exceeds block: off=%d wLength=%d blk=%d\n",
					 ndp_offset, ndp->wLength, block_len);
			break;
		}
		entry_cnt = (ndp->wLength - USB_CDC_NCM_NDP16_HEADER_LENGTH) / USB_CDC_NCM_NDP16_ENTRY_LENGTH;

		/* Address the entry array through a pointer rather than ndp->aEntry[i]:
		 * aEntry is declared with 2 elements as a place-holder, while a real NDP
		 * carries entry_cnt of them (bounds-checked against block_len just above),
		 * so indexing the declared array would be out of bounds. */
		entries = (const usb_cdc_ncm_ndp16_entry_t *)(ntb_buf + ndp_offset + USB_CDC_NCM_NDP16_HEADER_LENGTH);

		for (i = 0; i < entry_cnt; i++) {
			u16 dg_index = entries[i].wDatagramIndex;
			u16 dg_len = entries[i].wDatagramLength;

			/* Null entry terminates the datagram list */
			if ((dg_index == 0) || (dg_len == 0)) {
				break;
			}

			/* A datagram lies past the NTH16 and within wBlockLength (Ref NCM 1.0 3.3.2); bytes past the
			 * block are not part of this NTB */
			if ((dg_index < USB_CDC_NCM_NTH16_LENGTH) || (((u32)dg_index + dg_len) > block_len)) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "NCM data exceeds NTB len\n");
				break;
			}

			if ((cdc->cb != NULL) && (cdc->cb->received != NULL)) {
				cdc->cb->received(ntb_buf + dg_index, dg_len);
			}
			delivered++;
		}

		ndp_offset = ndp->wNextFpIndex;
	}

	return delivered;
}

/**
  * @brief  Usb Attach callback function
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_cdc_ncm_attach(usb_host_t *host)
{
	int status = -RTK_ERR_BADARG;
	usbh_cdc_ncm_pipe_info_t *pipe_info;
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	/* deinit_all_pipe() needs the host to close what a failed attach opened */
	cdc->host = host;

	if (usbh_cdc_ncm_parse_itf_desc(host) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Parse desc fail\n");
		goto attach_fail;
	}

	/* All three pipes are mandatory, see usbh_cdc_ncm_find_function() */
	pipe_info = &(cdc->intr_rx);
	if (usbh_pipe_open(host, &(pipe_info->pipe), &(pipe_info->ep_desc), &usbh_cdc_ncm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open intr pipe fail\n");
		goto attach_fail;
	}
	/* The controller may fill a whole packet, adjusted to the DWORD boundary */
	pipe_info->xfer.buf = (u8 *)usb_os_malloc(usb_get_dma_len(pipe_info->pipe.ep_mps, pipe_info->pipe.ep_mps));
	if (pipe_info->xfer.buf == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Malloc intr rx buf fail\n");
		status = -RTK_ERR_NOMEM;
		goto attach_fail;
	}
	pipe_info->pipe.max_timeout_tick = USBH_CDC_NCM_INTR_POLL_MAX_CNT;
	pipe_info->xfer.pipe = &(pipe_info->pipe);
	pipe_info->xfer.len = pipe_info->pipe.ep_mps;
	pipe_info->xfer.buf_len = usb_get_dma_len(pipe_info->pipe.ep_mps, pipe_info->pipe.ep_mps);
	pipe_info->xfer.complete = usbh_cdc_ncm_intr_in_done;

	pipe_info = &(cdc->bulk_tx);
	if (usbh_pipe_open(host, &(pipe_info->pipe), &(pipe_info->ep_desc), &usbh_cdc_ncm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open bulk out pipe fail\n");
		goto attach_fail;
	}
	pipe_info->pipe.max_timeout_tick = USBH_CDC_NCM_BULK_OUT_BUSY_MAX_CNT;
	pipe_info->xfer.pipe = &(pipe_info->pipe);
	pipe_info->xfer.complete = usbh_cdc_ncm_bulk_out_done;
	pipe_info->xfer.flags = USBH_XFER_ZLP;

	pipe_info = &(cdc->bulk_rx);
	if (usbh_pipe_open(host, &(pipe_info->pipe), &(pipe_info->ep_desc), &usbh_cdc_ncm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open bulk in pipe fail\n");
		goto attach_fail;
	}
	/* NCM use bulk, allocate buffer for NTB reception */
	pipe_info->xfer.buf = (u8 *)usb_os_malloc(USBH_CDC_NCM_RX_NTB_BUF_SIZE);
	if (pipe_info->xfer.buf == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Malloc bulk rx buf fail\n");
		status = -RTK_ERR_NOMEM;
		goto attach_fail;
	}
	pipe_info->pipe.max_timeout_tick = USBH_CDC_NCM_BULK_IN_IDLE_MAX_CNT;
	pipe_info->xfer.pipe = &(pipe_info->pipe);
	pipe_info->xfer.len = USBH_CDC_NCM_RX_NTB_BUF_SIZE;
	pipe_info->xfer.buf_len = USBH_CDC_NCM_RX_NTB_BUF_SIZE;
	pipe_info->xfer.complete = usbh_cdc_ncm_bulk_in_done;

	cdc->halt_retry_cnt = 0U;
	cdc->tx_err_cnt = 0U;
	cdc->rx_err_cnt = 0U;
	cdc->state = CDC_NCM_STATE_IDLE;

	if ((cdc->cb != NULL) && (cdc->cb->attached != NULL)) {
		cdc->cb->attached();
	}

	return RTK_SUCCESS;

attach_fail:
	/* The core calls no detach() for a failed attach: undo here, and withdraw the host so
	 * usbh_cdc_ncm_is_ready() never reports this class ready on another class's setup */
	usbh_cdc_ncm_deinit_all_pipe();
	cdc->host = NULL;
	return status;
}

/**
  * @brief  Usb Detach callback function.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ncm_detach(usb_host_t *host)
{
	UNUSED(host);
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	cdc->state = CDC_NCM_STATE_IDLE;

	/* These describe the device that is leaving: a later attach must not inherit them. A MAC the user set
	 * through init is kept for the next device. */
	cdc->eth_hw_connect = 0;
	cdc->mac_valid = 0;
	cdc->vid = 0U;
	cdc->pid = 0U;
	if (cdc->mac_src_type != CDC_NCM_MAC_UPPER_LAYER_SET) {
		cdc->mac_src_type = CDC_NCM_MAC_UNINIT;
	}

	usbh_cdc_ncm_deinit_all_pipe();

	/* The closed pipe withdrew its transfer, no completion clears the claim */
#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	cdc->tx_agg_xfer_busy = 0U;
#else
	cdc->tx_inflight = 0U;
#endif

	/* Fail a blocked sender: the closed pipe never completes its TX. Given unconditionally
	 * so a sender that has not published bulk_tx_block yet is covered too; it then sees the
	 * cleared state, and a give nobody consumes is dropped by the next blocking send. */
	cdc->bulk_tx_err = 1U;
	usb_os_sema_give(cdc->bulk_tx_sema);

	if ((cdc->cb != NULL) && (cdc->cb->detached != NULL)) {
		cdc->cb->detached();
	}
}

/**
  * @brief  Usb Setup callback function.
  * @param  host: Host handle
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG when a mandatory request kept failing
  */
static int usbh_cdc_ncm_setup(usb_host_t *host)
{
	int status;
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	/* The control requests are waited for in place, so setup is done in one call, before the INTR IN is
	 * started: started earlier, the one-shot link notification could be dropped. */
	status = usbh_cdc_ncm_ctrl_setting(host);
	if (status != RTK_SUCCESS) {
		return status;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "NCM alt setting finish %d\n", cdc->intr_rx.pipe.pipe_num);

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	/* NTB parameters (alignment/divisor) are now known; reset TX buffers */
	usb_os_lock(cdc->tx_agg_lock);
	cdc->tx_agg_xfer_busy = 0U;
	cdc->tx_agg_fill_idx = 0U;
	usbh_cdc_ncm_agg_reset_buf(0U);
	usbh_cdc_ncm_agg_reset_buf(1U);
	usb_os_unlock(cdc->tx_agg_lock);
#endif

	if ((cdc->cb != NULL) && (cdc->cb->setup != NULL)) {
		cdc->cb->setup();
	}

	cdc->state = CDC_NCM_STATE_XFER;

	/* Start the first INTR IN to receive the network-connection notification */
	usbh_cdc_ncm_start_rx(host);

	return RTK_SUCCESS;
}

/**
  * @brief  Clear a halted endpoint and start the pipes again, re-enumerate the device if that keeps failing
  * @note   Host task, from the completion of the halted pipe: CLEAR_FEATURE(ENDPOINT_HALT) is waited for in place,
  *         the other completions being deferred for that time. A halted endpoint answers every transaction with
  *         STALL until the host clears it (Ref USB 2.0 8.4.5 / 9.4.5), so re-submitting only repeats the STALL;
  *         CDC_NCM_STATE_ERROR keeps every completion from re-submitting and the TX path from sending meanwhile.
  *         The request also resets the device data toggle to DATA0, matching the host toggle the STALL interrupt
  *         already reset. Another pipe that halted meanwhile is started again after this clear and reports its own
  *         STALL.
  * @param  host: Host handle
  * @param  pipe: Halted pipe
  * @retval None
  */
static void usbh_cdc_ncm_halt(usb_host_t *host, const usbh_pipe_t *pipe)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	int ret = -RTK_ERR_IO;

	/* Given up already: wait for the detach the re-enumeration brings */
	if (cdc->state == CDC_NCM_STATE_ERROR) {
		return;
	}
	cdc->state = CDC_NCM_STATE_ERROR;

	while (cdc->halt_retry_cnt < USBH_CDC_NCM_HALT_RETRY_MAX_CNT) {
		ret = usbh_ctrl_clear_halt(host, pipe->ep_addr);
		if (ret == RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "EP%02x halt cleared\n", pipe->ep_addr);
			cdc->halt_retry_cnt = 0U;
			cdc->state = CDC_NCM_STATE_XFER;
			/* A receive completion seen in CDC_NCM_STATE_ERROR was not re-submitted, a TX one was
			 * reported to its sender already */
			usbh_cdc_ncm_start_rx(host);
#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
			/* Launch the NTB held back meanwhile; a failure is logged and drops it */
			usb_os_lock(cdc->tx_agg_lock);
			if (cdc->tx_agg_xfer_busy == 0U) {
				usbh_cdc_ncm_agg_launch();
			}
			usb_os_unlock(cdc->tx_agg_lock);
#endif
			return;
		}
		cdc->halt_retry_cnt++;
	}

	RTK_LOGS(TAG, RTK_LOG_ERROR, "EP%02x clear halt fail %d, re-enum\n", pipe->ep_addr, ret);
	ret = usbh_dev_reset();
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Re-enum err %d\n", ret);
	}
}

/**
  * @brief  Start the receive pipes that are allowed to run and are not running yet
  * @note   Host task. INTR IN runs once the class is set up; BULK IN only while the Ethernet link
  *         is up as well. A pipe that still carries its transfer refuses the submit, so calling it
  *         again is harmless.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ncm_start_rx(usb_host_t *host)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	if ((host == NULL) || (cdc->state != CDC_NCM_STATE_XFER)) {
		return;
	}

	/* pipe_num 0 is a pipe that is not open, see attach() */
	if (cdc->intr_rx.pipe.pipe_num != 0U) {
		usbh_xfer_submit(host, &(cdc->intr_rx.xfer));
	}

	if ((cdc->eth_hw_connect != 0U) && (cdc->bulk_rx.pipe.pipe_num != 0U)) {
		usbh_xfer_submit(host, &(cdc->bulk_rx.xfer));
	}
}

/**
  * @brief  Account one failed BULK transfer
  * @note   Host task only. A STALL has its own recovery, see usbh_cdc_ncm_halt(). Any other error is re-submitted
  *         at once by the completion, so a device that keeps failing would print one log line per transfer: the log
  *         is thinned out, and a run of errors no retry recovers from re-enumerates the device, as an endpoint halt
  *         that can not be cleared does.
  * @param  host: Host handle
  * @param  pipe: Failed pipe
  * @param  err_cnt: Consecutive error count of that pipe
  * @param  status: Transfer status of the failure
  * @retval None
  */
static void usbh_cdc_ncm_xfer_err(usb_host_t *host, const usbh_pipe_t *pipe, u16 *err_cnt, int status)
{
	if (status == -RTK_ERR_USB_STALL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "EP%02x stall\n", pipe->ep_addr);
		usbh_cdc_ncm_halt(host, pipe);
		return;
	}

	if (*err_cnt < USBH_CDC_NCM_XFER_ERR_MAX_CNT) {
		if ((*err_cnt % USBH_CDC_NCM_XFER_ERR_LOG_STEP) == 0U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "EP%02x err %d cnt %d\n", pipe->ep_addr, status, *err_cnt);
		}
		(*err_cnt)++;
		if (*err_cnt == USBH_CDC_NCM_XFER_ERR_MAX_CNT) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "EP%02x err, re-enum\n", pipe->ep_addr);
			usbh_dev_reset();
		}
	}
}

/**
  * @brief  BULK OUT completion
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_ncm_bulk_out_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	cdc->bulk_tx.trigger_cnt++;
#endif

	if (xfer->status == RTK_SUCCESS) {
		cdc->tx_err_cnt = 0U;
	} else {
		usbh_cdc_ncm_xfer_err(host, xfer->pipe, &cdc->tx_err_cnt, xfer->status);
	}

	/* A failed NTB is dropped (Ethernet is best effort), and the sender released either way */
#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	cdc->tx_inflight = 0U;
#endif
	usbh_cdc_ncm_cb_bulk_send(xfer->status);
}

static int usbh_cdc_ncm_cb_bulk_receive(u8 *buf, u32 length)
{
	int ret;

	if (buf == NULL || length == 0) {
		return -RTK_ERR_BADARG;
	}

	/* Parse NTB block and deliver every Ethernet datagram it contains */
	ret = usbh_cdc_ncm_parse_ntb16_block(buf, length);
	if (ret <= 0) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "NCM parse fail len=%d\n", length);
	}

	return RTK_SUCCESS;
}

/**
  * @brief  BULK IN completion, receives the next NTB
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_ncm_bulk_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	cdc->bulk_rx.trigger_cnt++;
#endif

	if (xfer->status == RTK_SUCCESS) {
		cdc->rx_err_cnt = 0U;
		usbh_cdc_ncm_cb_bulk_receive(xfer->buf, xfer->actual_len);
	} else {
		usbh_cdc_ncm_xfer_err(host, xfer->pipe, &cdc->rx_err_cnt, xfer->status);
		if (xfer->status == -RTK_ERR_USB_STALL) {
			/* Started again once the halt is cleared */
			return;
		}
	}

	/* Stopped while the link is down or a halt is being cleared, started again from there */
	if ((cdc->eth_hw_connect != 0U) && (cdc->state == CDC_NCM_STATE_XFER)) {
		usbh_xfer_submit(host, xfer);
	}
}

/**
  * @brief  INTR IN completion, waits for the next notification
  * @note   The core polls the NAKed endpoint again every max_timeout_tick, so one transfer stays in
  *         flight for as long as the device sends nothing.
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_ncm_intr_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	u8 link_up = cdc->eth_hw_connect;

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	cdc->intr_rx.trigger_cnt++;
#endif

	if (xfer->status == RTK_SUCCESS) {
		usbh_cdc_ncm_cb_intr_receive(xfer->buf, xfer->actual_len);
	} else if (xfer->status == -RTK_ERR_USB_STALL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "INTR RX stall\n");
		usbh_cdc_ncm_halt(host, xfer->pipe);
		return;
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "INTR RX fail %d\n", xfer->status);
	}

	if (cdc->state == CDC_NCM_STATE_XFER) {
		usbh_xfer_submit(host, xfer);
		/* The link came up: BULK IN starts now */
		if ((link_up == 0U) && (cdc->eth_hw_connect != 0U)) {
			usbh_cdc_ncm_start_rx(host);
		}
	}
}

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)

/* Datagram budget: local array size, further capped by wNtbOutMaxDatagrams (0 = no limit) */
static u16 usbh_cdc_ncm_agg_max_datagrams(void)
{
	u16 limit = usbh_cdc_ncm_host.ntb_params.wNtbOutMaxDatagrams;

	if ((limit == 0U) || (limit > USBH_CDC_NCM_TX_AGG_MAX_DATAGRAMS)) {
		limit = USBH_CDC_NCM_TX_AGG_MAX_DATAGRAMS;
	}
	return limit;
}

/* Reset a fill buffer: first datagram starts right after the NTH16, aligned */
static void usbh_cdc_ncm_agg_reset_buf(u8 b)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	cdc->tx_agg_write_off[b] = (u16)usbh_cdc_ncm_tx_align_dg(USB_CDC_NCM_NTH16_LENGTH);
	cdc->tx_agg_pkt_cnt[b] = 0U;
}

/* Whether one more datagram of eth_len bytes (plus the closing NDP) still fits */
static int usbh_cdc_ncm_agg_has_room(u8 b, u16 eth_len)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	u16 ndp_align = usbh_cdc_ncm_tx_ndp_align();
	u32 dg_index, ndp_off, ndp_len, total;

	if (cdc->tx_agg_pkt_cnt[b] >= usbh_cdc_ncm_agg_max_datagrams()) {
		return 0;
	}

	dg_index = usbh_cdc_ncm_tx_align_dg(cdc->tx_agg_write_off[b]);
	ndp_off = (dg_index + eth_len + (ndp_align - 1U)) & ~((u32)ndp_align - 1U);
	/* NDP = NDP16 header + (current + this + terminator) * 4B entries */
	ndp_len = USB_CDC_NCM_NDP16_HEADER_LENGTH + ((u32)cdc->tx_agg_pkt_cnt[b] + 2U) * USB_CDC_NCM_NDP16_ENTRY_LENGTH;
	total = ndp_off + ndp_len;

	return (total <= usbh_cdc_ncm_tx_max_ntb(USBH_CDC_NCM_TX_AGG_BUF_SIZE)) ? 1 : 0;
}

/* Append one Ethernet frame to the fill buffer (room already verified) */
static void usbh_cdc_ncm_agg_append(const u8 *eth_buf, u16 eth_len)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	u8 b = cdc->tx_agg_fill_idx;
	u16 dg_index = (u16)usbh_cdc_ncm_tx_align_dg(cdc->tx_agg_write_off[b]);

	usb_os_memcpy((void *)(cdc->tx_agg_buf[b] + dg_index), (const void *)eth_buf, eth_len);
	cdc->tx_agg_data_pos_idx[b][cdc->tx_agg_pkt_cnt[b]] = dg_index;
	cdc->tx_agg_pkt_len[b][cdc->tx_agg_pkt_cnt[b]] = eth_len;
	cdc->tx_agg_pkt_cnt[b]++;
	cdc->tx_agg_write_off[b] = dg_index + eth_len;
}

/* Build the NTH16 + NDP16 for buffer b, return the total NTB length (0 if empty) */
static u16 usbh_cdc_ncm_agg_finalize(u8 b)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usb_cdc_ncm_nth16_t *nth;
	usb_cdc_ncm_ndp16_t *ndp;
	usb_cdc_ncm_ndp16_entry_t *entries;
	u16 ndp_align = usbh_cdc_ncm_tx_ndp_align();
	u16 ndp_off;
	u16 i;
	u16 cnt = cdc->tx_agg_pkt_cnt[b];

	if (cnt == 0U) {
		return 0U;
	}

	ndp_off = (u16)((cdc->tx_agg_write_off[b] + (ndp_align - 1U)) & ~(ndp_align - 1U));

	ndp = (usb_cdc_ncm_ndp16_t *)(cdc->tx_agg_buf[b] + ndp_off);
	ndp->dwSignature = USB_CDC_NCM_NDP16_NOCRC_SIGNATURE;
	/* NDP16 header + (cnt datagram entries + 1 terminator) * 4B */
	ndp->wLength = USB_CDC_NCM_NDP16_HEADER_LENGTH + (u16)((cnt + 1U) * USB_CDC_NCM_NDP16_ENTRY_LENGTH);
	ndp->wNextFpIndex = 0U;

	/* Address the entry array through a pointer rather than ndp->aEntry[i]:
	 * aEntry is declared with 2 elements as a place-holder, while cnt may reach
	 * USBH_CDC_NCM_TX_AGG_MAX_DATAGRAMS, so indexing the declared array would be
	 * out of bounds. agg_has_room() already reserved cnt + 1 entries. */
	entries = (usb_cdc_ncm_ndp16_entry_t *)((u8 *)ndp + USB_CDC_NCM_NDP16_HEADER_LENGTH);
	for (i = 0; i < cnt; i++) {
		entries[i].wDatagramIndex = cdc->tx_agg_data_pos_idx[b][i];
		entries[i].wDatagramLength = cdc->tx_agg_pkt_len[b][i];
	}
	entries[cnt].wDatagramIndex = 0U;   /* terminator */
	entries[cnt].wDatagramLength = 0U;

	nth = (usb_cdc_ncm_nth16_t *)cdc->tx_agg_buf[b];
	nth->dwSignature = USB_CDC_NCM_NTH16_SIGNATURE;
	nth->wHeaderLength = USB_CDC_NCM_NTH16_LENGTH;
	nth->wSequence = cdc->ntb_sequence++;
	nth->wBlockLength = (u16)(ndp_off + ndp->wLength);
	nth->wFpIndex = ndp_off;

	return nth->wBlockLength;
}

/* Finalize the current fill buffer and submit its bulk OUT transfer.
 * Caller must hold cdc->tx_agg_lock and have verified inflight == 0.
 * Returns -RTK_ERR_BUSY while the NTB is held back, RTK_SUCCESS once submitted or with nothing to
 * send, another error once the NTB is dropped: the fill buffer is empty then. */
static int usbh_cdc_ncm_agg_launch(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usbh_cdc_ncm_pipe_info_t *pipe_info = &(cdc->bulk_tx);
	u8 b = cdc->tx_agg_fill_idx;
	u16 ntb_len;
	int ret;

	if (cdc->tx_agg_pkt_cnt[b] == 0U) {
		return RTK_SUCCESS;
	}

	/* Only in TRANSFER, the host task may have just entered ERROR to clear a halt: the NTB is held
	 * back and launched once the halt is cleared, see usbh_cdc_ncm_halt() */
	if (cdc->state != CDC_NCM_STATE_XFER) {
		return -RTK_ERR_BUSY;
	}

	ntb_len = usbh_cdc_ncm_agg_finalize(b);
	if (ntb_len == 0U) {
		usbh_cdc_ncm_agg_reset_buf(b);
		return RTK_SUCCESS;
	}

	cdc->tx_agg_xfer_busy = 1U;
	/* Switch to the other buffer for subsequent fills */
	cdc->tx_agg_fill_idx = (b + 1U) % USBH_CDC_NCM_TX_AGG_NUM_BUF;
	usbh_cdc_ncm_agg_reset_buf(cdc->tx_agg_fill_idx);

	/* The core ends an N*MPS NTB with a ZLP */
	pipe_info->xfer.buf = cdc->tx_agg_buf[b];
	pipe_info->xfer.len = ntb_len;
	ret = usbh_xfer_submit(cdc->host, &(pipe_info->xfer));
	if (ret != RTK_SUCCESS) {
		/* Not open (detached): no completion follows, drop the NTB */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "TX agg submit fail %d\n", ret);
		cdc->tx_agg_xfer_busy = 0U;
		if (ret == -RTK_ERR_BUSY) {
			ret = -RTK_ERR_IO;
		}
	}

	return ret;
}

/* Queue one Ethernet frame; coalesce while a transfer is in flight */
static int usbh_cdc_ncm_agg_send(const u8 *buf, u32 len)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	int ret = RTK_SUCCESS;
	u16 eth_len;
	u8 retry = 0;

	if (usbh_cdc_ncm_check_enum_status() != RTK_SUCCESS) {
		return -RTK_ERR_BUSY;
	}
	/* Checked at full width: narrowing first would turn an oversized frame into a short valid one */
	if ((len == 0U) || (len > USB_CDC_NCM_MAX_ETHERNET_FRAME_SIZE)) {
		return -RTK_ERR_BADARG;
	}
	eth_len = (u16)len;

	usb_os_lock(cdc->tx_agg_lock);

	while (!usbh_cdc_ncm_agg_has_room(cdc->tx_agg_fill_idx, eth_len)) {
		/* Fill buffer full: launch it if the wire is free, otherwise wait for
		   the in-flight transfer to complete so a buffer is freed. */
		if (cdc->tx_agg_pkt_cnt[cdc->tx_agg_fill_idx] == 0U) {
			/* Empty buffer with no room: the frame exceeds what the device accepts
			 * in one NTB (dwNtbOutMaxSize), so waiting or flushing cannot help. */
			usb_os_unlock(cdc->tx_agg_lock);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "TX agg too big(%d)\n", eth_len);
			return -RTK_ERR_BADARG;
		}
		/* A launched or dropped NTB frees the fill buffer; one held back for a halt does not */
		if ((!cdc->tx_agg_xfer_busy) && (usbh_cdc_ncm_agg_launch() != -RTK_ERR_BUSY)) {
			continue;
		}
		usb_os_unlock(cdc->tx_agg_lock);
		if (++retry > 200U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "TX agg drop(%d)\n", eth_len);
			return RTK_FAIL;
		}
		usb_os_delay_us(50);
		usb_os_lock(cdc->tx_agg_lock);
	}

	usbh_cdc_ncm_agg_append(buf, eth_len);

	/* Opportunistic: when the wire is idle send immediately for low latency;
	   while a transfer is in flight keep coalescing into the fill buffer. */
	if (!cdc->tx_agg_xfer_busy) {
		ret = usbh_cdc_ncm_agg_launch();
		/* Held back for a halt: sent once it is cleared, the frame is queued */
		if (ret == -RTK_ERR_BUSY) {
			ret = RTK_SUCCESS;
		}
	}

	usb_os_unlock(cdc->tx_agg_lock);

	return ret;
}

#else  /* !CONFIG_USBH_CDC_NCM_TX_AGGREGATION */

/**
  * @brief  Start to send BULK data
  *         Builds an NTB frame and sends it
  * @param  buf: Data buffer (Ethernet frame)
  * @param  len: Data length
  * @retval Status
  */
static int usbh_cdc_ncm_bulk_send(const u8 *buf, u32 len)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usbh_cdc_ncm_pipe_info_t *pipe_info = &(cdc->bulk_tx);
	usb_host_t *host = cdc->host;
	u16 ntb_len = 0;
	int ret;

	if (usbh_cdc_ncm_check_enum_status() != RTK_SUCCESS) {
		return -RTK_ERR_BUSY;
	}

	/* Checked at full width: narrowing first would turn an oversized frame into a short valid one. An
	 * unopened pipe has pipe_num 0, which is EP0, and ep_mps 0. */
	if ((len == 0U) || (len > USB_CDC_NCM_MAX_ETHERNET_FRAME_SIZE) || (pipe_info->pipe.pipe_num == 0U) || (pipe_info->pipe.ep_mps == 0U)) {
		return -RTK_ERR_BADARG;
	}

	/* Only in TRANSFER, the host task may have just entered ERROR to clear a halt. Checked and
	 * claimed in one step: tx_ntb_buf of an NTB in flight is not touched. */
	usb_os_enter_critical();
	if ((cdc->state != CDC_NCM_STATE_XFER) || (cdc->tx_inflight != 0U)) {
		usb_os_exit_critical();
		return -RTK_ERR_BUSY;
	}
	cdc->tx_inflight = 1U;
	usb_os_exit_critical();

	/* Build NTB16 frame from Ethernet frame */
	if (usbh_cdc_ncm_build_ntb16_frame(buf, (u16)len, cdc->tx_ntb_buf, &ntb_len) != RTK_SUCCESS) {
		cdc->tx_inflight = 0U;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "NTB build fail\n");
		return RTK_FAIL;
	}

	/* The core ends an N*MPS NTB with a ZLP */
	pipe_info->xfer.buf = cdc->tx_ntb_buf;
	pipe_info->xfer.len = ntb_len;
	ret = usbh_xfer_submit(host, &(pipe_info->xfer));
	if (ret != RTK_SUCCESS) {
		cdc->tx_inflight = 0U;
	}

	return ret;
}
#endif /* CONFIG_USBH_CDC_NCM_TX_AGGREGATION */

static int usbh_cdc_ncm_cb_bulk_send(int state)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	/* TX done or dropped: free the in-flight buffer and drain whatever was coalesced
	   while it was on the wire (handles the idle/tail case, no timer). */
	usb_os_lock(cdc->tx_agg_lock);
	cdc->tx_agg_xfer_busy = 0U;
	/* A failure is logged and drops the NTB, one held back for a halt is launched once it is cleared */
	usbh_cdc_ncm_agg_launch();
	usb_os_unlock(cdc->tx_agg_lock);
#endif
	/* Only signal a blocked sender, on success and on failure alike (reported through
	 * bulk_tx_err); an unconditional give would leave a stale signal that a later blocking
	 * take consumes without waiting for the actual transfer to complete. */
	if (cdc->bulk_tx_block) {
		cdc->bulk_tx_err = (state == RTK_SUCCESS) ? 0U : 1U;
		usb_os_sema_give(cdc->bulk_tx_sema);
	}

	return RTK_SUCCESS;
}

static void usbh_cdc_ncm_tx_status_check(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	u32 wait_ms = 0U;

	/* Wake a sender blocked on the sema and wait for every task inside the TX API to leave
	 * before the sema and buffers go away. No upper bound: the gate is closed, so a woken
	 * caller leaves within microseconds, and freeing under a starved one would be the use
	 * after free this wait exists for. A wait that long is reported after
	 * USBH_TEARDOWN_WAIT_FIRST_LOG_MS, then every USBH_TEARDOWN_WAIT_LOG_MS. */
	while ((cdc->bulk_tx_block != 0U) || (cdc->tx_users != 0U)) {
		usb_os_sema_give(cdc->bulk_tx_sema);
		usb_os_sleep_ms(1U);
		wait_ms++;
		if ((wait_ms >= USBH_TEARDOWN_WAIT_FIRST_LOG_MS) &&
			(((wait_ms - USBH_TEARDOWN_WAIT_FIRST_LOG_MS) % USBH_TEARDOWN_WAIT_LOG_MS) == 0U)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Wait TX exit %dms\n", wait_ms);
		}
	}
}

static void usbh_cdc_ncm_deinit_all_pipe(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	usb_host_t *host = cdc->host;

	if (host == NULL) {
		return;
	}

	/* Close before freeing: until the channel is halted the controller may still DMA into the buffer */
	if (cdc->intr_rx.pipe.pipe_num != 0U) {
		usbh_pipe_close(host, &(cdc->intr_rx.pipe));
		usb_os_mfree((void *)cdc->intr_rx.xfer.buf);
		cdc->intr_rx.xfer.buf = NULL;
	}

	if (cdc->bulk_rx.pipe.pipe_num != 0U) {
		usbh_pipe_close(host, &(cdc->bulk_rx.pipe));
		usb_os_mfree((void *)cdc->bulk_rx.xfer.buf);
		cdc->bulk_rx.xfer.buf = NULL;
	}

	if (cdc->bulk_tx.pipe.pipe_num != 0U) {
		usbh_pipe_close(host, &(cdc->bulk_tx.pipe));
	}
}

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
static void usbh_cdc_ncm_trace_thread(void *param)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	UNUSED(param);
	cdc->trace_task_init_flag = 1;
	while (1) {
		if (cdc->host) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Status %d-%d-%d/out %d/in %d/intr %d/%d-%d-%d\n",
					 cdc->state, cdc->eth_hw_connect, usbh_dev_get_state(cdc->host),
					 usbh_pipe_is_idle(&cdc->bulk_tx.pipe) ? 0 : 1,
					 usbh_pipe_is_idle(&cdc->bulk_rx.pipe) ? 0 : 1,
					 usbh_pipe_is_idle(&cdc->intr_rx.pipe) ? 0 : 1,
					 cdc->bulk_tx.trigger_cnt, cdc->bulk_rx.trigger_cnt, cdc->intr_rx.trigger_cnt);

#if USBH_TP_TRACE_DEBUG
			/* ISR timing metrics only exist on usb_host_t when TP trace is built. */
			RTK_LOGS(TAG, RTK_LOG_INFO, "IsrT %u-%u/period %u-%u\n",
					 (u32)cdc->host->isr_process_time_max, (u32)cdc->host->isr_process_time,
					 (u32)cdc->host->isr_enter_period_max, (u32)cdc->host->isr_enter_period);
#endif
		}
		usb_os_sleep_ms(1000);
	}
}

static void usbh_cdc_ncm_trace_task_init(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	int status;
	if (cdc->trace_task_init_flag) {
		return;
	}

	status = rtos_task_create(&cdc->trace_task, "usbh_cdc_ncm_trace_thread", usbh_cdc_ncm_trace_thread, NULL, 1024U * 2, 1U);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ncm dump task fail\n");
	}
}

static void usbh_cdc_ncm_trace_task_deinit(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	if (cdc->trace_task != NULL) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Del trace task\n");
		rtos_task_delete(cdc->trace_task);
		cdc->trace_task = NULL;
	}

	cdc->trace_task_init_flag = 0;
}
#endif

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Init CDC NCM class
  * @param  cb: User callback
  * @retval Status
  */
int usbh_cdc_ncm_init(const usbh_cdc_ncm_cb_t *cb, const usbh_cdc_ncm_config_t *cfg)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	int ret = RTK_SUCCESS;
#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	u8 bi;
#endif

	if (cb == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	/* dongle_ctrl_buf is only allocated by a successful init and freed by deinit: a second init
	   would leak it and the sema, and register the driver twice */
	if (cdc->dongle_ctrl_buf != NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Already init\n");
		return -RTK_ERR_BADARG;
	}

	if (usb_os_sema_create(&(cdc->bulk_tx_sema)) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create bulk_tx_sema fail\n");
		return -RTK_ERR_NOMEM;
	}

#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	cdc->tx_ntb_buf = (u8 *)usb_os_malloc(USBH_CDC_NCM_TX_BUF_SIZE);
	if (cdc->tx_ntb_buf == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Alloc tx_ntb_buf fail\n");
		ret = -RTK_ERR_NOMEM;
		goto tx_ntb_buf_fail;
	}
#else
	for (bi = 0U; bi < USBH_CDC_NCM_TX_AGG_NUM_BUF; bi++) {
		cdc->tx_agg_buf[bi] = (u8 *)usb_os_malloc(USBH_CDC_NCM_TX_AGG_BUF_SIZE);
		if (cdc->tx_agg_buf[bi] == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Alloc tx_agg_buf[%d] fail\n", bi);
			/* free any already-allocated buffers */
			while (bi > 0U) {
				bi--;
				usb_os_mfree((void *)cdc->tx_agg_buf[bi]);
				cdc->tx_agg_buf[bi] = NULL;
			}
			ret = -RTK_ERR_NOMEM;
			goto tx_agg_buf_fail;
		}
	}

	ret = usb_os_lock_create(&cdc->tx_agg_lock);
	if (ret != RTK_SUCCESS) {
		/* Without the lock the two TX buffers would be filled and launched unserialized */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create tx_agg_lock fail\n");
		for (bi = 0U; bi < USBH_CDC_NCM_TX_AGG_NUM_BUF; bi++) {
			usb_os_mfree((void *)cdc->tx_agg_buf[bi]);
			cdc->tx_agg_buf[bi] = NULL;
		}
		goto tx_agg_buf_fail;
	}
	cdc->tx_agg_xfer_busy = 0U;
	cdc->tx_agg_fill_idx = 0U;
	usbh_cdc_ncm_agg_reset_buf(0U);
	usbh_cdc_ncm_agg_reset_buf(1U);
#endif

	/* Every D2H request on it reserves whole EP0 packets, refer to usbh_ctrl_xfer_t::buf */
	cdc->dongle_ctrl_buf = (u8 *)usb_os_malloc(usb_get_dma_len(USBH_CDC_NCM_MAC_STR_BUF_LEN + sizeof(usb_cdc_ncm_ntb_parameters_t), USB_MAX_EP0_SIZE));
	if (NULL == cdc->dongle_ctrl_buf) {
		ret = -RTK_ERR_NOMEM;
		goto ctrl_buf_fail;
	}

	cdc->mac_valid = 0;

	/* Reset NCM specific fields */
	usb_os_memset((void *)&cdc->ntb_params, 0, sizeof(usb_cdc_ncm_ntb_parameters_t));
	cdc->ntb_in_max_size = USB_CDC_NCM_DEFAULT_NTB_INPUT_SIZE;
	cdc->ntb_out_max_size = USB_CDC_NCM_DEFAULT_NTB_INPUT_SIZE;
	cdc->ntb_sequence = 0;

	/* cfg == NULL is valid: the MAC is then taken from the dongle during enumeration. */
	if ((cfg != NULL) && (cfg->mac_value != NULL)) {
		usb_os_memcpy((void *) & (cdc->mac[0]), (const void *)cfg->mac_value, USB_CDC_MAC_LEN);
		cdc->mac_src_type = CDC_NCM_MAC_UPPER_LAYER_SET;
	}

	/* Publish cb before cb->init() so the user hook doesn't see NULL. */
	cdc->cb = cb;

	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "User init err %d", ret);
			goto user_init_fail;
		}
	}

	ret = usbh_class_register(&usbh_cdc_ncm_driver);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Register class fail %d\n", ret);
		goto user_deinit;
	}

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	usbh_cdc_ncm_trace_task_init();
#endif

	/* Every TX resource exists from here on: let the TX API in. The critical section orders
	   the resource stores before the gate for the other core. */
	usb_os_enter_critical();
	cdc->tx_open = 1U;
	usb_os_exit_critical();

	return ret;

user_deinit:
	if (cb->deinit != NULL) {
		cb->deinit();
	}
user_init_fail:
	cdc->cb = NULL;
	usb_os_mfree((void *)cdc->dongle_ctrl_buf);
	cdc->dongle_ctrl_buf = NULL;

ctrl_buf_fail:
#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	usb_os_mfree((void *)cdc->tx_ntb_buf);
	cdc->tx_ntb_buf = NULL;
tx_ntb_buf_fail:
#else
	usb_os_lock_delete(cdc->tx_agg_lock);
	for (bi = 0U; bi < USBH_CDC_NCM_TX_AGG_NUM_BUF; bi++) {
		usb_os_mfree((void *)cdc->tx_agg_buf[bi]);
		cdc->tx_agg_buf[bi] = NULL;
	}
tx_agg_buf_fail:
#endif
	usb_os_sema_delete(cdc->bulk_tx_sema);

	return ret;
}

/**
  * @brief  Deinitialize the USB NCM Class
  */
void usbh_cdc_ncm_deinit(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	u8 bi;
#endif

	/* Close the TX gate first: the TX API rejects new callers from here on, and the ones
	 * already inside are waited for in tx_status_check() before their resources go away */
	usb_os_enter_critical();
	cdc->tx_open = 0U;
	usb_os_exit_critical();

	cdc->eth_hw_connect = 0;

	/* Before anything is freed: on RTK_SUCCESS no attach/setup/detach or transfer
	 * completion of this class runs any more and an EP0 request it left in flight is halted.
	 * Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_cdc_ncm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	usbh_cdc_ncm_trace_task_deinit();
#endif

	usbh_cdc_ncm_tx_status_check();

	/* The gate is closed and no TX caller is left, so nothing submits any more: halt the pipes
	 * before the TX buffers go, a transfer submitted earlier (aggregation, a non-blocking send)
	 * may still be read by the DMA */
	usbh_cdc_ncm_deinit_all_pipe();

	usb_os_sema_delete(cdc->bulk_tx_sema);

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	cdc->tx_agg_xfer_busy = 0U;
	usb_os_lock_delete(cdc->tx_agg_lock);
	for (bi = 0U; bi < USBH_CDC_NCM_TX_AGG_NUM_BUF; bi++) {
		usb_os_mfree((void *)cdc->tx_agg_buf[bi]);
		cdc->tx_agg_buf[bi] = NULL;
	}
#else
	usb_os_mfree((void *)cdc->tx_ntb_buf);
	cdc->tx_ntb_buf = NULL;
#endif

	usb_os_mfree((void *)cdc->dongle_ctrl_buf);
	cdc->dongle_ctrl_buf = NULL;

	if ((cdc->cb != NULL) && (cdc->cb->deinit != NULL)) {
		cdc->cb->deinit();
	}
}

/**
  * @brief  choose the right config descriptor while there has more then one config descriptor
  * @param  host: Host handle
  * @retval Status
  */
int usbh_cdc_ncm_choose_config(usb_host_t *host)
{
	usbh_dev_id_t dev_id = {0U};
	dev_id.bInterfaceClass = USB_CDC_COMM_INTERFACE_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_NCM_SUBCLASS_CODE;
	dev_id.bInterfaceProtocol = 0x00;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	u8 cfg_idx = usbh_config_find(host, &dev_id);
	return usbh_config_select(host, cfg_idx);
}

/**
  * @brief  Validates the device configuration descriptor for CDC NCM support.
  * @note   Applies the rules of attach(), see usbh_cdc_ncm_find_function(): the NCM Communication Interface with
  *         its INTR IN endpoint and the NCM Data Interface (protocol 0x01) with its BULK pair must be present.
  * @param[in] host: USB host handle.
  * @return RTK_SUCCESS if both NCM interfaces are found, -RTK_ERR_BADARG otherwise.
  */
int usbh_cdc_ncm_check_config(usb_host_t *host)
{
	usbh_itf_t *ctrl_itf;
	usbh_itf_desc_t *data_itf_desc;

	/* The same rules as attach(), so a configuration accepted here is one attach() takes */
	if (usbh_cdc_ncm_find_function(host, &ctrl_itf, &data_itf_desc) == RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Check success idx\n");
		return RTK_SUCCESS;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Check fail idx\n");
	return -RTK_ERR_BADARG;
}

/**
  * @brief  Checks if the CDC NCM device is enumerated and configured on the USB bus.
  * @return true if configured (ready for control/bulk transfer), false if not enumerated or not yet configured.
  */
bool usbh_cdc_ncm_is_ready(void)
{
	return (usbh_cdc_ncm_check_enum_status() == RTK_SUCCESS);
}

/**
  * @brief  Send one Ethernet frame, called by usbh_cdc_ncm_transmit() inside the TX gate
  * @param  buf: Ethernet frame
  * @param  len: Frame length
  * @param  block: Non-zero to wait until the transfer completes
  * @retval Status
  */
static int usbh_cdc_ncm_tx_frame(const u8 *buf, u32 len, u8 block)
{
#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	u8 retry_cnt = 0;
#endif
	int ret;

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	/* Aggregation copies the frame into an internal NTB buffer and returns
	   immediately, so the caller never needs to block (data is safe). */
	UNUSED(block);
	ret = usbh_cdc_ncm_agg_send(buf, len);
	return ret;
#else

	if (block) {
		cdc->bulk_tx_err = 0U;
		/* Drop a give left over from a TX nobody waited for (e.g. by detach), else the take
		 * below would return before this TX completes */
		usb_os_sema_take(cdc->bulk_tx_sema, 0U);
		cdc->bulk_tx_block = 1;
	}

	while (1) {
		ret = usbh_cdc_ncm_bulk_send(buf, len);
		if (ret == RTK_SUCCESS) {
			break;
		}
		if (++retry_cnt > 100) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "TX drop(%d)\n", len);
			ret = RTK_FAIL;
			break;
		} else {
			usb_os_delay_us(1);
		}
	}

	if ((ret == RTK_SUCCESS) && block) {
		/* No timeout on purpose: every submitted TX ends in cb_bulk_send() or detach, and returning
		 * earlier would hand the buffer back to the caller while the controller still reads it.
		 * The caller shall be a task that can block, see usbh_cdc_ncm_transmit(): inside a critical section
		 * or the PMU suspend flow the take fails at once. */
		usb_os_sema_take(cdc->bulk_tx_sema, USB_OS_WAIT_FOREVER);
		if (cdc->bulk_tx_err != 0U) {
			ret = -RTK_ERR_IO;
		}
	}

	cdc->bulk_tx_block = 0;
	return ret;
#endif /* CONFIG_USBH_CDC_NCM_TX_AGGREGATION */
}

/**
  * @brief  Transmits an Ethernet packet to the device via the Bulk OUT endpoint.
  * @note   Task context only, one sender at a time. Gated against deinit: a caller is either
  *         counted in tx_users before deinit closes the gate, or rejected after it.
  * @param  buf: Ethernet frame
  * @param  len: Frame length
  * @param  block: Non-zero to wait until the transfer completes
  * @retval RTK_SUCCESS on success, -RTK_ERR_IO while the class is not initialized or being
  *         de-initialized, -RTK_ERR_BADARG in interrupt context, others on transfer failure.
  */
int usbh_cdc_ncm_transmit(const u8 *buf, u32 len, u8 block)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;
	int ret;

	/* A blocking send waits on a semaphore */
	if (usb_os_is_in_interrupt()) {
		return -RTK_ERR_BADARG;
	}

	/* Counted under the same lock deinit closes the gate with, so deinit either sees this
	 * caller or this caller sees the gate closed: never both missed */
	usb_os_enter_critical();
	if (cdc->tx_open == 0U) {
		usb_os_exit_critical();
		return -RTK_ERR_IO;
	}
	cdc->tx_users++;
	usb_os_exit_critical();

	ret = usbh_cdc_ncm_tx_frame(buf, len, block);

	usb_os_enter_critical();
	cdc->tx_users--;
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Checks if the Ethernet link is up (USB enumerated + link active).
  * @return true: Device enumerated and Ethernet link is up.
  *         false: Device not enumerated or Ethernet link is down.
  */
bool usbh_cdc_ncm_get_link_status(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	if (usbh_cdc_ncm_check_enum_status() != RTK_SUCCESS) {
		return false;
	}

	return (cdc->eth_hw_connect != 0U);
}

/**
  * @brief  Gets the MAC address of the connected device.
  * @return Pointer to the 6-byte MAC address array on success, NULL on failure.
  */
const u8 *usbh_cdc_ncm_get_mac(void)
{
	usbh_cdc_ncm_host_t *cdc = &usbh_cdc_ncm_host;

	/* No wait: the MAC is settled in attach()/setup(), before the device reports ready, so
	 * waiting here only stalled the caller's link poll while no device was attached.
	 * The host task writes mac before mac_valid and both before connect_state reaches SETUP, so a caller that
	 * first waits for usbh_cdc_ncm_is_ready(), as every in-tree one does, reads a complete MAC. */
	if (cdc->mac_valid == 0) {
		return NULL;
	}

	return cdc->mac;
}

/* Weak default for the lwIP USB Ethernet TX hook. The host CDC ECM class defines the same weak symbol, and the
 * linker keeps one of the two without a warning, so CONFIG_USBH_CDC_ECM_MENU and CONFIG_USBH_CDC_NCM_MENU shall not
 * be enabled together, or the application shall provide its own strong usb_ethernet_transmit(). */
__attribute__((weak))
int usb_ethernet_transmit(u8 *buf, u32 len, u8 block)
{
	return usbh_cdc_ncm_transmit(buf, len, block);
}
