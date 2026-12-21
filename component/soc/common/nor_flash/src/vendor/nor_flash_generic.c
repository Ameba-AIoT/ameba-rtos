/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * GENERIC FALLBACK DEVICE - used when the JEDEC ID matches no vendor entry.
 *
 * Deliberately NOT in the NOR_FLASH_TABLE section. It is a named symbol that
 * nor_flash_match() returns directly when its scan finds nothing, so:
 *   - it can never shadow a real device by accident, whatever the link order
 *   - no ID, no marker flag, and no second matching pass are needed
 * A table entry would have had to sort last to be safe, which today is true only
 * because section order happens to be alphabetical by object name.
 *
 * WHY THIS EXISTS
 *   Without it an unmatched part left g_dev == NULL, and every capability call
 *   short-circuited on its NULL check. The one that mattered is
 *   nor_flash_quad_enable(), which returned RTK_FAIL before reaching any
 *   strategy - so QE WAS NEVER SET. The legacy driver set QE unconditionally, so
 *   on a part that is Winbond-compatible but simply absent from the table this
 *   was a regression from "boots in 4IO" to "4IO calibration fails, drop to a
 *   slower mode". The board still booted, which is what made it easy to miss.
 *
 * WHAT IT ASSUMES, and why these are the right defaults
 *   NOR_QE_SR2_BIT1 - QE in SR2 bit1, SR2 read with 0x35, SR1 written as a
 *   2-byte 0x01 that carries SR2 along. This is the JEDEC-common layout shared by
 *   Winbond and its compatibles (Winbond, XTX, Fudan, XMC, GD below 32Mb), and it
 *   is EXACTLY what ROM's FLASH_StructInit() already programmed: QuadEn_bit =
 *   BIT(9), Status2_exist = 1, cmd_rd_status2 = 0x35, cmd_wr_status2 = 0.
 *
 *   That equality is the safety argument. Applying this strategy changes no
 *   register value compared with the old "keep the ROM default" behaviour; the
 *   only new effect is that quad enable now has a strategy to work from and
 *   actually writes QE. It also issues nothing exotic - 0x05, 0x35 and 0x01 are
 *   mandatory in every SPI NOR datasheet.
 *
 * WHAT IT DELIBERATELY LEAVES UNSET
 *   dc_bit, bp, cs, dtr - all zero; str carries only the fallback profile.
 *   Guessing any of them on an unidentified part is how reads get corrupted or
 *   protection gets cleared by accident:
 *     dc_bit  writing a DC bit at a guessed position pokes an unknown config
 *             register bit, which could be a driver-strength field, a HOLD/RST
 *             select, or an OTP lock.
 *     bp      unlock_all refuses with "no bp info" instead of clearing bits
 *             whose meaning is unknown; a mask that is too wide reaches SRP0.
 *     str     only the fallback profile is set (ROM baseline dummy counts, 104 MHz
 *             ceiling, no threshold), and flash_rx_mode_switch() still verifies real
 *             data before committing. Worst case is a slower read, never a wrong one.
 *   The intent is exactly this: enough to come up correctly in quad, and nothing
 *   that could be actively wrong.
 *
 * GENERIC IS A STOP-GAP. The QE location is only known for the SR2-bit1 family, so
 *   nor_flash_quad_enable() makes the write conditional for this entry: SR2 is read
 *   first (0x35) and a 0xFF answer - bus idle, no SR2 - skips the write, leaving the
 *   part on 1IO/2IO instead of writing a status register at a guessed position. Parts
 *   known to differ (ISSI, MXIC) have their own entries. The final fallback will be
 *   decided from the vendors' checklists.
 *
 * WHEN A PART LANDS HERE, ADD A REAL ENTRY
 *   flash_nor_get_vendor() logs all three ID bytes. A part on this entry gets no
 *   HPM, so it must not be driven above its DC=0 ceiling, and it cannot be
 *   unlocked. Both need a real vendor entry with measured data - see
 *   nor_flash_puya.c for a worked example.
 * ========================================================================== */

/* No device-specific behaviour: nothing is known about this part. In particular
 * there is no post_quad hook - the wide-VCC MXIC L/H fixup must never run on an
 * unidentified device. */
static const struct nor_ops generic_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

const struct nor_flash_desc nor_flash_generic_dev = {
	.name = "generic",
	/* No .id: this entry is never ID-matched, it is returned by name. */
	.qe = NOR_QE_SR2_BIT1,
	.ops = &generic_ops,
	/* Fallback STR profile only, same as the other no-data vendors: the ROM baseline
	 * dummy counts and an assumed 104 MHz ceiling. dc_bit / bp / cs / dtr stay zero
	 * - see above. */
	.str = {
		.clk_threshold_hz = 0,
		.clk_max_hz       = 104 * MHZ_TICK_CNT,
		.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
	},
};
