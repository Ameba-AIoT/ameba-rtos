/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBD_CDC_H
#define USBD_CDC_H

/* Includes ------------------------------------------------------------------*/

#include "basic_types.h"
#include "usb_cdc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file   usbd_cdc.h
 * @brief  Helpers shared by the USBD Ethernet-carrying CDC classes (ECM, NCM).
 */

/** @addtogroup USB_Device_API USB Device API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/* Exported types ------------------------------------------------------------*/

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Device_Functions USB Device Functions
 *  @{
 */
/** @defgroup Device_CDC_Functions Device CDC Functions
 *  @brief Helpers shared by the USBD Ethernet-carrying CDC classes (ECM, NCM).
 *  @{
 */

/**
 * @brief Convert a MAC address to its 12 character uppercase hex string, as a CDC
 *        iMACAddress string descriptor carries it (Ref CDC ECM 1.2 5.4).
 * @param[in]  mac: MAC address, USB_CDC_MAC_LEN bytes.
 * @param[out] mac_str: Null-terminated string, at least USB_CDC_MAC_STR_LEN + 1 bytes.
 * @return None
 */
void usbd_cdc_mac_to_str(const u8 *mac, char *mac_str);

/** @} End of Device_CDC_Functions group */
/** @} End of USB_Device_Functions group */
/** @} End of USB_Device_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBD_CDC_H */
