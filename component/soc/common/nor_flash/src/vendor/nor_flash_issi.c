/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * ISSI NOR flash devices (JEDEC manufacturer 0x9D).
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
 * PARAMETERS - ISSI
 *
 * Source: "ISSI_SpiNor_Checklist 20261120.xlsx", sheets "Flash list" (FL, one column per part:
 * B..E) and "Status Register" (SR), plus the IS25LP(WP)256D datasheet (Table 6.11, Rev A15). The
 * checklist's CMD compatibility is "to be verified" (FL!B45..E45) and the survey rows are "to be
 * confirmed". IS25LP256D was run on a board: QE, 4IO at 100 MHz and the AVL basic tests passed.
 *
 * +-------------+----------+----+-----+-----+--------------------------------------+
 * | CPN         | 9F ID    | fR | fC  | fC1 | dummy                                |
 * +-------------+----------+----+-----+-----+--------------------------------------+
 * | IS25LP064D  | 9D 60 17 | 80 | 166 |  90 | Read Register P[6:3], RDRP / SRPV    |
 * | IS25WP064D  | 9D 70 17 | 80 | 133 |  81 | P[6:3]                               |
 * | IS25LP128   | 9D 60 18 | 50 | 133 | 104 | fixed by the default, no RDRP        |
 * | IS25LP256D  | 9D 60 19 | 80 | 166 |  81 | P[6:3]                               |
 * +-------------+----------+----+-----+-----+--------------------------------------+
 *   MHz throughout (FL!B8..E10); fC1 = the ceiling of EBH / BBH with the default dummy.
 *
 * STR dummy cycles with the default setting (FL!B13..E16): FREAD 8, BBH 4, EBH 6. The higher
 * setting, reached through P[6:3], needs BBH 9 / 7 / 8 / 9 and EBH 13 / 11 / 8 / 14 for 166 / 133
 * MHz (FL!B15..E17); the table does not use it, see below.
 * DTR: not used - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported on this chip", so .dtr stays
 *   zero. The parts do support it, see FL!B19..E27.
 *
 * NO DC BIT. ISSI has no DC bit in a status or configuration register and no SR2 or SR3 (SR!B19..B23).
 * The read dummy count is P[6:3] of the Read Register, read with RDRP (61H, volatile copy) and written
 * with SRPV (63H, which needs WREN, sent by FLASH_SetStatus()). The default (P[6:3] = 0) only reaches
 * 81 MHz for EBH on IS25LP256D (Table 6.11 of its datasheet; the checklist gives 90 MHz for IS25LP064D,
 * FL!B10, which was not checked against its datasheet), so the hook below raises it to P[6:3] = 8, which
 * takes EBH to 104 MHz and BBH to 156 MHz on IS25LP256D, at the price of 8 dummy for both. A board
 * may already come with P[6:3] = 8 in the non-volatile copy, as the IS25LP256D tested here did: RDRP
 * then reads back 0x40, the write is skipped and only the SPIC side is set to 8.
 * Volatile only: the non-volatile copy (65H) is never written, and the volatile copy reloads from it
 * at power-up. The SPIC dummy and the flash P[6:3] have to match, or the read shifts.
 *
 * QE - SR1 bit6 (SR!E27), non-volatile, written with the single-byte 01H (IS25LP256D datasheet Table 6.1:
 * SR1 = SRWD, QE, BP3..BP0, WEL, WIP). There is no SR2: 35H is Enter QPI on these parts, so it must never
 * be sent as a status read.
 *
 * ONE ENTRY covers the whole vendor, keyed on 0x9D. The hook picks the action by ID byte 2 (capacity):
 *   0x17 / 0x19  IS25LP/WP064D, IS25LP/WP256D: set P[6:3] = 8, as above.
 *   0x18         IS25LP128: nothing. Its default already reaches 104 MHz (FL!D10), its Read Register
 *                has driver strength in P[7:5] and it has no RDRP.
 *   other        unknown part: nothing, default dummy.
 * On any failure the table's default dummy stays, so the worst case is a slower read, never a wrong one.
 * The fallback is capped at 104 MHz like every fallback entry.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain READ (03H), which
 * takes no dummy cycles; a non-zero value would be written into FLASH_rd_dummy_cycle[Spic1IOBitMode],
 * the fallback of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - ISSI
 *
 * Checklist figures (FL!B29..E32): tSHSL_R 7, tSHSL_W 20 (7 on IS25LP128 / IS25LP256D), tCSS and tCSH
 * 3 (5 on IS25WP064D, 6 on IS25LP128). Deliberately NOT used: the entry keeps the common worst case that
 * nor_flash_get_cs_timing() reports for a part that states nothing, which is 10 / 10 / 60 ns
 * (tCSS / tCHSH / tSHSL) and covers every figure above, so it is safe; the cost is only slightly longer
 * CS setup / hold / high time. Same choice as nor_flash_zbit.c: the table-driven change must not also
 * change CS registers.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - ISSI
 *
 * .bp is deliberately left unset, so nor_flash_unlock_all() reports "protection layout unknown" and
 * refuses rather than guessing. The layout (SR!D27..K31) is SR1 bit7 SRWD, bit6 QE, bit5..bit2 BP3..0.
 * QE sits INSIDE the range a Puya-style 0x7C mask would cover, so that mask would clear QE and drop the
 * part out of quad: the BP mask here would be 0x3C, and SRWD (bit7) must stay out of it. There is no CMP
 * and no WPS. To enable unlock_all for ISSI, set .bp with bp_mask 0x3C, cmp NOR_SR_NONE, wps NOR_SR_NONE.
 * -------------------------------------------------------------------------- */

/* See PARAMETERS above for what the hook does and why. */
#define ISSI_CMD_RDRP        0x61
#define ISSI_CMD_SRPV        0x63
#define ISSI_RP_DUMMY_MASK   0x78
#define ISSI_RP_DUMMY_8      (8 << 3)
#define ISSI_DUMMY_104M      8

static void issi_set_dummy_p68(struct nor_flash_dev *dev)
{
	u8 rp = 0xFF;
	u8 val;

	dev->rx_cmd(ISSI_CMD_RDRP, 1, &rp);
	if (rp == 0xFF) {
		return;
	}

	val = (rp & ~ISSI_RP_DUMMY_MASK) | ISSI_RP_DUMMY_8;
	if (val != rp) {
		dev->set_status(ISSI_CMD_SRPV, 1, &val);
		rp = 0xFF;
		dev->rx_cmd(ISSI_CMD_RDRP, 1, &rp);
		if (rp != val) {
			return;
		}
	}

	dev->str.dummy_def.rd_2io = ISSI_DUMMY_104M;
	dev->str.dummy_def.rd_4io = ISSI_DUMMY_104M;
}

static void issi_late_init(struct nor_flash_dev *dev)
{
	u8 id[NOR_MAX_ID_LEN];

	dev->rx_cmd(dev->para->FLASH_cmd_rd_id, NOR_MAX_ID_LEN, id);

	switch (id[2]) {
	case 0x17:
	case 0x19:
		issi_set_dummy_p68(dev);
		break;
	default:
		break;
	}
}

static const struct nor_ops issi_ops = {
	.late_init = issi_late_init,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_issi_devs[] = {
	/* ISSI. No legacy equivalent: the old driver had no ISSI entry, so these parts used to hit
	 * assert_param(0). The table keeps the default dummy and the hook raises it only after a verified
	 * register write. */
	{
		.name = "ISSI",
		.id = NOR_ID(0x9D),
		.qe = NOR_QE_SR1_BIT6,
		.ops = &issi_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},
};
