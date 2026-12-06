/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbd_cdc.h"

/* Private defines -----------------------------------------------------------*/

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static inline char usbd_cdc_nibble_to_hex(u8 value);

/* Private variables ---------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Convert a nibble to its uppercase ASCII hex character
  * @param  value: Nibble 0x0 to 0xF, every caller masks it with 0x0F
  * @retval '0' to '9' or 'A' to 'F'
  */
static inline char usbd_cdc_nibble_to_hex(u8 value)
{
	if (value <= 0x9U) {
		return (char)('0' + value);
	}

	return (char)('A' + (value - 0xAU));
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Convert a MAC address to its 12 character uppercase hex string
  * @param  mac: MAC address, USB_CDC_MAC_LEN bytes
  * @param  mac_str: Null-terminated string, at least USB_CDC_MAC_STR_LEN + 1 bytes
  * @retval None
  */
void usbd_cdc_mac_to_str(const u8 *mac, char *mac_str)
{
	u8 str_index = 0U;
	u8 i;

	for (i = 0U; i < USB_CDC_MAC_LEN; i++) {
		mac_str[str_index++] = usbd_cdc_nibble_to_hex((u8)((mac[i] >> 4) & 0x0FU));
		mac_str[str_index++] = usbd_cdc_nibble_to_hex((u8)(mac[i] & 0x0FU));
	}

	mac_str[str_index] = '\0';
}
