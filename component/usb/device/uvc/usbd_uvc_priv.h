/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBD_UVC_PRIV_H
#define USBD_UVC_PRIV_H

/* Includes ------------------------------------------------------------------*/

#include "usbd_uvc.h"

#ifdef __cplusplus
extern "C" {
#endif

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
/** @defgroup Device_UVC_Priv_Functions Device UVC Private Functions
 *  @brief Functions shared between the UVC class driver and its event handlers.
 *  @{
 */

/**
	* @brief  Dispatch a UVC event (SETUP / DATA / STREAMON / STREAMOFF) to the event handlers.
	* @param[in]  dev        UVC device context.
	* @param[in]  uvc_event  Event container (type + setup request or data payload).
	*/
void usbd_uvc_events_process(usbd_uvc_dev_t *dev, usbd_uvc_req_data_t *uvc_event);

/**
	* @brief  Initialize UVC processing-unit and extension-unit control parameters.
	* @retval RTK_SUCCESS on success.
	*/
int usbd_uvc_parameter_init(void);

/**
	* @brief  Build the configuration descriptor from usbd_uvc_desc with only the given formats.
	* @note   Called in ISR context from get_desc(); writes only into buf.
	* @param[out] buf       Destination buffer.
	* @param[in]  buf_len   Capacity of buf.
	* @param[in]  formats   Formats in bFormatIndex order, see usbd_uvc_config_t.
	* @param[in]  nformats  Number of entries in formats.
	* @retval Descriptor length, or 0 if a format is unknown or buf is too small.
	*/
u16 usbd_uvc_desc_build(u8 *buf, u16 buf_len, const usbd_uvc_format_info_t *formats, u32 nformats);

/**
	* @brief  Frame size in bytes for a format and resolution, as reported in dwMaxVideoFrameSize.
	* @param[in]  fcc     Format fcc, USBD_UVC_FORMAT_TYPE_*.
	* @param[in]  width   Frame width.
	* @param[in]  height  Frame height.
	* @retval Frame size in bytes.
	*/
u32 usbd_uvc_desc_frame_size(u32 fcc, u32 width, u32 height);

/** @} End of Device_UVC_Priv_Functions group */
/** @} End of USB_Device_Functions group */

/** @} End of USB_Device_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBD_UVC_PRIV_H */
