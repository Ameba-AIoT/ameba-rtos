/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * TSINGTENG NOR flash devices (JEDEC manufacturer 0xCD).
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
 * PARAMETERS - TSINGTENG
 *
 * Source: "TSINGTENG_TH25Q32UB_Checklist_AI_20261126.xlsx", sheets "Flash list" and
 * "Status Register", drafted from TH25Q32UB_datasheet_TMS_V1.4. The checklist is an AI
 * first draft: its CMD compatibility is "to be verified" and the AVL level "to be
 * confirmed", so treat the figures as unconfirmed by the vendor.
 *
 * +------------+----------+----+-----+-----+------+------------------+
 * | CPN        | 9F ID    | fR | fC  | fC2 | thr  | DC bit           |
 * +------------+----------+----+-----+-----+------+------------------+
 * | TH25Q32UB  | CD 60 16 | 80 | 104 | 104 | 70   | SR2 b2, 1-bit NV |
 * +------------+----------+----+-----+-----+------+------------------+
 *   MHz throughout; fC2 = DC=1 ceiling for EBH/BBH, thr = the DC=0 ceiling for EBH/BBH.
 *   The DC bit is non-volatile.
 *
 * STR dummy cycles: DMY (FREAD) 8, BBH DC=0 / 1 = 4 / 8, EBH DC=0 / 1 = 6 / 10. These are
 * the totals SPIC's RD_DUMMY_LENGTH counts (mode bits included).
 *
 * THRESHOLD - the checklist contradicts itself: Flash list B10 gives the DC=0 ceiling per
 * voltage (70 / 85 / 104 MHz for 1.65-2.3 / 2.3-2.7 / 2.7-3.6 V), while note 1 under it and
 * the AI basis sheet (datasheet p18) say 70 MHz at 2.7-3.6 V. The entry uses 70, the lowest
 * figure: above it the DC bit is set, which is within spec at any voltage, so the worst
 * reading cannot produce a read out of spec. The cost is one non-volatile DC write the first
 * time the clock exceeds 70 MHz. Ask TSINGTENG which figure is right.
 *
 * QE - SR2 bit1 (S9), non-volatile. The part has NO 31H: SR2 is written only by the 2-byte
 * 01H that also carries SR1, which is NOR_QE_SR2_BIT1. nor_sr_write() reads the sibling
 * register first, so neither a QE nor a DC write clears the protection bits.
 *
 * NO SR3 / CR: 15H and 11H do not exist, which is why dc_bit lives in NOR_SR2 here.
 * There is also no C0H Set Read Parameters, no 38H Enter QPI and no 4-byte addressing
 * (3-byte, 32 Mbit). Nothing in this table issues any of them.
 *
 * DTR (NOT used by the table - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported on this
 *   chip", so .dtr stays zero). Vendor figures for reference: fD 0DH 104; DTR dummy 0DH 6,
 *   BDH 6, EDH 8; DC does not change them.
 *
 * ONE ENTRY ONLY, and it is also the vendor fallback: it matches on the manufacturer byte
 * 0xCD alone, so any other TSINGTENG part is driven with the TH25Q32UB figures (QE and DC
 * in SR2, 104 MHz ceiling like every fallback entry). A part whose layout differs gets its
 * own entry ABOVE this one, with the longer ID, when its checklist exists.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain READ (03H),
 * which takes no dummy cycles; a non-zero value would be written into
 * FLASH_rd_dummy_cycle[Spic1IOBitMode], the fallback of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - TSINGTENG
 *
 * Checklist figures: tSLCH 11 (the 1.65-2.7 V columns; "most strict value over -40..105 C"),
 * tCHSH 5, tSHSL 20 read / 20 write.
 * tSLCH 11 is ABOVE the common default of 10 ns that every other vendor file keeps, so the
 * default is not safe for this part and setup_ns is set to the checklist figure. hold_ns
 * and cs_high_ns stay at the common worst case (5 / 60 ns), which is already looser than
 * the part needs.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - TSINGTENG
 *   SR1 bit2..bit6 = BP0..BP4                -> bp_mask 0x7C
 *   SR1 bit7       = SRP0                    -> deliberately NOT in bp_mask
 *   SR2 bit0       = SRP1                    -> deliberately NOT in bp_mask
 *   SR2 bit6       = CMP                     -> cmp
 *   no WPS: no Individual Block Lock (36H/39H/3DH/7EH/98H are unsupported) -> wps NONE
 *   SR2 bit3..bit5 = LB1..LB3 are OTP lock bits and are never written.
 *
 * SRP0/SRP1 are excluded because 0b11 is PERMANENT LOCK - see the warning on
 * struct nor_bp_info. Used by nor_flash_unlock_all(), which no boot path calls.
 * -------------------------------------------------------------------------- */

#define TSINGTENG_CS_TIMING   { .setup_ns = 11, .hold_ns = 5, .cs_high_ns = 60 }

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops tsingteng_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_tsingteng_devs[] = {
	/* TH25Q32UB (CD 60 16) and the fallback for every other TSINGTENG part. */
	{
		.name = "TSINGTENG",
		.id = NOR_ID(0xCD),
		.qe = NOR_QE_SR2_BIT1,
		.dc_bit = { NOR_SR2, BIT(2) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.cs = TSINGTENG_CS_TIMING,
		.ops = &tsingteng_ops,
		.str = {
			.clk_threshold_hz = 70 * MHZ_TICK_CNT,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - .dtr stays zero */
	},
};
