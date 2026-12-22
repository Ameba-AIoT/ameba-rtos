/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * GigaDevice NOR flash devices.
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

/* GD's SR2 write form is not constant across the vendor, so this file needs
 * several entries. Part list supplied by the hardware owner (cmd 0x9F ID):
 *
 * +---------------+-----------------+---------------------+--------+----------+
 * | CPN           | 01H 1byte (SR1) | 01H 2byte (SR1+SR2) | DC bit | 9F ID    |
 * +---------------+-----------------+---------------------+--------+----------+
 * | GD25Q32C      | Y               | -                   | N      | C8 40 16 |
 * | GD25Q64C      | Y               | -                   | N      | C8 40 17 |
 * | GD25Q128C     | Y               | -                   | N      | C8 40 18 |
 * | GD25Q32E      | Y               | -                   | Y      | C8 40 16 |
 * | GD25Q64E      | Y               | -                   | Y      | C8 40 17 |
 * | GD25Q64EWIG   | Y               | -                   | Y      | C8 40 17 |
 * | GD25Q128ESIG  | Y               | -                   | Y      | C8 40 18 |
 * | GD25Q64EDIG   | Y               | -                   | Y      | C8 40 17 |
 * | GD25Q32CSIG   | Y               | -                   | N      | C8 40 16 |
 * | GD25Q32ETIG   | Y               | -                   | Y      | C8 40 16 |
 * | GD25Q64ESIG   | Y               | -                   | Y      | C8 40 17 |
 * | GD25LQ32E     | -               | Y                   | N      | C8 60 16 |
 * | GD25WQ64EWIG  | Y               | -                   | Y      | C8 65 17 |
 * | GD25WQ32ETIG  | Y               | -                   | Y      | C8 65 16 |
 * +---------------+-----------------+---------------------+--------+----------+
 *
 * ID byte 1 is the voltage family, ID byte 2 the capacity:
 *   0x16 = 32Mb, 0x17 = 64Mb, 0x18 = 128Mb, 0x19 = 256Mb.
 *
 * ONE ENTRY PER VOLTAGE FAMILY (C8 40 / C8 60 / C8 65). Only parts from 32Mb up are
 * supported. A smaller part would match its family entry and get the wrong SR2 write form,
 * so QE would not come up and it would run on 1IO / 2IO. Every supported part agrees within
 * a family:
 *
 *   C8 40  3V       31H, DC=0 ceiling 104 MHz, no DC bit needed
 *   C8 60  1.8V     GD25LQ32E has only the 2-byte 01H write (SR!L21) and no SR3 at all
 *   C8 65  wide-VCC 31H, DC=0 ceiling 66 MHz, so the DC bit (SR3 bit0) must be used
 *
 * EVERY ENTRY IS KEYED ON THE VOLTAGE FAMILY (C8 40 / C8 60 / C8 65). There is
 * deliberately NO bare NOR_ID(0xC8) catch-all, even though all three families
 * happen to agree today. GD has further families - 0x44 and others - whose
 * status-register behavior is unknown, and a catch-all here would silently apply
 * one of these strategies to them. Without it, an unlisted family falls to
 * nor_flash_generic_dev (nor_flash_generic.c), which logs the ID and applies
 * NOR_QE_SR2_BIT1 - the same strategy a bare 0xC8 catch-all would have given,
 * and the same register values ROM's FLASH_StructInit() already programmed. The
 * difference is that the board now TELLS you the part is unrecognised instead of
 * hiding it behind a GD-specific entry, and that the generic entry claims no DC
 * bit, no BP layout and no CS timing, none of which is known for a new family.
 *
 * The MD series (C8 51 xx) is covered by that same path. The legacy AVL had a
 * {0x51, mask 0xFF, FlashClass3} row claiming MD has no SR2 and puts QE in SR1
 * bit6, but that row was UNREACHABLE: the legacy match compared mask 0xFF
 * against ID byte 0 only, which is 0xC8 for every GD part, so MD always hit
 * the 0xC8/FlashClass2 row instead. MD has therefore always run with QE in SR2
 * bit1 in shipped firmware, and the generic fallback keeps that unchanged. If MD
 * really has no SR2, add an explicit NOR_ID(0xC8, 0x51) entry with
 * NOR_QE_SR1_BIT6 - but measure it first, since that changes long-standing
 * behavior.
 *
 * MAINTENANCE CAVEAT on C8 60: only GD25LQ32E (32Mb) is in the checklist. A larger 1.8V part
 * may take 31H like the other families; re-check it before relying on the 01H write there.
 *
 * The "DC bit" column above is reference only - see the PARAMETERS block.
 * ========================================================================== */

/* ----------------------------------------------------------------------------
 * PARAMETERS - GigaDevice
 *
 * Source: "GD_SpiNor_Checklist 20261130.xlsx", sheets "Flash list" (FL, one column
 * per part: B..H) and "Status Register" (SR). Seven parts have data (GD25Q32E is new in
 * this version); the checklist's CMD compatibility (FL!B60..H60) is still "to be tested" or
 * "to be verified" and the AVL level is "to be confirmed".
 *
 * +-------------+----------+----+-----+-----+-----+------+----------------------+
 * | CPN         | 9F ID    | fR | fC  | fC1 | fC2 | thr  | DC bit               |
 * +-------------+----------+----+-----+-----+-----+------+----------------------+
 * | GD25LQ32E   | C8 60 16 | 80 | 133 | 108 |  -  |  -   | none (C0H, see below)|
 * | GD25Q32E    | C8 40 16 | 80 | 133 | 104 | 133 | 104  | SR3 bit0 (S16)       |
 * | GD25Q64E    | C8 40 17 | 80 | 133 | 104 | 133 | 104  | SR3 bit0 (S16)       |
 * | GD25WQ64E   | C8 65 17 | 50 | 104 |  66 | 104 |  66  | SR3 bit0 (S16)       |
 * | GD25Q128E   | C8 40 18 | 80 | 133 | 104 | 133 | 104  | SR3 bit0 (S16)       |
 * | GD25Q256E   | C8 40 19 | 80 | 133 | 104 | 133 | 104  | SR3 bit1:0 (S17:S16) |
 * | GD25WQ128E  | C8 65 18 | 50 | 104 |  66 | 104 |  66  | SR3 bit0 (S16)       |
 * +-------------+----------+----+-----+-----+-----+------+----------------------+
 *   MHz throughout (FL!B8..H14); fC1 = DC=0 ceiling for EBH/BBH (FL!B10..H10), fC2 =
 *   DC=1 ceiling (FL!B11..H11). The DC bits are non-volatile. SR3 = "CR": read 15H,
 *   write 11H (SR!B11..C17).
 *
 * STR dummy cycles, identical on every part except GD25LQ32E (FL!B16..H24), clocks:
 *   DMY (FREAD) = 8    BBH DC=0 = 4, DC=1 = 8    EBH DC=0 = 6, DC=1 = 10
 *   GD25LQ32E has no DC bit: DC=0 values only. Its checklist rows read BBH 0 / EBH 4 (FL!B17 / B21):
 *   that is the datasheet count WITHOUT the M7-M0 mode byte (BBH = 4 mode clocks + 0 dummy, EBH = 2
 *   mode clocks + 4 dummy; GD25LQ32E datasheet command table), so the total SPIC's RD_DUMMY_LENGTH
 *   needs is still 4 / 6. Do NOT copy 0 / 4 into the entry.
 * DTR: no part supports it (FL!B26..H41 all N/A), so .dtr stays zero.
 *
 * ONE RULE FOR THE WHOLE FILE: no SoC runs a flash clock above 104 MHz, and the DC=0
 * ceiling of every part is >= 104 MHz except the wide-VCC parts GD25WQ64E (66, FL!D10) and
 * GD25WQ128E (66, FL!G10). So every entry uses the default dummy profile { NA, 8, 4, 8, 6 }
 * (the ROM baseline) with clk_max 104; only the wide-VCC entry also sets the DC bit and
 * dummy_hpm, because between 66 and 104 MHz its DC bit must be set. The DC data of the other
 * parts is recorded here for the day a clock above 104 MHz is introduced:
 *   C8 40 19  GD25Q256E: 2-bit DC1:DC0 = SR3 bit1:bit0. DC=00 and 10 both give EBH 6 /
 *             104 MHz, DC=01 and 11 both give EBH 10 / 133 MHz (FL!F10..F24), so DC1
 *             never matters and a dc_bit of DC0 alone would do.
 *   C8 60 16  GD25LQ32E: no DC bit, 108 MHz with the default dummy (FL!B10).
 *   C8 40 17 / 18 are SHARED, by 9F ID alone, between the E parts (GD25Q64E / Q128E,
 *             DC bit) and the C parts (GD25Q64C / Q128C, no DC bit - see the part list
 *             above). Only SFDP tells them apart, and writing SR3 on a C part is an
 *             unknown operation, so a DC entry for them needs the two to be told apart.
 *
 * .bp: no entry sets it. Each entry is a whole voltage family, so it also matches C-series and
 * unlisted parts whose protection layout is unknown; nor_flash_unlock_all() therefore reports
 * "protection layout unknown" and refuses rather than guessing. On every part in the checklist
 * it is SR1 bit2..bit6 = BP0..BP4 (0x7C), SR2 bit6 = CMP, no WPS - see BLOCK PROTECTION.
 *
 * QE - 31H on C8 40 and C8 65, the 2-byte 01H on C8 60. The checklist writes
 * NOR_QE_SR2_BIT1_WR31 for every part except GD25LQ32E, which has NOR_QE_SR2_BIT1 (FL!B4..H4);
 * the Status Register sheet agrees: only GD25LQ32E is 01H-only, with no 31H (SR!L21).
 *
 * Also in SR3, not handled: DRV default 75% (SR!F11..F16), HOLD/RST (Q64E and
 * WQ64E have none), and on GD25Q256E ADP (4-byte mode flag), EE / PE (error flags,
 * V/RO) - this driver never touches addressing.
 *
 * DC bits are NON-VOLATILE: written only when different from the wanted value, so
 * the non-volatile register is not rewritten on every boot. Writing it twice
 * during boot is tracked in AMEBA-24.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain
 * READ (03H), which takes no dummy cycles; the checklist's DMY=8 belongs to FREAD
 * (0BH). A non-zero value would be written into FLASH_rd_dummy_cycle[Spic1IOBitMode],
 * the fallback mode of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - GigaDevice wide-VCC (0x65)
 *
 * Source: the legacy driver's own note at ameba_flashclk.c:61-63, "some full
 * voltage range Flash e.g. GD25WQ64E need 10ns / HW recommend at least 10ns".
 * It programmed CS_ACTIVE_SETUP(2) unconditionally for every part to satisfy
 * this one family; here the requirement is attached to the family that has it,
 * so other parts are no longer slowed down by it.
 *
 * setup_ns   = 10  tSLCH, the requirement quoted above.
 * cs_high_ns = 60  tSHSL, from the legacy driver's other hardcoded constant
 *                  ("min 60ns (12 spic_clk)"). Not GD-specific either, but it
 *                  was applied to these parts in production, so dropping it
 *                  here would be a silent behaviour change.
 * hold_ns    = 10  tCHSH, GD25WQ64E needs 10 (FL!D46); also the common default hold.
 *
 * Only the 0x65 family gets the 10ns setup - that is what the legacy comment
 * singles out. The 3V (0x40) and 1.8V (0x60) families set no .cs at all,
 * so they fall back to the common defaults, which are these same numbers.
 * Checklist figures (FL!B43..H46): tCSS 5 / tCSH 5 / tSHSL 20 on every part except
 * GD25WQ64E and GD25WQ128E, which have 10 / 10 / 40. Deliberately NOT used: the common worst case
 * 10 / 10 / 60 is looser than all of them, and the table-driven change must not also
 * change CS registers (same choice as nor_flash_zbit.c).
 * -------------------------------------------------------------------------- */
/* CS figures for the wide-VCC family - see the CS TIMING note above. */
#define GD_WIDE_CS_TIMING   { .setup_ns = 10, .hold_ns = 10, .cs_high_ns = 60 }

/* No GD family has device-specific behaviour, but they still get an ops struct
 * so a future member is a one-line edit here - see the note in nor_flash_boya.c
 * on why these are NULL rather than stub functions.
 *
 * One struct for all three families on purpose: the wide-VCC parts differ from
 * the others only in .cs table data, not in behaviour, so a second all-NULL
 * struct would be a distinction the code does not actually make. Split it if and
 * when one family needs a hook. */
static const struct nor_ops gd_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};
/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - GigaDevice
 *
 * .bp is unset on every entry, so nor_flash_unlock_all() reports "protection layout unknown"
 * and refuses rather than guessing. The layout of the checklist parts (SR!D31..K37, E21..E27)
 * is: SR1 bit2..bit6 = BP0..BP4 -> bp_mask 0x7C; SR1 bit7 SRP0 and SR2 bit0 SRP1 are NOT in
 * the mask (0b11 is permanent lock); SR2 bit6 = CMP; no WPS bit.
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
static const struct nor_flash_desc nor_gd_devs[] = {
	/* --- C8 40, the 3V family: GD25Q32E / Q64E / Q128E / Q256E and the C-series parts sharing
	 * their IDs. 31H, default dummy, 104 MHz (FL!C10, E10, F10), no DC bit - see PARAMETERS. --- */
	{
		.name = "GD 3V",
		.id = NOR_ID(0xC8, 0x40),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.ops = &gd_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},

	/* --- C8 60, the 1.8V family: GD25LQ32E. The 2-byte 01H write, no SR3 and so no DC bit.
	 * FL!B10 = 133 is covered by the 104 MHz ceiling. --- */
	{
		.name = "GD 1.8V",
		.id = NOR_ID(0xC8, 0x60),
		.qe = NOR_QE_SR2_BIT1,
		.ops = &gd_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},

	/* --- C8 65, the wide-VCC family: GD25WQ64E (C8 65 17), GD25WQ128E (C8 65 18) and any other
	 * part of the family. 1-bit DC (SR3 bit0, SR!K12 / K16): DC=0 only up to 66 MHz (FL!D10 / G10),
	 * DC=1 up to 104 (FL!D11 / G11), so the DC bit has to be used. Dummy: DC=0 FL!D17 / D21,
	 * DC=1 FL!D18 / D22. The threshold cell FL!G14 is blank; it is defined as fC1 (FL!G10 = 66).
	 * Parts without checklist data are assumed to have SR3 with DC at bit0 like every GD part
	 * that has an SR3; if the write fails nor_flash_set_dc() reports it and the flash stays on XTAL.
	 * Plus the 10ns CS setup requirement of the whole family. --- */
	{
		.name = "GD WQ",
		.id = NOR_ID(0xC8, 0x65),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(0) },
		.cs = GD_WIDE_CS_TIMING,
		.ops = &gd_ops,
		.str = {
			.clk_threshold_hz = 66 * MHZ_TICK_CNT,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
	},

	/* NO bare NOR_ID(0xC8) entry on purpose - see the comment above. An
	 * unlisted family (0x44, 0x51, ...) must fall to the generic device, which
	 * logs the ID, rather than inherit one of these strategies by accident. */
};
