/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usb_os.h"
#include "usb_eth_adapter.h"

/* Private defines -----------------------------------------------------------*/

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

/* Written under the USB critical section, read once into a local by the frame paths, which run on any core */
static const usb_eth_func_ops_t *volatile usb_eth_func_ops = NULL;
static const usb_eth_netif_cb_t *volatile usb_eth_netif_cb = NULL;

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Register the operations of the USB Ethernet function, see the header
  * @param  ops: Operations
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG for a NULL ops or transmit, -RTK_ERR_BUSY if another function is registered
  */
int usb_eth_func_register(const usb_eth_func_ops_t *ops)
{
	int ret = RTK_SUCCESS;

	if ((ops == NULL) || (ops->transmit == NULL)) {
		return -RTK_ERR_BADARG;
	}

	usb_os_enter_critical();
	if ((usb_eth_func_ops != NULL) && (usb_eth_func_ops != ops)) {
		ret = -RTK_ERR_BUSY;
	} else {
		usb_eth_func_ops = ops;
	}
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Unregister the operations of the USB Ethernet function, see the header
  * @param  ops: Operations given to usb_eth_func_register()
  * @retval None
  */
void usb_eth_func_unregister(const usb_eth_func_ops_t *ops)
{
	usb_os_enter_critical();
	if (usb_eth_func_ops == ops) {
		usb_eth_func_ops = NULL;
	}
	usb_os_exit_critical();
}

/**
  * @brief  Register the callbacks of the network interface, see the header
  * @param  cb: Callbacks
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG for a NULL cb or received, -RTK_ERR_BUSY if another interface is registered
  */
int usb_eth_netif_register(const usb_eth_netif_cb_t *cb)
{
	int ret = RTK_SUCCESS;

	if ((cb == NULL) || (cb->received == NULL)) {
		return -RTK_ERR_BADARG;
	}

	usb_os_enter_critical();
	if ((usb_eth_netif_cb != NULL) && (usb_eth_netif_cb != cb)) {
		ret = -RTK_ERR_BUSY;
	} else {
		usb_eth_netif_cb = cb;
	}
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Unregister the callbacks of the network interface, see the header
  * @param  cb: Callbacks given to usb_eth_netif_register()
  * @retval None
  */
void usb_eth_netif_unregister(const usb_eth_netif_cb_t *cb)
{
	usb_os_enter_critical();
	if (usb_eth_netif_cb == cb) {
		usb_eth_netif_cb = NULL;
	}
	usb_os_exit_critical();
}

/**
  * @brief  Send one Ethernet frame through the registered USB function, see the header
  * @param  buf: Frame
  * @param  len: Frame length in bytes
  * @param  block: 1 to wait for the transfer to complete
  * @retval The transmit status, -RTK_ERR_IO if no USB function is registered
  */
int usb_eth_transmit(const u8 *buf, u32 len, u8 block)
{
	/* Read once: an unregister on another core may clear it */
	const usb_eth_func_ops_t *ops = usb_eth_func_ops;

	if (ops == NULL) {
		return -RTK_ERR_IO;
	}

	return ops->transmit(buf, len, block);
}

/**
  * @brief  Hand a received Ethernet frame to the network stack, see the header
  * @param  buf: Frame
  * @param  len: Frame length in bytes
  * @retval None
  */
void usb_eth_receive(u8 *buf, u32 len)
{
	/* Read once: an unregister on another core may clear it */
	const usb_eth_netif_cb_t *cb = usb_eth_netif_cb;

	if ((cb != NULL) && (buf != NULL) && (len != 0U)) {
		cb->received(buf, len);
	}
}
