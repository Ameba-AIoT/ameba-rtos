/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_CDC_H
#define USBH_CDC_H

/* Includes ------------------------------------------------------------------*/

#include "basic_types.h"
#include "usb_cdc.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file   usbh_cdc.h
 * @brief  Helpers shared by the USBH Ethernet-carrying CDC classes (ECM, NCM, RNDIS).
 */

/** @addtogroup USB_Host_API USB Host API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/* Exported types ------------------------------------------------------------*/

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 *  @{
 */
/** @defgroup Host_CDC_Functions Host CDC Functions
 *  @brief Helpers shared by the USBH Ethernet-carrying CDC classes (ECM, NCM, RNDIS).
 *  @{
 */

/**
 * @brief Decode the MAC address of an iMACAddress string descriptor (Ref CDC ECM 1.2 5.4).
 * @param[in]  desc: String descriptor as received.
 * @param[in]  len: Bytes received.
 * @param[out] mac: USB_CDC_MAC_LEN bytes, written only on success.
 * @return RTK_SUCCESS, -RTK_ERR_BADARG if the descriptor is short or no string descriptor, holds a
 *         character that is no hexadecimal digit, or an all-zero address.
 */
int usbh_cdc_str_desc_to_mac(const u8 *desc, u32 len, u8 *mac);

/**
 * @brief Make a random locally administered unicast MAC address (Ref IEEE 802 9.2): I/G bit 0 so it is
 *        never a group address, U/L bit 1 so it can not clash with a vendor assigned one.
 * @param[out] mac: USB_CDC_MAC_LEN bytes.
 * @return RTK_SUCCESS, RTK_FAIL if the TRNG failed: the last 4 bytes then take the timestamp, which is
 *         unique enough for a locally administered address on one link, not random.
 */
int usbh_cdc_mac_random(u8 *mac);

/** @} End of Host_CDC_Functions group */
/** @} End of USB_Host_Functions group */
/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_CDC_H */
