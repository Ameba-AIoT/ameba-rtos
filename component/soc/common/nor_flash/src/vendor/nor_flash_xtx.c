/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * XTX NOR flash devices.
 *
 * TABLE ORDERING RULES - read before adding an entry:
 *   1. Entries are matched by VARIABLE-LENGTH PREFIX, top to bottom within
 *      this file, and the FIRST MATCH WINS.
 *   2. A MORE SPECIFIC entry (longer ID) MUST come BEFORE a shorter one
 *      sharing the same prefix.
 *   3. All entries sharing an ID prefix MUST live in THIS file. Ordering
 *      across .c files is decided by link order and is NOT guaranteed.
 *   4. ID bytes are in the order the flash returns them for cmd 0x9F.
 * ========================================================================== */

/* ----------------------------------------------------------------------------
 * DUMMY-CYCLE / HPM PARAMETERS - XTX
 *
 * NO VENDOR DATA, so every entry below carries only the FALLBACK profile (STR):
 *   dummy_def = { NA, 8, 4, 8, 6 }  the ROM baseline FLASH_DM_CYCLE 2O/2IO/4O/4IO
 *                                   (ameba_spic.h), so read timing is unchanged
 *   clk_max   = 104 MHz             an assumption, NOT a datasheet figure: every new
 *                                   strategy SoC defaults to <= 104 MHz. It makes the
 *                                   entry valid and lets nor_flash_check_clk() refuse
 *                                   a higher clock instead of running a part of
 *                                   unknown ceiling with the default dummy count.
 * dc_bit, threshold and dummy_hpm stay unset, so no CR bit is ever written. .dtr is
 * unset too.
 *
 * CONSEQUENCE of the fallback: the clock is capped at 104 MHz by
 * nor_flash_check_clk(). Below that the ROM baseline dummy count is right for a
 * part whose DC=0 ceiling is not lower; a part that cannot take 6 dummy clocks at
 * 104 MHz fails 4IO calibration and the read-mode switch drops to 4O/2IO - the
 * board still boots, it just reads slower. Nothing is mis-programmed.
 *
 * TO ADD DC SUPPORT for a part here, take all three from the SAME datasheet
 * row / bench measurement and add a .dc initializer to its entry:
 *   dc_bit                 register and mask of the DC bit, e.g.
 *                          { NOR_CR, BIT(1) }. Lives on the descriptor, not on
 *                          .str/.dtr - one bit selects the profile for both.
 *   str.clk_threshold_hz   SPIC clock above which HPM becomes necessary
 *   str.clk_max_hz         part ceiling in STR; 0 when unmeasured
 *   str.dummy_def.rd_*     power-on default profile, per read mode
 *   str.dummy_hpm.rd_*     High Performance Mode profile (DC bit set). Spell
 *                          out every mode; NOR_DUMMY_NA marks one that was not
 *                          characterised and keeps the ROM baseline
 *   dtr.*                  OPTIONAL, same shape, only for a part driven in a
 *                          DTR (4D/8D) mode. DTR needs roughly twice the STR
 *                          count, so the two must never be copied from each
 *                          other. Leave the whole struct zero if uncharacterised.
 * See nor_flash_puya.c for a worked example. Do NOT copy PUYA's numbers - the
 * threshold, the dummy count and the bit position are all part-specific.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - XTX
 *
 * No vendor AC-characteristics data is available for these parts, so no entry
 * sets .cs on its entries. flash_nor_get_cs_timing() then reports the
 * common worst case 10/5/60 ns (tCSS/tCHSH/tSHSL).
 *
 * TO ADD ONE, take the values from the datasheet's AC characteristics in
 * NANOSECONDS - not cycles, since only the SOC layer knows the SPIC clock - and
 * set .cs on the affected entry:
 *   setup_ns    tSLCH / tCSS   CS low to first SCLK edge
 *   hold_ns     tCHSH          last SCLK edge to CS high
 *   cs_high_ns  tSHSL / tCSH   CS high between two commands
 * Leave a field 0 to mean "not stated": the common worst case is reported for it.
 * nor_flash_puya.c and nor_flash_gd.c both have worked examples.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * Operations - XTX
 *
 * Every entry below points at this one struct even though all its members are
 * NULL, so the hook-up exists the moment a member is needed: filling in e.g.
 * a hook becomes a one-line edit here instead of also touching each entry.
 *
 * A NULL member means "nothing device-specific" and the caller falls back to
 * its own default - see struct nor_ops in nor_flash.h. CS timing and the dummy
 * cycle profiles are plain table data on each entry, not ops members.
 * -------------------------------------------------------------------------- */
static const struct nor_ops xtx_ops = {
	.init      = NULL,   /* ROM template already covers every opcode */
	.late_init = NULL,   /* no private device state to establish */
	.post_quad = NULL,   /* QE write disturbs nothing on this part */
};
/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - XTX
 *
 * .bp is deliberately left unset, so nor_flash_unlock_all() reports
 * "protection layout unknown" and refuses rather than guessing.
 *
 * Guessing is not acceptable here. The two masks available in-tree disagree:
 * the SDK's own flash_write_protect() uses 0x1C (BP0..BP2, SR1 bits 2-4), while
 * PUYA's vendor checklist documents BP0..BP4 = 0x7C (bits 2-6). A mask that is
 * too narrow leaves the part protected - caught by unlock_all's read-back, so it
 * fails loudly - but one that is too wide reaches SR1 bit7 SRP0, and clearing
 * that silently changes a configured status-register protection mode.
 *
 * The legacy sta_mask column in ameba_flashcfg.c is NOT a usable source: its low
 * byte is 0xFC for every device, which includes SRP0, because it described "bits
 * to compare and rewrite" rather than "bits that are block protection".
 *
 * TO ENABLE unlock_all FOR A PART HERE, get its SR1/SR2 bit map from the
 * datasheet and set .bp on the entry:
 *   bp_mask   the BP bits in SR1, EXCLUDING bit7 SRP0
 *   cmp       the complement bit, usually SR2 bit6; NOR_SR_NONE if absent
 *   wps       per-block-protect select, usually in CR; NOR_SR_NONE if absent
 * See nor_flash_puya.c, whose values come from a vendor-supplied bit map.
 * -------------------------------------------------------------------------- */

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_xtx_devs[] = {
	/* Both legacy FlashClass1. 0x0B and 0x0E are two XTX manufacturer IDs
	 * (the latter used by FT-branded parts), not a prefix pair. */
	{
		.name = "XTX",
		.id = NOR_ID(0x0B),
		.qe = NOR_QE_SR2_BIT1,
		.ops = &xtx_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},
	{
		.name = "XTX(FT)",
		.id = NOR_ID(0x0E),
		.qe = NOR_QE_SR2_BIT1,
		.ops = &xtx_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},
};
