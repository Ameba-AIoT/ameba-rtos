/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * Macronix (MXIC) NOR flash devices.
 *
 * TABLE ORDERING RULES - read before adding an entry:
 *   1. Entries are matched by VARIABLE-LENGTH PREFIX, top to bottom within
 *      this file, and the FIRST MATCH WINS.
 *   2. A MORE SPECIFIC entry (longer ID) MUST come BEFORE a shorter one
 *      sharing the same prefix. NOR_ID(0xC2, 0x28) below MUST stay above
 *      NOR_ID(0xC2) or the wide-VCC part loses its voltage switch.
 *   3. All entries sharing an ID prefix MUST live in THIS file. Ordering
 *      across .c files is decided by link order and is NOT guaranteed.
 *   4. ID bytes are in the order the flash returns them for cmd 0x9F.
 * ========================================================================== */

/* Wide-VCC parts need the configuration register's L/H bit set to select the
 * high voltage range. This is device state tied to the supply rail, not to
 * clock or IO mode, so it is not part of the DC path.
 *
 * This cannot use the generic nor_sr_*() helpers: on these parts the
 * configuration register is TWO bytes, the L/H bit is bit1 of the SECOND one,
 * and there is no standalone CR write command - SR1 and both CR bytes go out
 * in a single 3-byte 0x01. That is a different register shape from the 1-byte
 * CR the generic path assumes (and from PUYA's DC bit, which really is bit1 of
 * the FIRST CR byte), so the access is open-coded here.
 *
 * WHY post_quad AND NOT late_init
 *   This family has no SR2, so nor_flash_quad_enable() sets QE with a 1-byte
 *   0x01. On these parts a short WRSR reloads the configuration register from
 *   its defaults, which would drop L/H again - so running from late_init(), i.e.
 *   before the QE write, would leave the part in the low range. Running after it
 *   makes the 3-byte write below the last one to reach the chip, and because it
 *   reads SR1 back first it carries the freshly-set QE bit along. Neither bit
 *   clobbers the other, and the QE write itself stays generic.
 *
 *   Note this hook only runs when quad was requested. In a non-quad boot no
 *   1-byte WRSR is ever issued, so there is nothing to repair - but L/H would
 *   then never be set either. If a board ever needs the high range without
 *   quad, this has to move to late_init() as well, guarded so it does not run
 *   twice.
 *
 * Legacy equivalent: FlashClass6 set check_config_reg, making
 * flash_set_status_register() read 0x15 as 2 bytes and OR in BIT(9) << 8 into
 * the same write that carried QE - one command, so the ordering problem could
 * not arise there. Unlike the legacy path, SR1 is read back and preserved
 * rather than rewritten as "QE bit only", so the block-protection bits survive.
 *
 * The CR read is not validated the way nor_sr_read() validates SR1: FLASH_RxCmd
 * returns void, so a non-responding part leaves buf[1..2] holding whatever was
 * on the stack. buf[] is therefore pre-cleared, which turns that case into
 * "write L/H into an otherwise-default CR" instead of writing stack garbage. */
static void mxic_wide_post_quad(struct nor_flash_dev *dev)
{
	u8 buf[3] = {0, 0, 0};

	if (nor_sr_read(dev, NOR_SR1, &buf[0]) != RTK_SUCCESS) {
		return;
	}
	dev->rx_cmd(NOR_CMD_RD_CR, 2, &buf[1]);

	if (buf[2] & BIT(1)) {
		return;         /* already in the high range */
	}
	buf[2] |= BIT(1);

	dev->set_status(dev->para->FLASH_cmd_wr_status, 3, buf);
}

/* Generic MXIC parts have no private behaviour, but still get an ops struct so
 * a future member is a one-line edit here - see the note in nor_flash_boya.c on
 * why these are NULL rather than stub functions. */
static const struct nor_ops mxic_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

static const struct nor_ops mxic_wide_ops = {
	.post_quad = mxic_wide_post_quad,
};

/* ----------------------------------------------------------------------------
 * DUMMY-CYCLE / HPM PARAMETERS - Macronix (MXIC)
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
 * Note the wide-VCC part does use the configuration register, but for the L/H
 * voltage switch in late_init(), which is unrelated to dummy-cycle timing.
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
 * CS TIMING - Macronix (MXIC)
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
 * BLOCK PROTECTION - Macronix (MXIC)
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
static const struct nor_flash_desc nor_mxic_devs[] = {
	/* Wide-VCC MXIC. Longest ID first - see rule 2. Legacy FlashClass6. */
	{
		.name = "MXIC wide-VCC",
		.id = NOR_ID(0xC2, 0x28),
		.qe = NOR_QE_SR1_BIT6,
		.ops = &mxic_wide_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},

	/* Generic MXIC. Also acts as the catch-all for unlisted MXIC parts,
	 * which is exactly the intent - the whole family shares SR1 bit6.
	 * Legacy FlashClass3. */
	{
		.name = "MXIC",
		.id = NOR_ID(0xC2),
		.qe = NOR_QE_SR1_BIT6,
		.ops = &mxic_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},
};
