/**
 * *****************************************************************************
 * @file    ssl_rom_to_ram_map.c
 * @author  
 * @version V1.0.0
 * @date    2023-09-06
 * @brief   rom mbedtls will use ssl_function_map structure function pointer to map calloc/free
 * *****************************************************************************
 * @attention
 * 
 * This module is a confidential and proprietary property of RealTek and
 * possession or use of this module requires written permission of RealTek.
 * 
 * Copyright(c) 2023, Realtek Semiconductor Corporation. All rights reserved.
 * *****************************************************************************
 */

#include <section_config.h>
#include "ssl_rom_to_ram_map.h"
#include "memproc.h"

/* only compile it in rom */
#ifdef CONFIG_BUILD_ROM
HAL_ROM_BSS_SECTION
ssl_rom_to_ram_map_t ssl_function_map;
#else
ssl_rom_to_ram_map_t ssl_function_map;
#endif

void mbedtls_platform_zeroize(void *buf, size_t len)
{
    _memset(buf, 0, len);
}



