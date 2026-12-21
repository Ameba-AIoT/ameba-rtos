/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"
#include "ameba_flashcfg.h"

/* The flash_nor_*() entry points ameba_flashclk.c calls, bound to the boot flash. */

void flash_nor_get_vendor(void)
{
	nor_flash_get_vendor(&xip_flash);
}

void flash_nor_set_qe_register(void)
{
	nor_flash_set_qe(&xip_flash, flash_get_readmode(Flash_ReadMode));
}

SRAMDRAM_ONLY_TEXT_SECTION
void flash_nor_get_cs_timing(u32 *tcss_ns, u32 *tchsh_ns, u32 *tshsl_ns)
{
	nor_flash_get_cs_timing(&xip_flash, tcss_ns, tchsh_ns, tshsl_ns);
}

int flash_nor_check_clk(u32 flash_clk)
{
	return nor_flash_check_clk(&xip_flash, flash_clk);
}

SRAMDRAM_ONLY_TEXT_SECTION
int flash_nor_set_dc(u32 flash_clk)
{
	return nor_flash_set_dc(&xip_flash, flash_clk);
}

SRAMDRAM_ONLY_TEXT_SECTION
void flash_nor_set_hpm_mode(u32 spic_mode, u32 flash_clk)
{
	UNUSED(spic_mode);
	UNUSED(flash_clk);

	/* Loads the dummy cycles of the profile the device is in (DC bit read once by
	 * flash_nor_get_vendor()); no register access. The DC bit is changed later,
	 * by flash_nor_set_dc(), once the target clock is known.
	 * A failure is not fatal and is the NORMAL case for a part with no measured
	 * timing: SPIC keeps the ROM template's dummy counts and the read-mode
	 * switch still verifies real data before committing. */
	nor_flash_set_default_dummy(&xip_flash);
}

/* The AVL-entry accessor the legacy header exports.
 *
 * Returns NULL always. The return type is a FlashInfo_TypeDef * from the
 * FlashClass world, which this driver deliberately does not populate: an entry
 * here is a struct nor_flash_desc, and there is no meaningful projection of one
 * onto the other (no flash_class, no sta_mask - those concepts are what the
 * strategy table replaced).
 *
 * Kept only so ameba_nor_flash.h needs no change. No in-tree caller uses the
 * result - verified by grep across the SDK - and a caller that needs the matched
 * device should use nor_flash_cur_dev(), which returns the real thing.
 */
const FlashInfo_TypeDef *flash_nor_get_chip_info(void)
{
	return NULL;
}

