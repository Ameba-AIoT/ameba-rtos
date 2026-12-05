/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usb_os.h"
#include "usb_ch9.h"
#include "usbh_cdc.h"

/* Private defines -----------------------------------------------------------*/

/* Value usbh_cdc_hex_to_nibble() returns for a character that is no hexadecimal digit */
#define USBH_CDC_HEX_INVALID        0xFFU

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static u8 usbh_cdc_hex_to_nibble(u8 hex);

/* Private variables ---------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Convert one ASCII hexadecimal digit to its value
  * @param  hex: ASCII character
  * @retval 0x0 to 0xF, USBH_CDC_HEX_INVALID when the character is not a hexadecimal digit
  */
static u8 usbh_cdc_hex_to_nibble(u8 hex)
{
	if ((hex >= (u8)'0') && (hex <= (u8)'9')) {
		return (u8)(hex - (u8)'0');
	}
	if ((hex >= (u8)'A') && (hex <= (u8)'F')) {
		return (u8)(0xAU + (hex - (u8)'A'));
	}
	if ((hex >= (u8)'a') && (hex <= (u8)'f')) {
		return (u8)(0xAU + (hex - (u8)'a'));
	}

	return USBH_CDC_HEX_INVALID;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Decode the MAC address of an iMACAddress string descriptor
  * @note   Ref CDC ECM 1.2 5.4: 12 hexadecimal digits, most significant first, in UTF-16LE. Only the low byte of
  *         each character is read. Decoded aside, so a bad string leaves mac untouched.
  * @param  desc: String descriptor as received
  * @param  len: Bytes received
  * @param  mac: USB_CDC_MAC_LEN bytes
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG when the descriptor holds no usable MAC
  */
int usbh_cdc_str_desc_to_mac(const u8 *desc, u32 len, u8 *mac)
{
	u8 val[USB_CDC_MAC_LEN];
	u8 nonzero = 0U;
	u8 hi;
	u8 lo;
	u8 i;

	if ((len < USB_CDC_MAC_STR_DESC_LEN) || (desc[0] < USB_CDC_MAC_STR_DESC_LEN) || (desc[1] != USB_DESC_TYPE_STRING)) {
		return -RTK_ERR_BADARG;
	}

	for (i = 0U; i < USB_CDC_MAC_LEN; i++) {
		hi = usbh_cdc_hex_to_nibble(desc[2U + (4U * i)]);
		lo = usbh_cdc_hex_to_nibble(desc[4U + (4U * i)]);
		if ((hi == USBH_CDC_HEX_INVALID) || (lo == USBH_CDC_HEX_INVALID)) {
			return -RTK_ERR_BADARG;
		}
		val[i] = (u8)((hi << 4U) | lo);
		nonzero |= val[i];
	}

	if (nonzero == 0U) {
		return -RTK_ERR_BADARG;
	}

	usb_os_memcpy((void *)mac, (const void *)val, USB_CDC_MAC_LEN);
	return RTK_SUCCESS;
}

/**
  * @brief  Make a random locally administered unicast MAC address
  * @param  mac: USB_CDC_MAC_LEN bytes
  * @retval RTK_SUCCESS, RTK_FAIL if the TRNG failed and the timestamp was used instead
  */
int usbh_cdc_mac_random(u8 *mac)
{
	int ret = RTK_SUCCESS;
	u32 ts;

	/* A TRNG failure (FIFO not ready) would leave zeros or the previous MAC: the caller must get a MAC
	 * either way, so the last 4 bytes take the timestamp instead */
	if (TRNG_get_random_bytes(mac, USB_CDC_MAC_LEN) != RTK_SUCCESS) {
		ts = usb_os_get_timestamp_ms();
		usb_os_memcpy((void *)&mac[2], (const void *)&ts, sizeof(ts));
		ret = RTK_FAIL;
	}
	mac[0] = (u8)((mac[0] & 0xFEU) | 0x02U);

	return ret;
}
