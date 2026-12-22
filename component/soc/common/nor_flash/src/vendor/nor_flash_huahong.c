/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * Hua Hong NOR flash devices (JEDEC manufacturer 0xB3).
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
 * PARAMETERS - Hua Hong
 *
 * Source: "HUAHONG_SpiNor_Checklist 20261130.xlsx", sheets "Flash list" (FL) and
 * "Status Register" (SR), drafted from BH25QH128U Serial V1.0. The checklist is an AI
 * first draft: its CMD compatibility is "to be verified" (FL!B45), the AVL level "to be
 * confirmed" (FL!B48) and the survey rows too, so treat the figures as unconfirmed by the
 * vendor.
 *
 * +------------+----------+----+-----+-----+-----+------+-----------------+
 * | CPN        | 9F ID    | fR | fC  | fC1 | fC2 | thr  | DC bit          |
 * +------------+----------+----+-----+-----+-----+------+-----------------+
 * | BH25QH128U | B3 40 18 | 50 | 104 | 104 | 133 | 104  | SR3 b0, 1-bit   |
 * +------------+----------+----+-----+-----+-----+------+-----------------+
 *   MHz throughout; fC1 = DC=0 ceiling for EBH/BBH, fC2 = DC=1 ceiling, thr = fC1. The DC
 *   bit is non-volatile; SR3 is read with 15H and written with 11H. fC2 133 holds for
 *   VCC 3.0-3.6V only (FL!A49); 104 is the 2.7-3.0V figure.
 *
 * STR dummy cycles (FL!B13..B17): FREAD 8, BBH DC=0 / 1 = 4 / 8, EBH DC=0 / 1 = 6 / 10.
 * These are the totals SPIC's RD_DUMMY_LENGTH counts (mode bits included), the ROM baseline
 * 4 / 6 at DC=0.
 * DTR (NOT used - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported on this chip", so .dtr
 *   stays zero). Vendor figures for reference (FL!B19..B27): fD 52, DTR dummy 0DH 6,
 *   BDH 6, EDH 8; DC does not change them.
 *
 * NO DC BIT IS SET, the same choice as nor_flash_xmc.c. No SoC runs a flash clock above
 * 104 MHz and 104 MHz is the DC=0 ceiling (FL!B10), so DC never has to be raised. The DC
 * position is recorded here for the day a clock above 104 MHz is introduced: SR3 bit0, the
 * mask { NOR_CR, BIT(0) }, dummy_hpm { NA, 8, 8, 8, 10 }, threshold 104 MHz.
 *
 * QE - SR2 bit1 (S9), written alone with 31H (SR!C15 "31H/01H", FL!B4 =
 * NOR_QE_SR2_BIT1_WR31). 31H does not touch SR1.
 *
 * ONE ENTRY ONLY, and it is also the vendor fallback: it matches the manufacturer byte
 * 0xB3 alone, so any other Hua Hong part is driven with the BH25QH128U figures (QE in
 * SR2, 104 MHz ceiling like every fallback entry). A part whose layout differs gets its
 * own entry ABOVE this one, with the longer ID, when its checklist exists.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain READ (03H),
 * which takes no dummy cycles; a non-zero value would be written into
 * FLASH_rd_dummy_cycle[Spic1IOBitMode], the fallback of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - Hua Hong
 *
 * Checklist figures (FL!B29..B32): tSHSL_R 20, tSHSL_W 50, tCSS 5, tCSH 5.
 * Deliberately NOT used: the entry keeps the common worst case that
 * flash_nor_get_cs_timing() reports for a part that states nothing, which is looser than
 * every figure above, so it is safe; the cost is only slightly longer CS setup / hold / high
 * time. Same choice as nor_flash_zbit.c: the table-driven change must not also change CS
 * registers.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - Hua Hong (SR!D19..K19, D15..K15)
 *   SR1 bit2..bit6 = BP0..BP4                -> bp_mask 0x7C
 *   SR1 bit7       = SRP0                    -> deliberately NOT in bp_mask
 *   SR2 bit0       = SRP1                    -> deliberately NOT in bp_mask
 *   SR2 bit6       = CMP                     -> cmp
 *   no WPS: no Individual Block Lock (SFDP bit is 0, FL!B46) -> wps NONE
 *   SR2 bit3..bit5 = LB1..LB3 are OTP lock bits and are never written.
 *
 * SRP0/SRP1 are excluded because 0b11 is PERMANENT LOCK - see the warning on
 * struct nor_bp_info. Used by nor_flash_unlock_all(), which no boot path calls.
 * -------------------------------------------------------------------------- */

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops huahong_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_huahong_devs[] = {
	/* BH25QH128U (B3 40 18) and the fallback for every other Hua Hong part. */
	{
		.name = "HuaHong",
		.id = NOR_ID(0xB3),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.ops = &huahong_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
		/* DTR not used - .dtr stays zero */
	},
};
