/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* The second flash: on SPIC_COMBO, driven by the DATA_FLASH_* functions. */
struct nor_flash_dev data_flash = {
	.para       = &data_flash_init_para,
	.rx_cmd     = DATA_FLASH_RxCmd,
	.set_status = DATA_FLASH_SetStatus,
	.init       = DATA_FLASH_Init,
};
