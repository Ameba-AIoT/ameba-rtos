/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* The boot flash: the XIP flash on SPIC, driven by the ROM FLASH_* functions. */
struct nor_flash_dev xip_flash = {
	.para       = &flash_init_para,
	.rx_cmd     = FLASH_RxCmd,
	.set_status = FLASH_SetStatus,
	.init       = FLASH_Init,
};
