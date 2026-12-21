/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * ESMT / EON NOR flash devices (JEDEC manufacturer 0x1C).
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
 * PARAMETERS - ESMT
 *
 * Source: "ESMT_SpiNor_Checklist 20261124.xlsx", sheets "Flash list" (FL, one column per part:
 * B..K) and "Status Register" (SR). The checklist is a first draft: its CMD compatibility is "to be
 * verified" (FL!B57..K57), the AVL level "to be confirmed" and the survey rows too, so treat the
 * figures as unconfirmed by the vendor. No ESMT datasheet is available to this table.
 *
 * +-----------------+----------+-----+------+-----------------------------------------+
 * | CPN             | 9F ID    | fC1 | QE   | DC bit                                  |
 * +-----------------+----------+-----+------+-----------------------------------------+
 * | EN25QE16A       | 1C 41 15 |  66 | SR2  | SR3 bit7, 1-bit, DC=1 up to 104         |
 * | EN25QE32A       | 1C 41 16 |  66 | SR2  | SR3 bit7                                |
 * | EN25QH16B       | 1C 70 15 | 104 | none | none (single status register)           |
 * | EN25QH32B       | 1C 70 16 | 104 | none | none                                    |
 * | EN25QH64A       | 1C 70 17 | 104 | none | none (alignment-type dummy, not a DC)   |
 * | EN25QT64A       | 1C 40 17 | 166*| SR2  | SR3 bit1:0, 2-bit                       |
 * | EN25QT128A      | 1C 40 18 | 166*| SR2  | SR3 bit1:0, 2-bit                       |
 * | EN25QX64A       | 1C 71 16 | 133 | SR2  | none, dummy fixed                       |
 * | EN25QX128A      | 1C 71 18 | 133 | SR2  | none                                    |
 * | EN25QY256A      | 1C 73 19 | 104 | SR2  | SR3 bit2, 1-bit                         |
 * +-----------------+----------+-----+------+-----------------------------------------+
 *   MHz throughout; fC1 = the ceiling of EBH / BBH with the default dummy (FL!B10..K10). * the
 *   checklist qualifies 166 as "address alignment dependent" (FL!G10 / H10). QE is SR2 bit1, written
 *   alone with 31H (SR!C25..C35); the 1C 70 parts have no SR2 at all.
 *
 * STR dummy cycles with the default setting (FL!B15..K20): FREAD 8, BBH 4, EBH 6. The exceptions are
 * EN25QY256A, whose BBH is 8 (FL!K16), and EN25QH64A, whose EBH is 6 by default but adjustable 2..5
 * by address alignment, not by a speed DC.
 * DTR: not used - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported on this chip", so .dtr stays
 *   zero. The EN25QT / QX / QY parts do support it, see FL!B25..K39.
 *
 * WHY THERE ARE FOUR ENTRIES. The legacy driver had two rows for 0x1C, {0x701C, mask 0xFFFF ->
 * FlashClass4, no QE bit} for EN25QHxxx only and {0x1C -> FlashClass2, QE in SR2 bit1 written with
 * 31H} for every other part. The new table once collapsed both into "no QE", so the QE of EN25QE /
 * QT / QX / QY was never set and they ran on 1IO / 2IO. The second ID byte is the family, so the most
 * specific entries come first and the 1C fallback restores the FlashClass2 behaviour:
 *   1C 41  EN25QE16A / QE32A: the default dummy only reaches 66 MHz, so the DC bit (SR3 bit7, read
 *          15H / write 11H, SR!L39) is set above 66 MHz. DC=1 takes BBH 8 / EBH 10 up to 104 MHz
 *          (FL!B11, B17, B21).
 *   1C 73  EN25QY256A: BBH 8 dummy by default. Its DC bit (SR3 bit2) is not set: the default
 *          already reaches 104 MHz (FL!K10), the ceiling of every SoC. 4-byte addressing is never
 *          touched here.
 *   1C 70  EN25QH16B / QH32B / QH64A: single status register, no QE bit, quad works out of reset.
 *          Writing SR1 bit6 on these parts could hit a reserved or OTP bit, hence an explicit "no
 *          QE" strategy rather than reusing the MXIC one.
 *   1C     every other part (EN25QT 1C 40, EN25QX 1C 71, EON): QE in SR2 bit1 with 31H. Their
 *          default dummy reaches at least 133 MHz (FL!G10..J10), so no DC bit; the EN25QT 2-bit DC
 *          (SR3 bit1:0) is recorded here for the day a clock above 104 MHz is introduced.
 * The fallback is capped at 104 MHz like every fallback entry. A part whose layout differs gets its
 * own entry ABOVE the 1C one, with the longer ID.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain READ (03H), which
 * takes no dummy cycles; a non-zero value would be written into FLASH_rd_dummy_cycle[Spic1IOBitMode],
 * the fallback of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - ESMT
 *
 * Checklist figures (FL!B41..K44): tSHSL_R 7..40, tSHSL_W 30..40, tCSS 5 (10 on EN25QE16A / QE32A),
 * tCSH 5 (10 on EN25QE16A / QE32A). Deliberately NOT used: the entries keep the common worst case that
 * nor_flash_get_cs_timing() reports for a part that states nothing, which is 10 / 10 / 60 ns
 * (tCSS / tCHSH / tSHSL) and covers every figure above, so it is safe; the cost is only slightly longer
 * CS setup / hold / high time. Same choice as nor_flash_zbit.c: the table-driven change must not also
 * change CS registers.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - ESMT
 *
 * .bp is deliberately left unset, so nor_flash_unlock_all() reports "protection layout unknown" and
 * refuses rather than guessing. SR1 bit7 down to bit2 differ by family (SR!D11..K21): EN25QE / QH16B /
 * QH32B / QX have SRP, 4KBL, TB, BP2..0; EN25QT has SRP0, SEC, TB, BP2..0; EN25QH64A has SRP, EBL,
 * BP3..0; EN25QY256A has SRP, TB, BP3..0. A mask that is too wide reaches SRP and clearing that
 * silently changes a configured protection mode. The CMP bit is SR2 bit6 where there is an SR2. No part
 * has Individual Block Lock.
 * -------------------------------------------------------------------------- */

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops esmt_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_esmt_devs[] = {
	/* EN25QE16A / QE32A (1C 41 15 / 16). */
	{
		.name = "ESMT EN25QE",
		.id = NOR_ID(0x1C, 0x41),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(7) },
		.ops = &esmt_ops,
		.str = {
			.clk_threshold_hz = 66 * MHZ_TICK_CNT,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
	},

	/* EN25QY256A (1C 73 19). */
	{
		.name = "ESMT EN25QY",
		.id = NOR_ID(0x1C, 0x73),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.ops = &esmt_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 8, 8, 6 },
		},
	},

	/* EN25QH16B / QH32B / QH64A (1C 70 xx). */
	{
		.name = "ESMT EN25QH",
		.id = NOR_ID(0x1C, 0x70),
		.qe = NOR_QE_NONE,
		.ops = &esmt_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},

	/* Every other 0x1C part: EN25QT (1C 40), EN25QX (1C 71) and EON. */
	{
		.name = "ESMT/EON",
		.id = NOR_ID(0x1C),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.ops = &esmt_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},
};
