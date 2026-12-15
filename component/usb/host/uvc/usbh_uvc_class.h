/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_UVC_CLASS_H
#define USBH_UVC_CLASS_H

/* Includes ------------------------------------------------------------------*/

#include "usbh_uvc.h"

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

/** @addtogroup USB_Host_Variables USB Host Variables
 *  @{
 */
/** @defgroup Host_UVC_Class_Variables Host UVC Class Variables
 *  @brief Class driver instance registered with the host core by the UVC class.
 *  @{
 */

/** @brief The singleton UVC host handle, defined in usbh_uvc.c and shared by the UVC translation units. */
extern usbh_uvc_host_t uvc_host;

/** @} End of Host_UVC_Class_Variables group */
/** @} End of USB_Host_Variables group */

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 *  @{
 */
/** @defgroup Host_UVC_Class_Functions Host UVC Class Functions
 *  @brief Registration and teardown of the UVC host class driver, internal to the UVC class.
 *  @{
 */

/**
 * @brief  Register the UVC class driver with the host core.
 * @return RTK_SUCCESS on success, a RTK error code otherwise.
 */
int usbh_uvc_class_init(void);

/**
 * @brief  Unregister the UVC class driver from the host core.
 * @return Result of usbh_class_unregister(): on anything but RTK_SUCCESS nothing was released.
 */
int usbh_uvc_class_deinit(void);

/**
 * @brief  Halt the streaming channels and free the descriptor tree of the attached device.
 * @note   Only while no callback of the class can run: from detach(), or after
 *         usbh_uvc_class_deinit() returned RTK_SUCCESS.
 * @param  uvc: UVC host handle.
 * @return None
 */
void usbh_uvc_class_release_dev(usbh_uvc_host_t *uvc);

/**
 * @brief  Negotiate the parameters of a stream (Probe/Commit) and put it on its streaming alt.
 * @note   Task context, not the host task, with usbh_uvc_host_t::ctrl_lock held: the requests are waited for.
 * @param  stream: UVC streaming interface.
 * @return RTK_SUCCESS, -RTK_ERR_NOMEM if the URBs cannot be allocated, -RTK_ERR_IO otherwise.
 */
int usbh_uvc_class_set_param(usbh_uvc_stream_t *stream);

/**
 * @brief  Put a stopped stream back on its streaming alt and resume its data path.
 * @note   Task context, not the host task, with usbh_uvc_host_t::ctrl_lock held: the request is waited for.
 * @param  stream: UVC streaming interface.
 * @return RTK_SUCCESS, -RTK_ERR_NOMEM if the URBs cannot be allocated, -RTK_ERR_IO otherwise.
 */
int usbh_uvc_class_restart(usbh_uvc_stream_t *stream);

/**
 * @brief  Take a stopped stream down to alt 0 and close its streaming pipe.
 * @note   Task context, not the host task, with usbh_uvc_host_t::ctrl_lock held: the request is waited for.
 * @param  stream: UVC streaming interface.
 * @return None
 */
void usbh_uvc_class_reset_alt(usbh_uvc_stream_t *stream);

/**
 * @brief  Tell whether the device of the class is configured, Ref USB 2.0 9.1.1.5.
 * @note   True from setup() on, not only once the core marks the device ready: usbh_uvc_cb_t::setup runs
 *         inside setup(), and the application starts its requests from there.
 * @param  uvc: UVC host handle.
 * @return true if the device is configured, being set up or set up.
 */
bool usbh_uvc_class_dev_is_configured(const usbh_uvc_host_t *uvc);

/** @} End of Host_UVC_Class_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_UVC_CLASS_H */
