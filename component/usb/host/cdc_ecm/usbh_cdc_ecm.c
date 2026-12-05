/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usb_os.h"
#include "usbh_cdc_ecm.h"
#include "usbh_rtl815x.h"
#if USBH_CDC_ECM_STATE_TRACE_ENABLE
#include <stdint.h>
#include <inttypes.h>
#include "atcmd_service.h"
#endif

/* Private defines -----------------------------------------------------------*/

#define USBH_CDC_ECM_BULK_BUF_MAX_SIZE               (512*3)


/* BUSY budget of a BULK transfer in host ticks (125 us at HS), after which the core retries a NAKed
 * one, see usbh_pipe_t::max_timeout_tick */
#define USBH_CDC_ECM_BULK_OUT_BUSY_MAX_CNT           (8U * 10U)
#define USBH_CDC_ECM_BULK_IN_IDLE_MAX_CNT            (8U * 10U)

/* INTR IN poll period in host ticks while the link is down: fixed, independent of a tiny
 * bInterval, see usbh_pipe_t::max_timeout_tick */
#define USBH_CDC_ECM_INTR_POLL_MAX_CNT               (8U * 5U)

/* INTR IN poll period in ms once the link is up, to check the link status less often */
#define USBH_CDC_ECM_ETH_STATUS_CHECK_TIME           300U

#define USBH_CDC_ECM_MAC_STR_BUF_LEN                  (32)

/* CLEAR_FEATURE(ENDPOINT_HALT) attempts before the device is re-enumerated */
#define USBH_CDC_ECM_HALT_RETRY_MAX_CNT              3U

/* Private types -------------------------------------------------------------*/

typedef enum {
	CDC_ECM_MAC_UNINIT = 0U,
	CDC_ECM_MAC_DONGLE_SUPPLY,
	CDC_ECM_MAC_UPPER_LAYER_SET,
	CDC_ECM_MAC_RANDOM_SET,
} usbh_cdc_ecm_dongle_mac_type_t;

/* CDC ECM state */
typedef enum {
	CDC_ECM_STATE_IDLE = 0U,
	CDC_ECM_STATE_XFER,
	CDC_ECM_STATE_ERROR,      /* Clearing a halted endpoint, or given up and waiting for the re-enumeration */
} usbh_cdc_ecm_state_t;

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
static void usbh_cdc_ecm_cmd_entry(u16 argc, char **argv);
#endif

static int usbh_cdc_ecm_attach(usb_host_t *host);
static void usbh_cdc_ecm_detach(usb_host_t *host);
static int usbh_cdc_ecm_setup(usb_host_t *host);
static void usbh_cdc_ecm_bulk_out_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_ecm_bulk_in_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_ecm_intr_in_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_cdc_ecm_start_rx(usb_host_t *host);
static int usbh_cdc_ecm_cb_intr_receive(u8 *buf, u32 length);
static int usbh_cdc_ecm_cb_bulk_send(int state);
static void usbh_cdc_ecm_tx_status_check(void);
static int usbh_cdc_ecm_bulk_send(const u8 *buf, u32 len);
static void usbh_cdc_ecm_deinit_all_pipe(void);
static void usbh_cdc_ecm_halt(usb_host_t *host, const usbh_pipe_t *pipe);
#if USBH_CDC_ECM_STATE_TRACE_ENABLE
static void usbh_cdc_ecm_trace_task_init(void);
static void usbh_cdc_ecm_trace_task_deinit(void);
#endif

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "ECMH";

/* USB CDC ECM device identification */
static const usbh_dev_id_t usbh_cdc_ecm_devs[] = {
	{
		/* Protocol 0x00 is the only one ECM defines (Ref ECM 1.2 4.4), and the one attach() looks
		 * the interface up with: claiming any other would keep it from its own driver for nothing. */
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO,
		.bInterfaceClass = USB_CDC_CLASS_CODE,
		.bInterfaceSubClass = USB_CDC_ECM_SUBCLASS_ECM,
		.bInterfaceProtocol = 0x00U,
	},
	{
	},
};

/* USB Host CDC ECM class driver */
static const usbh_class_driver_t usbh_cdc_ecm_driver = {
	.id_table = usbh_cdc_ecm_devs,
	.attach  = usbh_cdc_ecm_attach,
	.detach  = usbh_cdc_ecm_detach,
	.setup   = usbh_cdc_ecm_setup,
};

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
static rtos_task_t 	            usbh_cdc_ecm_trace_task;
static u8                       usbh_cdc_ecm_trace_task_init_flag = 0;
#endif

static usbh_cdc_ecm_host_t usbh_cdc_ecm_host;

/* Exported variables --------------------------------------------------------*/

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
/* AT command "AT+USBHECMT=<cmd>": the command name is case-sensitive, the parameter is not.
   The T keeps it apart from the AT+USBH<APP> names of the examples. */
ATCMD_TABLE_DATA_SECTION
const log_item_t usbh_cdc_ecm_cmd_table[] = {
	{"+USBHECMT", usbh_cdc_ecm_cmd_entry},
};
#endif /* USBH_CDC_ECM_STATE_TRACE_ENABLE */

/* Private functions ---------------------------------------------------------*/

/* USB basic functions */

/**
  * @brief  Whether the attached device is a Realtek dongle with a vendor feature
  * @param  cap: USBH_RTL815X_CAP_xxx
  * @retval true if it is
  */
static bool usbh_cdc_ecm_rtl_has(u16 cap)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	return (usbh_rtl815x_get_cap(cdc->vid, cdc->pid) & cap) != 0U;
}

static u16 usbh_cdc_ecm_get_eth_status_check_time(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	if ((cdc->host != NULL) && (usbh_dev_get_speed(cdc->host) == USB_SPEED_HIGH)) {
		return (u16)(8U * USBH_CDC_ECM_ETH_STATUS_CHECK_TIME);
	}

	return (u16)USBH_CDC_ECM_ETH_STATUS_CHECK_TIME;
}

/**
  * @brief  Check whether the device has completed enumeration.
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @return RTK_SUCCESS if enumeration is complete, -RTK_ERR_BUSY otherwise.
  */
static int usbh_cdc_ecm_check_enum_status(void)
{
	/* Read once: a deinit or detach on another core may clear it between two reads */
	usb_host_t *host = usbh_cdc_ecm_host.host;

	if ((host != NULL) && (usbh_dev_is_ready(host))) {
		return RTK_SUCCESS;
	}

	return -RTK_ERR_BUSY;
}

//add parse to get the ethernet status
static int usbh_cdc_ecm_cb_intr_receive(u8 *buf, u32 length)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	if (buf && length >= 8) {
		/*A1 00 00 00 01 00 00 00 */
		/* wValue is 0 (disconnect) or 1 (connect), Ref CDC 1.2 6.3.1. wIndex is not checked: the notification
		 * arrives on this function's own interrupt endpoint, and a RTL8152 names its data interface in it
		 * rather than the Communications interface, so the check only drops a working device's link state. */
		if ((length == 8U) && (buf[0] == 0xA1U) && (buf[1] == USB_CDC_NOTIFY_NETWORK_CONNECTION) &&
			(buf[2] <= 1U) && (buf[3] == 0U)) {
			cdc->eth_hw_connect = buf[2];
			/* Polled less often while the link is up */
			cdc->intr_rx.pipe.max_timeout_tick = (cdc->eth_hw_connect != 0U) ? usbh_cdc_ecm_get_eth_status_check_time() :
												 USBH_CDC_ECM_INTR_POLL_MAX_CNT;
		}
		/* A1 2A 00 00 01 00 00 08  00 00 00 00 00 00 00 00 - Connection Speed Change: not used */
	}

	return RTK_SUCCESS;
}

/* USB CDC ECM control functions */

/**
  * @brief  Use a random MAC for a device that supplies no usable one
  * @note   Locally administered unicast (Ref IEEE 802 9.2): I/G bit 0 so it is never a group address, U/L bit 1 so
  *         it can not clash with a vendor assigned one.
  * @retval None
  */
static void usbh_cdc_ecm_set_random_mac(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	/* The device must get a MAC either way: mac_valid stays 1 so the upper layer is never left without one */
	if (usbh_cdc_mac_random(cdc->mac) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "TRNG fail, MAC from time\n");
	}
	cdc->mac_src_type = CDC_ECM_MAC_RANDOM_SET;
	cdc->mac_valid = 1U;
	RTK_LOGS(TAG, RTK_LOG_WARN, "Random mac[%02x %02x %02x %02x %02x %02x]\n", cdc->mac[0], cdc->mac[1], cdc->mac[2], cdc->mac[3], cdc->mac[4],
			 cdc->mac[5]);
}

/**
  * @brief  Get mac string descriptor
  * @note   A device that refuses the string, or returns no usable MAC, gets a random one rather than being retried:
  *         the answer does not change, and retrying only ran into the class setup timeout that drops the class.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ecm_get_mac_str(usb_host_t *host)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	u32 len = 0U;
	int status;

	if ((cdc->mac_src_type == CDC_ECM_MAC_UPPER_LAYER_SET) && usbh_cdc_ecm_rtl_has(USBH_RTL815X_CAP_MAC)) {
		/* Programmed into the dongle later, see usbh_cdc_ecm_config_dongle_mac() */
		RTK_LOGS(TAG, RTK_LOG_INFO,  "Upper set mac[%02x %02x %02x %02x %02x %02x]\n", cdc->mac[0], cdc->mac[1], cdc->mac[2], cdc->mac[3], cdc->mac[4],
				 cdc->mac[5]);
		return;
	}

	/* String index 0 names no string but the LANGID table (Ref USB 2.0 9.6.7). A MAC the user supplied is kept. */
	if (cdc->iMACAddressStringId == 0U) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "No MAC str\n");
		if (cdc->mac_src_type == CDC_ECM_MAC_UPPER_LAYER_SET) {
			cdc->mac_valid = 1U;
		} else {
			usbh_cdc_ecm_set_random_mac();
		}
		return;
	}

	status = usbh_ctrl_get_str(host, cdc->iMACAddressStringId, cdc->dongle_ctrl_buf, USBH_CDC_ECM_MAC_STR_BUF_LEN, &len);
	if ((status == RTK_SUCCESS) && (usbh_cdc_str_desc_to_mac(cdc->dongle_ctrl_buf, len, cdc->mac) == RTK_SUCCESS)) {
		cdc->mac_src_type = CDC_ECM_MAC_DONGLE_SUPPLY;
		cdc->mac_valid = 1U;
		RTK_LOGS(TAG, RTK_LOG_INFO,  "Dongle mac[%02x %02x %02x %02x %02x %02x]\n", cdc->mac[0], cdc->mac[1], cdc->mac[2], cdc->mac[3], cdc->mac[4],
				 cdc->mac[5]);
	} else if (cdc->mac_src_type == CDC_ECM_MAC_UPPER_LAYER_SET) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Get MAC str %d err %d, use upper\n", cdc->iMACAddressStringId, status);
		cdc->mac_valid = 1U;
	} else {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Get MAC str %d err %d\n", cdc->iMACAddressStringId, status);
		usbh_cdc_ecm_set_random_mac();
	}
}

/**
  * @brief  Store a register value little endian, as the dongle takes it
  * @param  buf: Destination, USBH_RTL815X_REG_DWORD_LEN bytes
  * @param  value: Register value
  * @retval None
  */
static void usbh_cdc_ecm_put_le32(u8 *buf, u32 value)
{
	buf[0] = (u8)(value & 0xFFU);
	buf[1] = (u8)((value >> 8) & 0xFFU);
	buf[2] = (u8)((value >> 16) & 0xFFU);
	buf[3] = (u8)((value >> 24) & 0xFFU);
}

static void usbh_cdc_ecm_set_dongle_mac(const u8 *mac)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	if (NULL == mac) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Param error, mac is NULL\n");
		return ;
	}

	usb_os_memcpy((void *) & (cdc->mac[0]), (const void *)mac, USB_CDC_MAC_LEN);
	cdc->mac_src_type = CDC_ECM_MAC_UPPER_LAYER_SET;
}

/**
  * @brief  Program the MAC into a Realtek dongle, Ref r8152 __rtl8152_set_mac_address(), waited for
  * @note   PLA_IDR is unlocked, written and locked again. A failed step still locks it again, and the dongle,
  *         which filters RX on its own MAC, then keeps that one: it is read back from the iMACAddress string,
  *         or a random MAC is used if the dongle has none.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ecm_config_dongle_mac(usb_host_t *host)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	int ret;

	ret = usbh_rtl815x_set_mac(host, cdc->mac, cdc->dongle_ctrl_buf);
	if (ret == RTK_SUCCESS) {
		cdc->mac_valid = 1;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Mac set success \n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Set MAC err %d\n", ret);
		cdc->mac_src_type = CDC_ECM_MAC_UNINIT;
		usbh_cdc_ecm_get_mac_str(host);
	}
}

/**
  * @brief  Run the ECM control sequence, each request waited for: the MAC, SET_INTERFACE, then the Realtek
  *         dongle settings (RCR, RX FIFO thresholds, MAC, LED)
  * @note   Host task, from setup(). Only a refused SET_INTERFACE is terminal; every vendor setting is optional,
  *         a refusal only loses the feature.
  * @param  host: Host handle
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG when the data interface can not be selected
  */
static int usbh_cdc_ecm_ctrl_setting(usb_host_t *host)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	u8 high_speed = (usbh_dev_get_speed(host) == USB_SPEED_HIGH) ? 1U : 0U;
	int ret;

	/* A MAC is settled whatever the device answers, a random one on any failure */
	usbh_cdc_ecm_get_mac_str(host);

	ret = usbh_ctrl_set_itf_alt(host, cdc->data_itf_id, cdc->data_alt_set);
	/* A device with a single setting may STALL SET_INTERFACE to it, Ref USB 2.0 9.4.10; any other
	 * refusal leaves the bulk endpoints, which live in that setting, unusable */
	if ((ret != RTK_SUCCESS) && (cdc->data_alt_set != 0U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Set itf %d alt %d err %d\n", cdc->data_itf_id, cdc->data_alt_set, ret);
		return -RTK_ERR_BADARG;
	}

	if (usbh_cdc_ecm_rtl_has(USBH_RTL815X_CAP_RCR)) {
		usb_os_memset((void *)cdc->rcr, 0, 4);
		ret = usbh_rtl815x_read_reg(host, USBH_RTL815X_PLA_RCR, cdc->dongle_ctrl_buf);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Get RCR err %d\n", ret);
		} else {
			usb_os_memcpy((void *)cdc->rcr, (const void *)cdc->dongle_ctrl_buf, USBH_CDC_ECM_CTRL_REG_BUF_LEN);
			/* Ref r8152 rtl8152_set_rx_mode(). Promiscuous accepts every frame, as a bridge forwards
			 * frames to and from MACs other than the dongle's. Otherwise own unicast and broadcast:
			 * the multicast hash table (PLA_MAR) is never programmed, so RCR_AM is left off */
			cdc->rcr[0] &= (u8)~USBH_RTL815X_RCR_ACPT_ALL;
			if (cdc->promiscuous != 0U) {
				cdc->rcr[0] |= (u8)USBH_RTL815X_RCR_ACPT_ALL;
			} else {
				cdc->rcr[0] |= (u8)(USBH_RTL815X_RCR_AB | USBH_RTL815X_RCR_APM);
			}
			usb_os_memcpy((void *)cdc->dongle_ctrl_buf, (const void *)cdc->rcr, USBH_CDC_ECM_CTRL_REG_BUF_LEN);
			ret = usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_RCR, USBH_RTL815X_BYTE_EN_DWORD, cdc->dongle_ctrl_buf);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Set RCR err %d\n", ret);
			}
		}
	}

	if (usbh_cdc_ecm_rtl_has(USBH_RTL815X_CAP_FIFO_CTRL)) {
		/* RX FIFO near full threshold by bus speed, Ref r8152 r8152b_exit_oob() */
		usbh_cdc_ecm_put_le32(cdc->dongle_ctrl_buf, (high_speed != 0U) ? USBH_RTL815X_RXFIFO_THR2_HIGH : USBH_RTL815X_RXFIFO_THR2_FULL);
		ret = usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_RXFIFO_CTRL1, USBH_RTL815X_BYTE_EN_DWORD, cdc->dongle_ctrl_buf);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Set flow ctrl1 err %d\n", ret);
		}
		usbh_cdc_ecm_put_le32(cdc->dongle_ctrl_buf, (high_speed != 0U) ? USBH_RTL815X_RXFIFO_THR3_HIGH : USBH_RTL815X_RXFIFO_THR3_FULL);
		ret = usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_RXFIFO_CTRL2, USBH_RTL815X_BYTE_EN_DWORD, cdc->dongle_ctrl_buf);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Set flow ctrl2 err %d\n", ret);
		}
	}

	if ((cdc->mac_src_type != CDC_ECM_MAC_DONGLE_SUPPLY) && usbh_cdc_ecm_rtl_has(USBH_RTL815X_CAP_MAC)) {
		usbh_cdc_ecm_config_dongle_mac(host);
	}

	if ((cdc->led_cnt != 0U) && usbh_cdc_ecm_rtl_has(USBH_RTL815X_CAP_LED)) {
		usb_os_memset((void *)cdc->dongle_ctrl_buf, 0, USBH_RTL815X_REG_DWORD_LEN);
		usb_os_memcpy((void *)cdc->dongle_ctrl_buf, (const void *) & (cdc->led_value), sizeof(cdc->led_value));
		ret = usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_LEDSEL, USBH_RTL815X_BYTE_EN_WORD, cdc->dongle_ctrl_buf);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Set led color err %d\n", ret);
		}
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
static const u8 *usbh_cdc_ecm_find_union(const usbh_itf_t *itf_data)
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
static int usbh_cdc_ecm_check_data_eps(usbh_itf_desc_t *itf_desc, usbh_ep_desc_t **bulk_in, usbh_ep_desc_t **bulk_out)
{
	usbh_ep_desc_t *ep;
	u8 i;

	*bulk_in = NULL;
	*bulk_out = NULL;

	/* Ref ECM 1.2 3.3.2: the data interface carries one BULK IN and one BULK OUT, nothing else */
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
  * @brief  Locate the ECM function of the active configuration
  * @note   Read only, shared by attach() and usbh_cdc_ecm_check_config() so a configuration that passes the
  *         check is one attach() takes. The comm interface carries one INTR IN endpoint (Ref ECM 1.2 3.3.1). The
  *         data interface is the one its Union names, falling back to the only one present, and its operational
  *         setting is the one with the BULK pair (Ref ECM 1.2 3.3.2, alternate setting 0 has no endpoint).
  *         A device off these rules, e.g. a data interface with extra endpoints, or several data interfaces and
  *         no Union, is refused on purpose rather than bound to a guessed interface.
  * @param  host: Host handle
  * @param  ctrl: Set to the comm interface data
  * @param  data: Set to the operational data interface setting
  * @retval RTK_SUCCESS when the whole function is found, -RTK_ERR_BADARG otherwise
  */
static int usbh_cdc_ecm_find_function(usb_host_t *host, usbh_itf_t **ctrl, usbh_itf_desc_t **data)
{
	usbh_dev_id_t dev_id = {0,};
	usbh_itf_t *itf_data;
	usbh_itf_desc_t *itf_desc;
	usbh_ep_desc_t *ep;
	usbh_ep_desc_t *bulk_in;
	usbh_ep_desc_t *bulk_out;
	const u8 *union_desc;
	u8 data_itf_num = 0xFFU;
	u8 alt_idx;

	*data = NULL;

	dev_id.bInterfaceClass = USB_CDC_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_ECM_SUBCLASS_ECM;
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

	union_desc = usbh_cdc_ecm_find_union(itf_data);
	if (union_desc != NULL) {
		data_itf_num = ((const usb_cdc_ecm_union_func_desc_t *)(const void *)union_desc)->bSubordinateInterface0;
	}

	dev_id.bInterfaceClass = USB_CDC_DATA_INTERFACE_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_SUBCLASS_RESERVED;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	/* Without a Union only a sole data interface is unambiguous: another function of a composite device may own
	 * any other one */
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
		if (usbh_cdc_ecm_check_data_eps(&itf_data->itf_desc_array[alt_idx], &bulk_in, &bulk_out) == RTK_SUCCESS) {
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
  * @retval RTK_SUCCESS on success, -RTK_ERR_BADARG when the device is no usable ECM function
  */
static int usbh_cdc_ecm_parse_itf_desc(usb_host_t *host)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	const usb_cdc_ecm_ethernet_function_desc_t *eth_desc;
	usbh_itf_t *ctrl_itf;
	usbh_itf_desc_t *data_itf_desc;
	usbh_ep_desc_t *bulk_in;
	usbh_ep_desc_t *bulk_out;
	u16 seg_size;

	cdc->vid = usbh_dev_get_desc(host)->idVendor;
	cdc->pid = usbh_dev_get_desc(host)->idProduct;
	cdc->iMACAddressStringId = 0U;

	if (usbh_cdc_ecm_find_function(host, &ctrl_itf, &data_itf_desc) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}
	/* Comm interface: already claimed by the core's Phase 1 match, no need to re-claim here */

	eth_desc = (const usb_cdc_ecm_ethernet_function_desc_t *)(const void *)usbh_desc_find_cs_itf(ctrl_itf,
			   USB_CDC_FUNC_DESC_ETHERNET_NETWORKING, (u8)sizeof(usb_cdc_ecm_ethernet_function_desc_t));
	if (eth_desc != NULL) {
		cdc->iMACAddressStringId = eth_desc->iMACAddress;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Mac string id(%d)\n", cdc->iMACAddressStringId);
		/* The RX buffer holds one 1514-byte frame plus VLAN/QinQ tags; a larger segment is cut short */
		seg_size = eth_desc->wMaxSegmentSize;
		if (seg_size > USBH_CDC_ECM_BULK_BUF_MAX_SIZE) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "MaxSegSize %d > %d\n", seg_size, USBH_CDC_ECM_BULK_BUF_MAX_SIZE);
		}
	} else {
		/* iMACAddressStringId stays 0, which setup() settles with a random MAC (or the user one) */
		RTK_LOGS(TAG, RTK_LOG_WARN, "No eth func desc\n");
	}

	usb_os_memcpy((void *)&cdc->intr_rx.ep_desc, (const void *)&ctrl_itf->itf_desc_array[0].ep_desc_array[0], sizeof(usbh_ep_desc_t));

	/* Already passed in usbh_cdc_ecm_find_function(), called again for the endpoint pointers */
	if (usbh_cdc_ecm_check_data_eps(data_itf_desc, &bulk_in, &bulk_out) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}
	usb_os_memcpy((void *)&cdc->bulk_rx.ep_desc, (const void *)bulk_in, sizeof(usbh_ep_desc_t));
	usb_os_memcpy((void *)&cdc->bulk_tx.ep_desc, (const void *)bulk_out, sizeof(usbh_ep_desc_t));

	cdc->data_itf_id = data_itf_desc->bInterfaceNumber;
	cdc->data_alt_set = data_itf_desc->bAlternateSetting;
	RTK_LOGS(TAG, RTK_LOG_INFO, "Get ECM data if(%d)alt(%d)\n", cdc->data_itf_id, cdc->data_alt_set);

	return RTK_SUCCESS;
}

/**
  * @brief  Usb Attach callback function
  * @param  host: Host handle
  * @retval Status
  */
static int usbh_cdc_ecm_attach(usb_host_t *host) //parse all ep info
{
	int status = -RTK_ERR_BADARG;
	usbh_cdc_ecm_pipe_info_t *pipe_info;
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	/* deinit_all_pipe() needs the host to close what a failed attach opened */
	cdc->host = host;

	if (usbh_cdc_ecm_parse_itf_desc(host) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Parse desc fail\n");
		goto attach_fail;
	}

	/* All three pipes are mandatory, see usbh_cdc_ecm_find_function() */
	pipe_info = &(cdc->intr_rx);
	if (usbh_pipe_open(host, &(pipe_info->pipe), &(pipe_info->ep_desc), &usbh_cdc_ecm_driver) != RTK_SUCCESS) {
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
	pipe_info->pipe.max_timeout_tick = USBH_CDC_ECM_INTR_POLL_MAX_CNT;
	pipe_info->xfer.pipe = &(pipe_info->pipe);
	pipe_info->xfer.len = pipe_info->pipe.ep_mps;
	pipe_info->xfer.buf_len = usb_get_dma_len(pipe_info->pipe.ep_mps, pipe_info->pipe.ep_mps);
	pipe_info->xfer.complete = usbh_cdc_ecm_intr_in_done;

	pipe_info = &(cdc->bulk_tx);
	if (usbh_pipe_open(host, &(pipe_info->pipe), &(pipe_info->ep_desc), &usbh_cdc_ecm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open bulk out pipe fail\n");
		goto attach_fail;
	}
	pipe_info->pipe.max_timeout_tick = USBH_CDC_ECM_BULK_OUT_BUSY_MAX_CNT;
	pipe_info->xfer.pipe = &(pipe_info->pipe);
	pipe_info->xfer.complete = usbh_cdc_ecm_bulk_out_done;
	pipe_info->xfer.flags = USBH_XFER_ZLP;

	pipe_info = &(cdc->bulk_rx);
	if (usbh_pipe_open(host, &(pipe_info->pipe), &(pipe_info->ep_desc), &usbh_cdc_ecm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open bulk in pipe fail\n");
		goto attach_fail;
	}
	/* One 1514-byte Ethernet frame plus VLAN/QinQ tags, rounded up to whole 512-byte packets */
	pipe_info->xfer.buf = (u8 *)usb_os_malloc(USBH_CDC_ECM_BULK_BUF_MAX_SIZE);
	if (pipe_info->xfer.buf == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Malloc bulk rx buf fail\n");
		status = -RTK_ERR_NOMEM;
		goto attach_fail;
	}
	pipe_info->pipe.max_timeout_tick = USBH_CDC_ECM_BULK_IN_IDLE_MAX_CNT;
	pipe_info->xfer.pipe = &(pipe_info->pipe);
	pipe_info->xfer.len = USBH_CDC_ECM_BULK_BUF_MAX_SIZE;
	pipe_info->xfer.buf_len = USBH_CDC_ECM_BULK_BUF_MAX_SIZE;
	pipe_info->xfer.complete = usbh_cdc_ecm_bulk_in_done;

	cdc->halt_retry_cnt = 0U;
	cdc->state = CDC_ECM_STATE_IDLE;

	if ((cdc->cb != NULL) && (cdc->cb->attached != NULL)) {
		cdc->cb->attached();
	}

	return RTK_SUCCESS;

attach_fail:
	/* The core calls no detach() for a failed attach: undo here, and withdraw the host so
	 * usbh_cdc_ecm_is_ready() never reports this class ready on another class's setup */
	usbh_cdc_ecm_deinit_all_pipe();
	cdc->host = NULL;
	return status;
}

/**
  * @brief  Usb Detach callback function.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ecm_detach(usb_host_t *host)
{
	UNUSED(host);
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	cdc->state = CDC_ECM_STATE_IDLE;
	cdc->ready_to_xfer = 0;
	/* These describe the device that is leaving: a later attach must not inherit them. A MAC the user set
	 * through init is kept for the next device. */
	cdc->eth_hw_connect = 0;
	cdc->mac_valid = 0;
	cdc->vid = 0U;
	cdc->pid = 0U;
	if (cdc->mac_src_type != CDC_ECM_MAC_UPPER_LAYER_SET) {
		cdc->mac_src_type = CDC_ECM_MAC_UNINIT;
	}

	usbh_cdc_ecm_deinit_all_pipe();
	cdc->host = NULL;
	/* The closed pipe withdrew its transfer, no completion clears the claim */
	cdc->tx_inflight = 0U;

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
  * @note   The control requests are waited for in place, so setup is done in one call.
  * @param  host: Host handle
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG when the data interface can not be selected
  */
static int usbh_cdc_ecm_setup(usb_host_t *host)
{
	int status;
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	status = usbh_cdc_ecm_ctrl_setting(host);
	if (status != RTK_SUCCESS) {
		return status;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "ECM alt setting finish %d\n", cdc->intr_rx.pipe.pipe_num);

	if ((cdc->cb != NULL) && (cdc->cb->setup != NULL)) {
		cdc->cb->setup();
	}

	cdc->state = CDC_ECM_STATE_XFER;

	/* Nothing moves before usbh_cdc_ecm_set_ready(), which starts the pipes when called earlier */
	usbh_cdc_ecm_start_rx(host);

	return RTK_SUCCESS;
}

/**
  * @brief  Clear a halted endpoint and start the receive pipes again, re-enumerate the device if that keeps failing
  * @note   Host task, from the completion of the halted pipe: CLEAR_FEATURE(ENDPOINT_HALT) is waited for in place,
  *         the other completions being deferred for that time. A halted endpoint answers every transaction with
  *         STALL until the host clears it (Ref USB 2.0 8.4.5 / 9.4.5), so re-submitting only repeats the STALL;
  *         CDC_ECM_STATE_ERROR keeps every completion from re-submitting and the TX API from sending meanwhile.
  *         The request also resets the device data toggle to DATA0, matching the host toggle the STALL interrupt
  *         already reset. Another pipe that halted meanwhile is re-armed after this clear and reports its own STALL.
  * @param  host: Host handle
  * @param  pipe: Halted pipe
  * @retval None
  */
static void usbh_cdc_ecm_halt(usb_host_t *host, const usbh_pipe_t *pipe)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	int ret = -RTK_ERR_IO;

	/* Given up already: wait for the detach the re-enumeration brings */
	if (cdc->state == CDC_ECM_STATE_ERROR) {
		return;
	}
	cdc->state = CDC_ECM_STATE_ERROR;

	while (cdc->halt_retry_cnt < USBH_CDC_ECM_HALT_RETRY_MAX_CNT) {
		ret = usbh_ctrl_clear_halt(host, pipe->ep_addr);
		if (ret == RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "EP%02x halt cleared\n", pipe->ep_addr);
			cdc->halt_retry_cnt = 0U;
			cdc->state = CDC_ECM_STATE_XFER;
			/* A receive completion seen in CDC_ECM_STATE_ERROR was not re-submitted, a TX one was
			 * reported to its sender already */
			usbh_cdc_ecm_start_rx(host);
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
  * @note   Host task or the task calling usbh_cdc_ecm_set_ready(). INTR IN runs once the upper
  *         layer is ready; BULK IN only while the Ethernet link is up as well. A pipe that still
  *         carries its transfer refuses the submit, so calling it again is harmless.
  * @param  host: Host handle
  * @retval None
  */
static void usbh_cdc_ecm_start_rx(usb_host_t *host)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	if ((host == NULL) || (cdc->ready_to_xfer == 0U) || (cdc->state != CDC_ECM_STATE_XFER)) {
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
  * @brief  BULK OUT completion
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_ecm_bulk_out_done(usb_host_t *host, usbh_xfer_t *xfer)
{
#if USBH_CDC_ECM_STATE_TRACE_ENABLE
	usbh_cdc_ecm_host.bulk_tx.trigger_cnt++;
#endif

	if (xfer->status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BULK TX fail %d\n", xfer->status);
		if (xfer->status == -RTK_ERR_USB_STALL) {
			usbh_cdc_ecm_halt(host, xfer->pipe);
		}
	}

	/* A failed frame is dropped (Ethernet is best effort), and the sender released either way */
	usbh_cdc_ecm_host.tx_inflight = 0U;
	usbh_cdc_ecm_cb_bulk_send(xfer->status);
}

static int usbh_cdc_ecm_cb_bulk_receive(u8 *buf, u32 length)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	if (buf == NULL || length == 0) {
		return -RTK_ERR_BADARG;
	}

	if ((cdc->cb != NULL) && (cdc->cb->received != NULL)) {
		cdc->cb->received(buf, length);
	}

	return RTK_SUCCESS;
}

/**
  * @brief  BULK IN completion, receives the next frame
  * @param  host: Host handle
  * @param  xfer: Completed transfer
  * @retval None
  */
static void usbh_cdc_ecm_bulk_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
	cdc->bulk_rx.trigger_cnt++;
#endif

	if (xfer->status == RTK_SUCCESS) {
		usbh_cdc_ecm_cb_bulk_receive(xfer->buf, xfer->actual_len);
	} else if (xfer->status == -RTK_ERR_USB_STALL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BULK RX stall\n");
		/* Started again once the halt is cleared */
		usbh_cdc_ecm_halt(host, xfer->pipe);
		return;
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "BULK RX fail %d\n", xfer->status);
	}

	/* Stopped while the link is down or a halt is being cleared, started again from there */
	if ((cdc->eth_hw_connect != 0U) && (cdc->state == CDC_ECM_STATE_XFER)) {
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
static void usbh_cdc_ecm_intr_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	u8 link_up = cdc->eth_hw_connect;

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
	cdc->intr_rx.trigger_cnt++;
#endif

	if (xfer->status == RTK_SUCCESS) {
		usbh_cdc_ecm_cb_intr_receive(xfer->buf, xfer->actual_len);
	} else if (xfer->status == -RTK_ERR_USB_STALL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "INTR RX stall\n");
		usbh_cdc_ecm_halt(host, xfer->pipe);
		return;
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "INTR RX fail %d\n", xfer->status);
	}

	if (cdc->state == CDC_ECM_STATE_XFER) {
		usbh_xfer_submit(host, xfer);
		/* The link came up: BULK IN starts now */
		if ((link_up == 0U) && (cdc->eth_hw_connect != 0U)) {
			usbh_cdc_ecm_start_rx(host);
		}
	}
}

/**
  * @brief  Start to send BULK data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval Status
  */
static int usbh_cdc_ecm_bulk_send(const u8 *buf, u32 len)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	usbh_cdc_ecm_pipe_info_t *pipe_info = &(cdc->bulk_tx);
	usb_host_t *host = cdc->host;
	int ret;

	if (usbh_cdc_ecm_check_enum_status() != RTK_SUCCESS) {
		return -RTK_ERR_BUSY;
	}

	/* An unopened pipe has pipe_num 0, which is EP0, and ep_mps 0 */
	if ((pipe_info->pipe.pipe_num == 0U) || (pipe_info->pipe.ep_mps == 0U)) {
		return -RTK_ERR_BADARG;
	}

	/* Only in TRANSFER, the host task may have just entered ERROR to clear a halt. Checked and
	 * claimed in one step, since several tasks send: the xfer of a frame in flight is not touched. */
	usb_os_enter_critical();
	if ((cdc->state != CDC_ECM_STATE_XFER) || (cdc->tx_inflight != 0U)) {
		usb_os_exit_critical();
		return -RTK_ERR_BUSY;
	}
	cdc->tx_inflight = 1U;
	usb_os_exit_critical();

	/* The core ends an N*MPS frame with a ZLP */
	pipe_info->xfer.buf = (u8 *)buf;
	pipe_info->xfer.len = len;
	ret = usbh_xfer_submit(host, &(pipe_info->xfer));
	if (ret != RTK_SUCCESS) {
		cdc->tx_inflight = 0U;
	}

	return ret;
}

static int usbh_cdc_ecm_cb_bulk_send(int state)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	/* Release a blocked sender on success and on failure alike, failure reported through bulk_tx_err */
	if (cdc->bulk_tx_block) {
		cdc->bulk_tx_err = (state == RTK_SUCCESS) ? 0U : 1U;
		usb_os_sema_give(cdc->bulk_tx_sema);
	}

	return RTK_SUCCESS;
}

static void usbh_cdc_ecm_tx_status_check(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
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

static void usbh_cdc_ecm_deinit_all_pipe(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	usb_host_t *host = cdc->host;

	if (host == NULL) {
		return;
	}

	if (cdc->intr_rx.pipe.pipe_num) {
		usbh_pipe_close(host, &(cdc->intr_rx.pipe));
		usb_os_mfree((void *)cdc->intr_rx.xfer.buf);
		cdc->intr_rx.xfer.buf = NULL;
	}

	if (cdc->bulk_rx.pipe.pipe_num) {
		usbh_pipe_close(host, &(cdc->bulk_rx.pipe));
		usb_os_mfree((void *)cdc->bulk_rx.xfer.buf);
		cdc->bulk_rx.xfer.buf = NULL;
	}

	if (cdc->bulk_tx.pipe.pipe_num) {
		usbh_pipe_close(host, &(cdc->bulk_tx.pipe));
	}
}

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
static void usbh_cdc_ecm_trace_thread(void *param)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	UNUSED(param);
	usbh_cdc_ecm_trace_task_init_flag = 1;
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

static void usbh_cdc_ecm_trace_task_init(void)
{
	int status;
	if (usbh_cdc_ecm_trace_task_init_flag) {
		return;
	}

	status = rtos_task_create(&usbh_cdc_ecm_trace_task, "usbh_cdc_ecm_trace_thread", usbh_cdc_ecm_trace_thread, NULL, 1024U * 2, 1U);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ecm dump task fail\n");
	}
}

static void usbh_cdc_ecm_trace_task_deinit(void)
{
	if (usbh_cdc_ecm_trace_task != NULL) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Del trace task\n");
		rtos_task_delete(usbh_cdc_ecm_trace_task);
		usbh_cdc_ecm_trace_task = NULL;
	}

	usbh_cdc_ecm_trace_task_init_flag = 0;
}

static void usbh_cdc_ecm_trace_time_cnt(void)
{
#if USBH_TP_TRACE_DEBUG
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	if (cdc->host) {
		printf("Status %lld %lld %lld 0x%" PRIx64 " %lld\n",
			   cdc->host->isr_process_time_max, cdc->host->isr_process_time,
			   cdc->host->isr_enter_period_max, cdc->host->isr_enter_period,
			   cdc->host->isr_enter_time);
	}
#endif
}

static void usbh_cdc_ecm_reset_test_cnt(void)
{
#if USBH_TP_TRACE_DEBUG
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	usb_host_t *host;

	if (cdc && cdc->host) {
		host = cdc->host;

		host->isr_process_time_max = 0;
		host->isr_enter_period_max = 0;

		host->isr_enter_time = 0;
		usbh_cdc_ecm_trace_time_cnt();
	}
#endif
}

static void usbh_cdc_ecm_cmd_entry(u16 argc, char **argv)
{
	int status = RTK_SUCCESS;
	/* argv[0] is reserved by the AT parser, argv[1] holds the first parameter */
	const char *cmd = (argc >= 2U) ? argv[1] : NULL;

	if ((cmd == NULL) || (_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBHECMT=<cmd>\n");
		RTK_LOGS(TAG, RTK_LOG_INFO, "  reset       Reset the ISR timing counters\n");
		RTK_LOGS(TAG, RTK_LOG_INFO, "  dumptime    Print the ISR timing counters\n");
		RTK_LOGS(TAG, RTK_LOG_INFO, "  help        Print this help\n");
		RTK_LOGS(TAG, RTK_LOG_INFO, "Counters are only kept when USBH_TP_TRACE_DEBUG is set\n");
		status = (cmd == NULL) ? -RTK_ERR_BADARG : RTK_SUCCESS;
	} else if (_stricmp(cmd, "reset") == 0) {
		usbh_cdc_ecm_reset_test_cnt();
	} else if (_stricmp(cmd, "dumptime") == 0) {
		usbh_cdc_ecm_trace_time_cnt();
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBHECMT=help\n", cmd);
		status = -RTK_ERR_BADARG;
	}

	if (status == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, status);
	}
}
#endif

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Init CDC ECM class
  * @param  cb: User callback
  * @retval Status
  */
int usbh_cdc_ecm_init(const usbh_cdc_ecm_cb_t *cb, const usbh_cdc_ecm_config_t *cfg)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	int ret = RTK_SUCCESS;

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

	usb_os_memset((void *)cdc, 0x00, sizeof(usbh_cdc_ecm_host_t));

	if (usb_os_sema_create(&(cdc->bulk_tx_sema)) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "TX_Sema create fail\n");
		return -RTK_ERR_BADARG;
	}

	/* Every D2H request on it reserves a whole EP0 packet, whatever its wLength */
	cdc->dongle_ctrl_buf = (u8 *)usb_os_malloc(USB_MAX_EP0_SIZE);
	if (NULL == cdc->dongle_ctrl_buf) {
		ret = -RTK_ERR_NOMEM;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Get ctrl buf mem fail\n");
		goto ctrl_buf_fail;
	}

	cdc->mac_valid = 0;

	/* cfg == NULL is valid: mac_valid is set later during enumeration, led_cnt == 0 makes
	 * LED setup skip gracefully and promiscuous == 0 keeps the dongle RX filter on. */
	cdc->led_cnt = 0;
	if (cfg != NULL) {
		cdc->promiscuous = (cfg->promiscuous != 0U) ? 1U : 0U;
		if (cfg->mac_value != NULL) {
			usbh_cdc_ecm_set_dongle_mac(cfg->mac_value);
		}
		if ((cfg->led_array != NULL) && (cfg->led_cnt > 0U)) {
			/* The dongle has one LED register: only the first value is ever written */
			cdc->led_value = cfg->led_array[0];
			cdc->led_cnt = 1U;
		}
	}

	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "CB init fail\n");
			goto user_init_fail;
		}
	}

	cdc->cb = cb;

	ret = usbh_class_register(&usbh_cdc_ecm_driver);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Register class fail %d\n", ret);
		cdc->cb = NULL;
		goto user_deinit;
	}

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
	usbh_cdc_ecm_trace_task_init();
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
	usb_os_mfree((void *)cdc->dongle_ctrl_buf);
	cdc->dongle_ctrl_buf = NULL;
ctrl_buf_fail:
	usb_os_sema_delete(cdc->bulk_tx_sema);

	return ret;
}

/**
  * @brief  Deinitialize the USB ECM Class
  */
void usbh_cdc_ecm_deinit(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	/* Close the TX gate first: the TX API rejects new callers from here on, and the ones
	 * already inside are waited for in tx_status_check() before their resources go away */
	usb_os_enter_critical();
	cdc->tx_open = 0U;
	usb_os_exit_critical();

	cdc->eth_hw_connect = 0;
	cdc->ready_to_xfer = 0;

	/* Before anything is freed: on RTK_SUCCESS no attach/setup/detach of this
	 * class runs any more, an EP0 request it left in flight is halted and an ISOC completion still
	 * running on another core is waited out. Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_cdc_ecm_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

#if USBH_CDC_ECM_STATE_TRACE_ENABLE
	usbh_cdc_ecm_trace_task_deinit();
#endif

	/* Halt the channels before a blocked sender is released: it takes its frame back on
	 * return, and as in detach() a TX the closed pipe never completes is reported failed */
	usbh_cdc_ecm_deinit_all_pipe();
	cdc->bulk_tx_err = 1U;
	usbh_cdc_ecm_tx_status_check();
	usb_os_sema_delete(cdc->bulk_tx_sema);

	cdc->host = NULL;

	usb_os_mfree((void *)cdc->dongle_ctrl_buf);
	cdc->dongle_ctrl_buf = NULL;
	cdc->led_cnt = 0;

	if ((cdc->cb != NULL) && (cdc->cb->deinit != NULL)) {
		cdc->cb->deinit();
	}

	cdc->cb = NULL;
}

/**
  * @brief  choose the right config descriptor while there has more then one config descriptor
  * @param  host: Host handle
  * @retval Status
  */
int usbh_cdc_ecm_choose_config(usb_host_t *host)
{
	//choose ecm cfg_num
	usbh_dev_id_t dev_id = {0,};
	dev_id.bInterfaceClass = USB_CDC_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_CDC_ECM_SUBCLASS_ECM;
	dev_id.bInterfaceProtocol = 0x00;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_INFO;
	u8 cfg_idx = usbh_config_find(host, &dev_id);
	return usbh_config_select(host, cfg_idx);
}

int usbh_cdc_ecm_check_config(usb_host_t *host)
{
	usbh_itf_t *ctrl_itf;
	usbh_itf_desc_t *data_itf_desc;

	/* The same rules as attach(), so a configuration accepted here is one attach() takes */
	if (usbh_cdc_ecm_find_function(host, &ctrl_itf, &data_itf_desc) == RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Check success idx\n");
		return RTK_SUCCESS;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Check fail idx\n");
	return -RTK_ERR_BADARG;
}

/**
  * @brief  Check usb enum status
  * @retval true if the device is enumerated and configured, false otherwise
  */
bool usbh_cdc_ecm_is_ready(void)
{
	return (usbh_cdc_ecm_check_enum_status() == RTK_SUCCESS);
}

/**
  * @brief  Signal upper-layer preparation is complete and start the Ethernet data
  *         transfer (bulk/intr), see usbh_cdc_ecm_start_rx()
  */
void usbh_cdc_ecm_set_ready(void)
{
	usbh_cdc_ecm_host.ready_to_xfer = 1;
	/* Called before setup() finished, the pipes are started from there instead */
	usbh_cdc_ecm_start_rx(usbh_cdc_ecm_host.host);
}

/**
  * @brief  Send one Ethernet frame, called by usbh_cdc_ecm_transmit() inside the TX gate
  * @param  buf: Data buffer
  * @param  len: Data length
  * @param  block: Whether block until xfer done
  * @retval Status
  */
static int usbh_cdc_ecm_tx_frame(const u8 *buf, u32 len, u8 block)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	u8 retry_cnt = 0;
	int ret;

	if (block) {
		cdc->bulk_tx_err = 0U;
		/* Drop a give left over from a TX nobody waited for (e.g. by detach), else the take
		 * below would return before this TX completes */
		usb_os_sema_take(cdc->bulk_tx_sema, 0U);
		cdc->bulk_tx_block = 1;
	}

	while (1) {
		ret = usbh_cdc_ecm_bulk_send(buf, len);
		if (ret == RTK_SUCCESS) {
			//success
			break;
		}
		if (++retry_cnt > 100) { //100ms
			RTK_LOGS(TAG, RTK_LOG_ERROR, "TX drop(%d)\n", len);
			ret = RTK_FAIL;
			break;
		} else {
			usb_os_delay_us(1);
		}
	}

	/* Wait for usbh_cdc_ecm_cb_bulk_send() to give the sema */
	if ((ret == RTK_SUCCESS) && block) {
		/* No timeout on purpose: every submitted TX ends in usbh_cdc_ecm_cb_bulk_send() or detach, and returning
		 * earlier would hand the buffer back to the caller while the controller still reads it. A deinit,
		 * which closes tx_open first and then halts every pipe, ends the wait too.
		 * The caller shall be a task that can block, see usbh_cdc_ecm_transmit(): inside a critical section
		 * or the PMU suspend flow the take fails at once and the host task that gives the sema never runs. */
		while ((usb_os_sema_take(cdc->bulk_tx_sema, USB_OS_WAIT_FOREVER) != RTK_SUCCESS) && (cdc->tx_open != 0U)) {
			usb_os_sleep_ms(1U);
		}
		if (cdc->bulk_tx_err != 0U) {
			ret = -RTK_ERR_IO;
		}
	}

	cdc->bulk_tx_block = 0;

	return ret;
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
int usbh_cdc_ecm_transmit(const u8 *buf, u32 len, u8 block)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	int ret;

	/* A blocking send waits on a semaphore */
	if (usb_os_is_in_interrupt()) {
		return -RTK_ERR_BADARG;
	}

	/* The frame is read by DMA: a bad buffer would only fail later in the HAL, after a non-blocking
	 * caller was told the frame was taken */
	if ((buf == NULL) || (len == 0U) || (USB_IS_MEM_DMA_ALIGNED(buf) == 0)) {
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

	ret = usbh_cdc_ecm_tx_frame(buf, len, block);

	usb_os_enter_critical();
	cdc->tx_users--;
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Get the current network link state (uplink status).
  *
  * @note   For RTK ECM devices the link state is driven by the CDC
  *         NOTIFY_NETWORK_CONNECTION notification received over the interrupt
  *         endpoint and reflected in eth_hw_connect.
  *
  *         For 4G cellular dongles (any non-RTK VID) the ECM interface is a
  *         bridge to a mobile data connection: the physical "link" concept maps
  *         to the cellular registration state, which is managed entirely by the
  *         modem's AT command layer (e.g. AT+CGATT, AT+NETOPEN). By the time
  *         usbh_cdc_ecm_set_ready() is called the AT dial sequence has
  *         already confirmed the data path is up, so eth_hw_connect is not
  *         meaningful -- we return true unconditionally and let the upper layer
  *         (link_change_thread) trigger DHCP / IP assignment.
  *
  * @retval true: Network link is up (connected to uplink).
  *         false: Network link is down (disconnected, or USB not yet enumerated).
  */
bool usbh_cdc_ecm_get_link_status(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	/* check whether the device setup phase is complete */
	if (usbh_cdc_ecm_check_enum_status() != RTK_SUCCESS) {
		return false;
	}

	/* eth_hw_connect is updated exclusively by the intr-RX callback
	 * (usbh_cdc_ecm_cb_intr_receive), which is only scheduled when
	 * ready_to_xfer == 1. Guard here makes the dependency explicit:
	 * link state is meaningless until the transfer path is live. */
	if (!cdc->ready_to_xfer) {
		return false;
	}

	/* RTK ECM device: honour the NOTIFY_NETWORK_CONNECTION indication. */
	if (usbh_cdc_ecm_get_vid() == USB_VID) {
		return (cdc->eth_hw_connect != 0U);
	}

	/* 4G dongle (non-RTK VID): cellular link state is managed by the AT
	 * command layer, not by CDC notifications. Return true so the upper layer
	 * proceeds to DHCP / IP assignment immediately after usbh_cdc_ecm_set_ready(). */
	return true;
}

/**
  * @brief  Get the mac str, if the dongle support the standard CDC ECM
  * @retval mac string,the length is 6 Bytes
  */
const u8 *usbh_cdc_ecm_get_mac(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;

	/* No wait: the MAC is settled in setup(), before the device reports ready, so waiting here
	 * only stalled the caller's link poll while no device was attached.
	 * The host task writes mac before mac_valid and both before connect_state reaches SETUP, so a caller that
	 * first waits for usbh_cdc_ecm_is_ready(), as every in-tree one does, reads a complete MAC. */
	if (cdc->mac_valid == 0) {
		return NULL;
	}

	return cdc->mac;
}

/**
  * @brief  Get the Vendor ID of the attached CDC ECM device.
  * @retval VID, or 0 if not attached.
  */
u16 usbh_cdc_ecm_get_vid(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	return cdc->vid;
}

/**
  * @brief  Get the Product ID of the attached CDC ECM device.
  * @retval PID, or 0 if not attached.
  */
u16 usbh_cdc_ecm_get_pid(void)
{
	usbh_cdc_ecm_host_t *cdc = &usbh_cdc_ecm_host;
	return cdc->pid;
}

__attribute__((weak))
int usb_ethernet_transmit(u8 *buf, u32 len, u8 block)
{
	return usbh_cdc_ecm_transmit(buf, len, block);
}
