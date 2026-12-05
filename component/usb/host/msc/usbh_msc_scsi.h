/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_MSC_SCSI_H
#define USBH_MSC_SCSI_H

/* Includes ------------------------------------------------------------------*/

#include "usbh_msc.h"

#ifdef __cplusplus
extern "C" {
#endif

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
/** @defgroup Host_MSC_SCSI_Functions Host MSC SCSI Functions
 *  @brief SCSI commands issued over Bulk-Only Transport, internal to the MSC class.
 *  @{
 */

/**
 * @brief  Run the BOT command set up in the CBW: CBW, data and CSW, with the error recovery of BOT 6.7.2 / 5.3.4.
 * @note   Task context, the command owner: a READ/WRITE caller or the MSC worker, not the host task.
 *         The CBW fields but the signature, tag and LUN are set by the caller, hbot.pbuf holds the data.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return RTK_SUCCESS for a passed command, RTK_FAIL for a failed one, -RTK_ERR_TIMEOUT once end_ms is
 *         reached, -RTK_ERR_IO if the device left or the recovery failed.
 */
int usbh_msc_bot_cmd(usbh_msc_host_t *msc, u8 lun, u32 end_ms);

/**
 * @brief  Issue the TEST UNIT READY command.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return The @ref usbh_msc_bot_cmd() status.
 */
int usbh_msc_scsi_test_unit_ready(usbh_msc_host_t *msc, u8 lun, u32 end_ms);

/**
 * @brief  Issue the READ CAPACITY (10) command.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  capacity: Output, receives the block count and block size.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return The @ref usbh_msc_bot_cmd() status, -RTK_ERR_BADARG for an unusable block size.
 */
int usbh_msc_scsi_read_capacity(usbh_msc_host_t *msc, u8 lun, usbh_msc_scsi_capacity_t *capacity, u32 end_ms);

/**
 * @brief  Issue the INQUIRY command.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  inquiry: Output, receives the standard INQUIRY response.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return The @ref usbh_msc_bot_cmd() status.
 */
int usbh_msc_scsi_inquiry(usbh_msc_host_t *msc, u8 lun, usbh_msc_scsi_inquiry_t *inquiry, u32 end_ms);

/**
 * @brief  Issue the REQUEST SENSE command.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  sense_data: Output, receives the sense key, ASC and ASCQ.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return The @ref usbh_msc_bot_cmd() status.
 */
int usbh_msc_scsi_request_sense(usbh_msc_host_t *msc, u8 lun, usb_msc_scsi_sense_data_t *sense_data, u32 end_ms);

/**
 * @brief  Issue the WRITE (10) command.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  address: Start sector address.
 * @param  pbuf: Data to write.
 * @param  length: Number of sectors to write, at most one bounce buffer.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return The @ref usbh_msc_bot_cmd() status, -RTK_ERR_BADARG for a length the bounce buffer can not take.
 */
int usbh_msc_scsi_write(usbh_msc_host_t *msc, u8 lun, u32 address, const u8 *pbuf, u32 length, u32 end_ms);

/**
 * @brief  Issue the READ (10) command.
 * @param  msc: MSC host handle.
 * @param  lun: Logical Unit Number.
 * @param  address: Start sector address.
 * @param  pbuf: Buffer receiving the data read.
 * @param  length: Number of sectors to read, at most one bounce buffer.
 * @param  end_ms: OS time in ms the command is abandoned at.
 * @return The @ref usbh_msc_bot_cmd() status, RTK_FAIL for a short read as well, -RTK_ERR_BADARG for a length
 *         the bounce buffer can not take.
 */
int usbh_msc_scsi_read(usbh_msc_host_t *msc, u8 lun, u32 address, u8 *pbuf, u32 length, u32 end_ms);

/** @} End of Host_MSC_SCSI_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_MSC_SCSI_H */
