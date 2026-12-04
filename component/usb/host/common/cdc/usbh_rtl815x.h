/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_RTL815X_H
#define USBH_RTL815X_H

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup USB_Host_API USB Host API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Host_Constants USB Host Constants
 * @{
 */
/** @defgroup Host_RTL815X_Constants Host RTL815X Constants
 *  @brief Vendor register access of the Realtek RTL8152/RTL8153/RTL8156 USB Ethernet chips, shared by
 *         the USBH CDC ECM and CDC NCM classes. Names and values follow the Realtek r8152 driver v2.22.1
 *         (r8152.c), the vendor driver of these chips.
 *  @{
 */

/* Vendor register access request (Ref r8152 get_registers()/set_registers()): wValue = register
 * address, wLength = register bytes. wIndex = MCU type for a dword read (ocp_read_dword()),
 * MCU type | byte enable for a write (generic_ocp_write()) */
#define USBH_RTL815X_REQT_READ               (USB_D2H | USB_REQ_TYPE_VENDOR | USB_REQ_RECIPIENT_DEVICE) /**< bmRequestType of a register read */
#define USBH_RTL815X_REQT_WRITE              (USB_H2D | USB_REQ_TYPE_VENDOR | USB_REQ_RECIPIENT_DEVICE) /**< bmRequestType of a register write */
#define USBH_RTL815X_REQ_GET_REGS            0x05U   /**< bRequest of a register read */
#define USBH_RTL815X_REQ_SET_REGS            0x05U   /**< bRequest of a register write */
#define USBH_RTL815X_REG_DWORD_LEN           4U      /**< wLength of one register dword access */

/* MCU type, high byte of wIndex */
#define USBH_RTL815X_MCU_TYPE_PLA            0x0100U /**< PLA (MAC) register space */
#define USBH_RTL815X_MCU_TYPE_USB            0x0000U /**< USB register space */

/* Byte enable of a write, low byte of wIndex: one bit per byte of the addressed dword, the low
 * nibble for the first dword and the high nibble for the last one of the access */
#define USBH_RTL815X_BYTE_EN_DWORD           0xFFU   /**< All 4 bytes */
#define USBH_RTL815X_BYTE_EN_WORD            0x33U   /**< Bytes 0..1 */
#define USBH_RTL815X_BYTE_EN_BYTE            0x11U   /**< Byte 0 */

/* PLA registers */
#define USBH_RTL815X_PLA_IDR                 0xC000U /**< MAC address, 6 bytes */
#define USBH_RTL815X_PLA_IDR_HIGH            (USBH_RTL815X_PLA_IDR + USBH_RTL815X_REG_DWORD_LEN) /**< MAC address bytes 4..5 */
#define USBH_RTL815X_PLA_RCR                 0xC010U /**< Receive configuration */
#define USBH_RTL815X_PLA_RXFIFO_CTRL1        0xC0A4U /**< RX FIFO threshold 2 */
#define USBH_RTL815X_PLA_RXFIFO_CTRL2        0xC0A8U /**< RX FIFO threshold 3 */
#define USBH_RTL815X_PLA_LEDSEL              0xDD90U /**< LED selection */
#define USBH_RTL815X_PLA_CRWECR              0xE81CU /**< Configuration register write enable, guards PLA_IDR */

/* PLA_RCR */
#define USBH_RTL815X_RCR_AAP                 0x00000001U /**< Accept all physical (unicast to any MAC) */
#define USBH_RTL815X_RCR_APM                 0x00000002U /**< Accept physical match (unicast to own MAC) */
#define USBH_RTL815X_RCR_AM                  0x00000004U /**< Accept multicast */
#define USBH_RTL815X_RCR_AB                  0x00000008U /**< Accept broadcast */
#define USBH_RTL815X_RCR_ACPT_ALL            (USBH_RTL815X_RCR_AAP | USBH_RTL815X_RCR_APM | USBH_RTL815X_RCR_AM | USBH_RTL815X_RCR_AB) /**< Accept all */

/* PLA_RXFIFO_CTRL1 */
#define USBH_RTL815X_RXFIFO_THR2_FULL        0x00000060U /**< RX FIFO threshold 2 at Full/Low Speed */
#define USBH_RTL815X_RXFIFO_THR2_HIGH        0x00000038U /**< RX FIFO threshold 2 at High Speed */

/* PLA_RXFIFO_CTRL2 */
#define USBH_RTL815X_RXFIFO_THR3_FULL        0x00000078U /**< RX FIFO threshold 3 at Full/Low Speed */
#define USBH_RTL815X_RXFIFO_THR3_HIGH        0x00000048U /**< RX FIFO threshold 3 at High Speed */

/* PLA_CRWECR, r8152 CRWECR_NORAML/CRWECR_CONFIG */
#define USBH_RTL815X_CRWECR_NORMAL           0x00U   /**< Configuration registers locked */
#define USBH_RTL815X_CRWECR_CONFIG           0xC0U   /**< Configuration registers writable */

/* Vendor features of a Realtek dongle, see usbh_rtl815x_get_cap() */
#define USBH_RTL815X_CAP_RCR                 BIT0    /**< PLA_RCR receive filter */
#define USBH_RTL815X_CAP_FIFO_CTRL           BIT1    /**< PLA_RXFIFO_CTRL1/2 RX FIFO thresholds */
#define USBH_RTL815X_CAP_MAC                 BIT2    /**< Writable PLA_IDR MAC address */
#define USBH_RTL815X_CAP_LED                 BIT3    /**< PLA_LEDSEL LED selection */

/** @} End of Host_RTL815X_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 *  @{
 */
/** @defgroup Host_RTL815X_Functions Host RTL815X Functions
 *  @brief Vendor requests of the Realtek USB Ethernet dongles, used by the USBH CDC ECM and CDC NCM classes.
 *  @{
 */

/**
 * @brief  Get the vendor features of a device.
 * @param[in] vid: idVendor.
 * @param[in] pid: idProduct.
 * @return USBH_RTL815X_CAP_xxx bits, 0 for a device of another vendor or an unknown Realtek dongle.
 */
u16 usbh_rtl815x_get_cap(u16 vid, u16 pid);

/**
 * @brief  Read one dword PLA register, Ref r8152 get_registers().
 * @note   Blocking: task context, the host task included (EP0 runs inline), see @ref usbh_ctrl_xfer().
 * @param[in]  host: Host handle.
 * @param[in]  reg: PLA register address, dword aligned.
 * @param[out] buf: DMA aligned, USBH_RTL815X_REG_DWORD_LEN bytes, the register value in little endian.
 * @return The @ref usbh_ctrl_xfer() status.
 */
int usbh_rtl815x_read_reg(usb_host_t *host, u16 reg, u8 *buf);

/**
 * @brief  Write the enabled bytes of one dword PLA register, Ref r8152 set_registers().
 * @note   Blocking: task context, the host task included (EP0 runs inline), see @ref usbh_ctrl_xfer().
 * @param[in] host: Host handle.
 * @param[in] reg: PLA register address, dword aligned.
 * @param[in] byte_en: USBH_RTL815X_BYTE_EN_xxx, the bytes of buf actually written.
 * @param[in] buf: DMA aligned, USBH_RTL815X_REG_DWORD_LEN bytes.
 * @return The @ref usbh_ctrl_xfer() status.
 */
int usbh_rtl815x_write_reg(usb_host_t *host, u16 reg, u16 byte_en, u8 *buf);

/**
 * @brief  Program the MAC address of the dongle, Ref r8152 __rtl8152_set_mac_address().
 * @details PLA_IDR is unlocked through PLA_CRWECR, written in two parts and locked again; a failed step still
 *          locks it again. The dongle then filters RX on this MAC.
 * @note   Blocking: task context, the host task included (EP0 runs inline), see @ref usbh_ctrl_xfer().
 * @param[in] host: Host handle.
 * @param[in] mac: MAC address, USB_CDC_MAC_LEN bytes.
 * @param[in] buf: DMA aligned scratch buffer, USBH_RTL815X_REG_DWORD_LEN bytes.
 * @return RTK_SUCCESS, or the status of the first step that failed.
 */
int usbh_rtl815x_set_mac(usb_host_t *host, const u8 *mac, u8 *buf);

/** @} End of Host_RTL815X_Functions group */
/** @} End of USB_Host_Functions group */
/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_RTL815X_H */
