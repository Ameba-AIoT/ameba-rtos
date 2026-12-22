/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_ETH_BRIDGE_H
#define USB_ETH_BRIDGE_H

/* Includes ------------------------------------------------------------------*/

#include "basic_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  Layer 2 bridge between the Wi-Fi STA interface and the USB Ethernet interface
 *
 * Once started, every frame received on one interface is sent out on the other instead of being
 * handed to the network stack: the peer behind the USB link reaches the AP network through the
 * STA. The STA has one MAC, so every implementation rewrites the frames the same way:
 * - towards the Wi-Fi side: the source MAC, and the ARP sender address, become the STA MAC; the peer
 *   MAC is learned from the source of each frame, one peer only; a DHCP request (BOOTREQUEST, UDP
 *   68 -> 67) gets the BOOTP broadcast flag and a zero UDP checksum, as the AP does not deliver a
 *   reply unicast to the peer MAC;
 * - towards the USB side: a broadcast or multicast frame goes as it is; a unicast one is addressed
 *   to the peer MAC (the ARP target address too), dropped while no peer is learned.
 * IPv6 frames are dropped in both directions.
 * The header is common to the SDKs, usb_eth_bridge.c implements it on the network stack of each.
 *
 * The frames of the USB link still take usb_eth_adapter.h, and the link, administrative state
 * and default route of the USB interface stay with usb_eth_itf.h.
 */

/** @addtogroup USB_Common_API USB Common API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/* Exported types ------------------------------------------------------------*/

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Common_Functions USB Common Functions
 *  @{
 */

/** @defgroup USB_Common_Eth_Bridge_Functions USB Ethernet Bridge Functions
 *  @brief Uplink state, start and stop of the Wi-Fi STA to USB Ethernet bridge.
 *  @{
 */

/**
 * @brief  Tell whether the uplink, the Wi-Fi STA, is connected.
 * @return true while connected.
 */
bool usb_eth_bridge_uplink_is_ready(void);

/**
 * @brief  Start bridging the two interfaces, the peer MAC forgotten.
 * @note   Task context. Safe to call again while started: nothing changes.
 * @return RTK_SUCCESS, or a negative error code without either interface.
 */
int usb_eth_bridge_start(void);

/**
 * @brief  Stop bridging: both interfaces hand their frames to the network stack again.
 * @note   Task context. Safe to call while stopped. A frame already being bridged finishes.
 * @return None
 */
void usb_eth_bridge_stop(void);

/** @} End of USB_Common_Eth_Bridge_Functions group */
/** @} End of USB_Common_Functions group */

/** @} End of USB_Common_API group */

#ifdef __cplusplus
}
#endif

#endif /* USB_ETH_BRIDGE_H */
