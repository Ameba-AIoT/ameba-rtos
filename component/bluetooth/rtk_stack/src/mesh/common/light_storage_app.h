/*
 * Copyright (c) 2026, Realtek Semiconductor Corporation
 *
 * SPDX-License-Identifier: LicenseRef-Realtek-5-Clause
 */

#ifndef _LIGHT_STORAGE_APP_H_
#define _LIGHT_STORAGE_APP_H_

#include "platform_types.h"

BEGIN_DECLS

/**
 * @addtogroup LIGHT_STORAGE_APP
 * @{
 */

/**
 * @defgroup Light_Storage_Exported_Functions Light Storage Exported Functions
 * @brief
 * @{
 */

/**
 * @brief restore light data from flash
 * @retval TRUE: restore success
 * @retval FALSE: restore fail
 */
bool light_flash_restore(void);

/**
 * @brief store light data to flash
 * @retval TRUE: store success
 * @retval FALSE: store fail
 */
bool light_state_store(void);

/**
 * @brief store user data to flash
 * @retval TRUE: store success
 * @retval FALSE: store fail
 */
bool light_user_data_store(void);
/** @} */
/** @} */

END_DECLS

#endif /** _LIGHT_STORAGE_APP_H_ */


