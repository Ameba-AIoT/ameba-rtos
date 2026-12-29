/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _AMEBA_BOOT_LZMA_H_
#define _AMEBA_BOOT_LZMA_H_

/* bootLzma_main_function(): the extracted image does not fit in the slot, nothing is written */
#define BOOTLZMA_TOO_BIG 2

void bootLzma_buffer_set(u8 *bd_ram_addr);
u8 bootLzma_main_function(u32 read_addr, u32 write_addr_st, u32 write_addr_end);
u8 bootLzma_try(u32 cnt_mask);
void bootLzma_try_clear(u32 cnt_mask);

#endif
