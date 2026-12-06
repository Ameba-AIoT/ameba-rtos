/*
 * Copyright (c) 2026, Realtek Semiconductor Corporation
 *
 * SPDX-License-Identifier: LicenseRef-Realtek-5-Clause
 */

#ifndef _MESH_SDK_H
#define _MESH_SDK_H

#ifdef __cplusplus
extern "C"  {
#endif      /* __cplusplus */

/* Add Includes here */
#include "platform_types.h"

/**
 * @addtogroup MESH_SDK
 * @{
 */

/**
 * @defgroup Mesh_SDK_Exported_Macros Exported Macros
 * @brief
 * @{
 */

/** @} */

/**
 * @defgroup Mesh_SDK_Exported_Functions Exported Functions
 * @brief
 * @{
 */

/**
  * @brief print the mesh version
  *        & check the compatibility between the sdk and lib
  * @return the compatibility
  * @retval 0: compatible
  * @retval >0: incompatible due to the lib is old
  * @retval <0: incompatible due to the sdk is old
  */
int mesh_sdk_version(void);
/** @} */
/** @} */

#ifdef  __cplusplus
}
#endif      /*  __cplusplus */

#endif /* _MESH_SDK_H */
