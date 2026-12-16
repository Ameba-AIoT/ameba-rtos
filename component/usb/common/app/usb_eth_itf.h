/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_ETH_ITF_H
#define USB_ETH_ITF_H

/* Includes ------------------------------------------------------------------*/

#include "basic_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  Network interface control of the USB Ethernet applications
 *
 * One Ethernet interface of the network stack, whose frames a CDC ECM/NCM or RNDIS class carries:
 * its MAC, link, administrative state, default route, IPv4 address, DHCP client and DHCP server.
 * The header is common to the SDKs, usb_eth_itf.c implements it on the network stack of each, so
 * the network examples run unchanged on any of them.
 *
 * The frames take another path, usb_eth_adapter.h: the application registers its TX with
 * usb_eth_func_register() and hands each received frame to usb_eth_receive(). The network stack
 * attaches the interface to the adapter, the application does not.
 *
 * Errors: RTK_SUCCESS on success, a negative code of the SDK otherwise. Compare a result with
 * RTK_SUCCESS only, the codes differ between the SDKs.
 */

/** @addtogroup USB_Common_API USB Common API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Common_Constants USB Common Constants
 *  @{
 */

/** @defgroup USB_Common_Eth_Itf_Constants USB Ethernet Interface Constants
 *  @brief MAC length and MAC log format of the USB Ethernet interface.
 *  @{
 */

#define USB_ETH_ITF_HWADDR_LEN  6U  /**< Bytes of a MAC address */

/**
 * @brief Log format of a MAC address, with USB_ETH_ITF_MAC_ARG().
 */
#define USB_ETH_ITF_MAC_FMT     "%02x:%02x:%02x:%02x:%02x:%02x"

/**
 * @brief Arguments of USB_ETH_ITF_MAC_FMT for a MAC address.
 * @param x: MAC address, USB_ETH_ITF_HWADDR_LEN bytes.
 */
#define USB_ETH_ITF_MAC_ARG(x)  ((const u8 *)(x))[0], ((const u8 *)(x))[1], ((const u8 *)(x))[2], \
	((const u8 *)(x))[3], ((const u8 *)(x))[4], ((const u8 *)(x))[5]

/** @} End of USB_Common_Eth_Itf_Constants group */
/** @} End of USB_Common_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Common_Types USB Common Types
 *  @{
 */

/** @defgroup USB_Common_Eth_Itf_Types USB Ethernet Interface Types
 *  @brief Result of the DHCP client of the USB Ethernet interface.
 *  @{
 */

/**
 * @brief Result of usb_eth_itf_dhcpc_request().
 */
typedef enum {
	USB_ETH_ITF_DHCPC_ADDRESS_ASSIGNED = 0, /**< Bound, the interface has an address */
	USB_ETH_ITF_DHCPC_TIMEOUT,              /**< No lease within the time of the client, retry later */
	USB_ETH_ITF_DHCPC_STOP,                 /**< Stopped by usb_eth_itf_dhcpc_stop(), or no interface */
} usb_eth_itf_dhcpc_status_t;

/** @} End of USB_Common_Eth_Itf_Types group */
/** @} End of USB_Common_Types group */

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Common_Functions USB Common Functions
 *  @{
 */

/** @defgroup USB_Common_Eth_Itf_Functions USB Ethernet Interface Functions
 *  @brief MAC, link, administrative state, default route, address and DHCP of the USB Ethernet interface.
 *  @{
 */

/**
 * @brief  Bring the interface into use, link down.
 * @note   Task context, safe to call again.
 * @param  mac: MAC address, NULL keeps the current one.
 * @return RTK_SUCCESS, or a negative error code without the interface.
 */
int usb_eth_itf_init(const u8 *mac);

/**
 * @brief  Take the interface out of use: DHCP client stopped, link down.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_deinit(void);

/**
 * @brief  Set the MAC address of the interface.
 * @note   Task context.
 * @param  mac: MAC address, USB_ETH_ITF_HWADDR_LEN bytes, NULL is ignored.
 * @return None
 */
void usb_eth_itf_set_mac(const u8 *mac);

/**
 * @brief  Get the MAC address of the interface.
 * @return MAC address, USB_ETH_ITF_HWADDR_LEN bytes, never NULL: all zero without the interface.
 */
const u8 *usb_eth_itf_get_mac(void);

/**
 * @brief  Carrier on: the USB link is up.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_set_link_up(void);

/**
 * @brief  Carrier off and the DHCP client stopped: the USB link is down.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_set_link_down(void);

/**
 * @brief  Administratively up: the stack sends and receives on the interface.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_set_up(void);

/**
 * @brief  DHCP client stopped, address removed, link down and administratively down.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_set_down(void);

/**
 * @brief  Make the interface the default route, or give the default route back.
 * @note   Task context.
 * @param  is_default: true for the USB interface, false to give it back to the other interface.
 * @return None
 */
void usb_eth_itf_set_default(bool is_default);

/**
 * @brief  Tell whether the interface is the default route.
 * @return true while it is.
 */
bool usb_eth_itf_is_default(void);

/**
 * @brief  Set the static IPv4 address, netmask and gateway, each a.b.c.d as CONCAT_TO_UINT32(a, b, c, d).
 * @note   Task context.
 * @param  ip: Address.
 * @param  netmask: Netmask.
 * @param  gw: Gateway.
 * @return None
 */
void usb_eth_itf_set_ip(u32 ip, u32 netmask, u32 gw);

/**
 * @brief  Get the IPv4 address of the interface, in the form of usb_eth_itf_set_ip().
 * @return Address, 0 when none.
 */
u32 usb_eth_itf_get_ip(void);

/**
 * @brief  Set the DNS server of the network stack, a.b.c.d as CONCAT_TO_UINT32(a, b, c, d).
 * @note   Task context. For a static address: a DHCP lease brings its own server.
 * @param  dns: Server address.
 * @return None
 */
void usb_eth_itf_set_dns(u32 dns);

/**
 * @brief  Run the DHCP client until it is bound, times out or is stopped.
 * @note   Blocking, task context.
 * @return A value of usb_eth_itf_dhcpc_status_t.
 */
u8 usb_eth_itf_dhcpc_request(void);

/**
 * @brief  Stop the DHCP client: a usb_eth_itf_dhcpc_request() in progress returns USB_ETH_ITF_DHCPC_STOP.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_dhcpc_stop(void);

/**
 * @brief  Run the DHCP server of the interface, leases in the subnet of the usb_eth_itf_set_ip() address.
 * @note   Task context.
 * @return RTK_SUCCESS, or a negative error code.
 */
int usb_eth_itf_dhcpd_start(void);

/**
 * @brief  Stop the DHCP server.
 * @note   Task context.
 * @return None
 */
void usb_eth_itf_dhcpd_stop(void);

/** @} End of USB_Common_Eth_Itf_Functions group */
/** @} End of USB_Common_Functions group */

/** @} End of USB_Common_API group */

#ifdef __cplusplus
}
#endif

#endif /* USB_ETH_ITF_H */
