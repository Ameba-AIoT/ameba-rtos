/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usb_os.h"
#include "usb_cdc.h"
#include "usbh_rtl815x.h"

/* Private defines -----------------------------------------------------------*/

/* idVendor of the Realtek dongles */
#define USBH_RTL815X_VID                     0x0BDAU

/* Private types -------------------------------------------------------------*/

typedef struct {
	u16 pid;
	u16 cap;
} usbh_rtl815x_dongle_t;

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int usbh_rtl815x_set_crwecr(usb_host_t *host, u8 value, u8 *buf);

/* Private variables ---------------------------------------------------------*/

/* Vendor features by idProduct */
static const usbh_rtl815x_dongle_t usbh_rtl815x_dongles[] = {
	{0x8152U, USBH_RTL815X_CAP_FIFO_CTRL | USBH_RTL815X_CAP_MAC | USBH_RTL815X_CAP_LED},
	{0x8153U, USBH_RTL815X_CAP_RCR | USBH_RTL815X_CAP_MAC | USBH_RTL815X_CAP_LED},
	{0x8156U, USBH_RTL815X_CAP_RCR | USBH_RTL815X_CAP_MAC | USBH_RTL815X_CAP_LED},
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Write one byte of PLA_CRWECR
  * @param  host: Host handle
  * @param  value: USBH_RTL815X_CRWECR_CONFIG to unlock PLA_IDR, USBH_RTL815X_CRWECR_NORMAL to lock it
  * @param  buf: Scratch buffer, USBH_RTL815X_REG_DWORD_LEN bytes
  * @retval Status
  */
static int usbh_rtl815x_set_crwecr(usb_host_t *host, u8 value, u8 *buf)
{
	/* Only byte 0 is enabled: the rest of the dword, CONFIG1/CONFIG2 included, is left alone */
	usb_os_memset((void *)buf, 0, USBH_RTL815X_REG_DWORD_LEN);
	buf[0] = value;
	return usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_CRWECR, USBH_RTL815X_BYTE_EN_BYTE, buf);
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Get the vendor features of a device
  * @param  vid: idVendor
  * @param  pid: idProduct
  * @retval USBH_RTL815X_CAP_xxx bits, 0 if none
  */
u16 usbh_rtl815x_get_cap(u16 vid, u16 pid)
{
	u32 i;

	if (vid != USBH_RTL815X_VID) {
		return 0U;
	}

	for (i = 0U; i < (sizeof(usbh_rtl815x_dongles) / sizeof(usbh_rtl815x_dongles[0])); i++) {
		if (usbh_rtl815x_dongles[i].pid == pid) {
			return usbh_rtl815x_dongles[i].cap;
		}
	}

	return 0U;
}

/**
  * @brief  Read one dword PLA register, waited for
  * @param  host: Host handle
  * @param  reg: PLA register address, dword aligned
  * @param  buf: USBH_RTL815X_REG_DWORD_LEN bytes
  * @retval The usbh_ctrl_xfer() status
  */
int usbh_rtl815x_read_reg(usb_host_t *host, u16 reg, u8 *buf)
{
	usbh_setup_req_t setup;

	setup.req.bmRequestType = USBH_RTL815X_REQT_READ;
	setup.req.bRequest = USBH_RTL815X_REQ_GET_REGS;
	setup.req.wValue = reg;
	setup.req.wIndex = USBH_RTL815X_MCU_TYPE_PLA;
	setup.req.wLength = USBH_RTL815X_REG_DWORD_LEN;

	return usbh_ctrl_xfer(host, &setup, buf, NULL, 0U);
}

/**
  * @brief  Write the enabled bytes of one dword PLA register, waited for
  * @param  host: Host handle
  * @param  reg: PLA register address, dword aligned
  * @param  byte_en: USBH_RTL815X_BYTE_EN_xxx
  * @param  buf: USBH_RTL815X_REG_DWORD_LEN bytes
  * @retval The usbh_ctrl_xfer() status
  */
int usbh_rtl815x_write_reg(usb_host_t *host, u16 reg, u16 byte_en, u8 *buf)
{
	usbh_setup_req_t setup;

	setup.req.bmRequestType = USBH_RTL815X_REQT_WRITE;
	setup.req.bRequest = USBH_RTL815X_REQ_SET_REGS;
	setup.req.wValue = reg;
	setup.req.wIndex = USBH_RTL815X_MCU_TYPE_PLA | byte_en;
	setup.req.wLength = USBH_RTL815X_REG_DWORD_LEN;

	return usbh_ctrl_xfer(host, &setup, buf, NULL, 0U);
}

/**
  * @brief  Program the MAC address of the dongle, waited for
  * @param  host: Host handle
  * @param  mac: MAC address, USB_CDC_MAC_LEN bytes
  * @param  buf: Scratch buffer, USBH_RTL815X_REG_DWORD_LEN bytes
  * @retval RTK_SUCCESS, or the status of the first step that failed
  */
int usbh_rtl815x_set_mac(usb_host_t *host, const u8 *mac, u8 *buf)
{
	int lock_ret;
	int ret;

	ret = usbh_rtl815x_set_crwecr(host, USBH_RTL815X_CRWECR_CONFIG, buf);
	if (ret == RTK_SUCCESS) {
		usb_os_memcpy((void *)buf, (const void *)mac, USBH_RTL815X_REG_DWORD_LEN);
		ret = usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_IDR, USBH_RTL815X_BYTE_EN_DWORD, buf);
		if (ret == RTK_SUCCESS) {
			usb_os_memset((void *)buf, 0, USBH_RTL815X_REG_DWORD_LEN);
			buf[0] = mac[4];
			buf[1] = mac[5];
			ret = usbh_rtl815x_write_reg(host, USBH_RTL815X_PLA_IDR_HIGH, USBH_RTL815X_BYTE_EN_WORD, buf);
		}
	}

	/* Locked again whatever happened above */
	lock_ret = usbh_rtl815x_set_crwecr(host, USBH_RTL815X_CRWECR_NORMAL, buf);
	if (ret == RTK_SUCCESS) {
		ret = lock_ret;
	}

	return ret;
}
