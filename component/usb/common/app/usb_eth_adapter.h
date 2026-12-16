/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_ETH_ADAPTER_H
#define USB_ETH_ADAPTER_H

/* Includes ------------------------------------------------------------------*/

#include "basic_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  Link between the USB Ethernet functions and the network stack
 *
 * The USB side, the application running a CDC ECM/NCM or RNDIS class, registers its TX operation and passes each
 * received frame on. The network stack registers its RX handler and sends each frame through the adapter. Neither
 * side refers to the other: the network stack sees no USB symbol, the USB classes see no network stack symbol.
 * Only plain types cross the interface, so the network stack includes this header alone.
 */

/** @addtogroup USB_Common_API USB Common API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Common_Types USB Common Types
 *  @{
 */
/** @defgroup USB_Common_Eth_Types USB Ethernet Adapter Types
 *  @brief Operations of the USB side and callbacks of the network side.
 *  @{
 */

/**
 * @brief Operations of the USB Ethernet function, what the adapter calls down into. Registered by the USB side.
 */
typedef struct {
	/**
	 * @brief  Send one Ethernet frame.
	 * @note   Called by the network stack, task context. It may still be called once after
	 *         usb_eth_func_unregister() returned, so it shall fail safely when the USB stack is gone.
	 * @param  buf: Frame, kept valid until it returns.
	 * @param  len: Frame length in bytes.
	 * @param  block: 1 to wait for the transfer to complete.
	 * @return RTK_SUCCESS, or a negative error code.
	 */
	int (*transmit)(const u8 *buf, u32 len, u8 block);
} usb_eth_func_ops_t;

/**
 * @brief Callbacks of the network interface, what the adapter calls up into. Registered by the network side.
 */
typedef struct {
	/**
	 * @brief  Take one received Ethernet frame.
	 * @note   Called from the RX callback of the USB class, task context.
	 * @param  buf: Frame, valid until it returns: it copies what it keeps.
	 * @param  len: Frame length in bytes.
	 * @return None
	 */
	void (*received)(u8 *buf, u32 len);
} usb_eth_netif_cb_t;

/** @} End of USB_Common_Eth_Types group */
/** @} End of USB_Common_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Common_Functions USB Common Functions
 *  @{
 */
/** @defgroup USB_Common_Eth_Functions USB Ethernet Adapter Functions
 *  @brief Registration of both sides and the frame paths between them.
 *  @{
 */

/**
 * @brief  Register the operations of the USB Ethernet function.
 * @note   USB side, task context. One function at a time: the network stack has a single USB netif.
 * @param  ops: Operations, kept valid while registered, typically a static const.
 * @return RTK_SUCCESS, -RTK_ERR_BADARG for a NULL ops or transmit, -RTK_ERR_BUSY if another function is registered.
 */
int usb_eth_func_register(const usb_eth_func_ops_t *ops);

/**
 * @brief  Unregister the operations of the USB Ethernet function.
 * @note   USB side, task context. A no-op unless ops is the registered one, so a late stop does not
 *         drop the function registered after it. A transmit already in flight is not waited for.
 * @param  ops: Operations given to usb_eth_func_register().
 * @return None
 */
void usb_eth_func_unregister(const usb_eth_func_ops_t *ops);

/**
 * @brief  Register the callbacks of the network interface.
 * @note   Network side, task context, once the USB netif exists. One network interface at a time.
 * @param  cb: Callbacks, kept valid while registered, typically a static const.
 * @return RTK_SUCCESS, -RTK_ERR_BADARG for a NULL cb or received, -RTK_ERR_BUSY if another interface is registered.
 */
int usb_eth_netif_register(const usb_eth_netif_cb_t *cb);

/**
 * @brief  Unregister the callbacks of the network interface.
 * @note   Network side, task context. A no-op unless cb is the registered one.
 * @param  cb: Callbacks given to usb_eth_netif_register().
 * @return None
 */
void usb_eth_netif_unregister(const usb_eth_netif_cb_t *cb);

/**
 * @brief  Send one Ethernet frame through the registered USB function.
 * @note   Network side, task context.
 * @param  buf: Frame.
 * @param  len: Frame length in bytes.
 * @param  block: 1 to wait for the transfer to complete.
 * @return The transmit status, -RTK_ERR_IO if no USB function is registered.
 */
int usb_eth_transmit(const u8 *buf, u32 len, u8 block);

/**
 * @brief  Hand a received Ethernet frame to the network stack.
 * @note   USB side, from the RX callback of the class, task context. The frame is dropped while no
 *         network interface is registered.
 * @param  buf: Frame.
 * @param  len: Frame length in bytes.
 * @return None
 */
void usb_eth_receive(u8 *buf, u32 len);

/** @} End of USB_Common_Eth_Functions group */
/** @} End of USB_Common_Functions group */

/** @} End of USB_Common_API group */

#ifdef __cplusplus
}
#endif

#endif /* USB_ETH_ADAPTER_H */
