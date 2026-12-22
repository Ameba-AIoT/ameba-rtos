/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * ZBIT NOR flash devices.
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
 * DUMMY-CYCLE / HPM AND CS TIMING - ZBIT
 *
 * Sources, both filled in by the vendor:
 *   "ZBIT_SpiNor_Checklist 20261023.xlsx", sheets "Flash list" and "Status
 *   Register" (ZB25LQ32B, ZB25VQ128D, ZB25VQ128E, ZB25Q256A), including the
 *   supplementary note in Flash list row 52;
 *   "Zbit_8720F_Checklist_AI_20261116.xlsx" (ZB25VQ32E), drafted from
 *   DS_ZB25VQ32E_V0.7 - a preliminary datasheet, and the sheet's own survey rows
 *   are still "to be confirmed".
 *
 * +-------------+----------+----+-----+-----+-----+------+------+-------------+
 * | CPN         | 9F ID    | fR | fC  | fC1 | fC2 | thr  | fD   | DC bit      |
 * +-------------+----------+----+-----+-----+-----+------+------+-------------+
 * | ZB25LQ32B   | 5E 50 16 | 80 | 133 | 104 | 133 | 104  | -    | CR b0 NV+V  |
 * | ZB25VQ32E   | 5E 40 16 | 80 | 133 | 104 | 166 | 104  |  80  | CR b0 NV+V  |
 * | ZB25VQ128D  | 5E 40 18 | 83 | 133 | 104 | 133 | 104  |  66  | CR b0 NV+V  |
 * | ZB25VQ128E  | 5E 40 18 | 83 | 133 | 104 | 166 | 104  |  80  | CR b0 NV+V  |
 * | ZB25Q256A   | 5E 40 19 | 80 | 120 | 120 |  -  |  -   |  66  | none        |
 * +-------------+----------+----+-----+-----+-----+------+------+-------------+
 *   MHz throughout; fC1 = DC=0 ceiling for EBH/BBH, fC2 = DC=1 ceiling, thr =
 *   DC_threshold (= fC1). "NV+V": the DC bit is non-volatile and has a volatile
 *   copy.
 *
 * STR dummy cycles, identical on every part:
 *   DMY (FREAD/DREAD/QREAD) = 8    BBH DC=0 = 4    BBH DC=1 = 8
 *                                  EBH DC=0 = 6    EBH DC=1 = 10
 *   ZB25Q256A has no DC bit and only the DC=0 values (8 / 4 / 6).
 *   BBH / EBH figures are the TOTAL clocks between address and data, mode bits
 *   included (BBH = mode 4 + dummy 0, EBH = mode 2 + dummy 4), for every part here,
 *   Puya and the ROM baseline alike. SPIC's RD_DUMMY_LENGTH counts that same total,
 *   the mode byte going out inside the dummy phase: ROM baseline FLASH_DM_CYCLE_2IO
 *   = 0x04, FLASH_DM_CYCLE_4IO = 0x06 (ameba_spic.h), which Winbond BBH/EBH has
 *   always run on. A datasheet body saying "4 dummy" for EBH (ZB25Q256A) is the
 *   mode-less count and agrees with the total 6, so the table values are used as is.
 * DTR dummy cycles (NOT used by the table, kept for reference):
 *   0DH = 6    BDH DC=0 = 6   BDH DC=1 = 8    EDH DC=0 = 8   EDH DC=1 = 10
 *   DC changes them only on ZB25VQ128E and ZB25VQ32E.
 *
 * ENTRIES - exact IDs for the checklist parts, then a 104 MHz fallback:
 *   5E 40 19  ZB25Q256A, alone, because its CR bit0 is the READ-ONLY address-mode
 *             flag ADS, not a DC bit. Treating it as DC would make the generic
 *             code read-modify-write ADS. dc_bit stays NOR_SR_NONE and the
 *             threshold 0, so nor_flash_apply_dc() never touches the register.
 *   5E 50 16 / 5E 40 16 / 5E 40 18  ZB25LQ32B, ZB25VQ32E, ZB25VQ128D/E: one entry each with
 *             the figures all of them agree on. ZB25VQ128D and ZB25VQ128E share one ID (only
 *             SFDP tells them apart) and are both covered by the 5E 40 18 entry. QPI mode
 *             answers 9F with 5E 60 xx; this driver never enters QPI.
 *   5E        any other part: QE only, no dc_bit, no bp, clk_max 104 - their CR / SR layout is
 *             unknown.
 *
 * Figures shared by the three family entries:
 *   - clk_max is the checklist's fC (Flash list row 9): the ceiling of every command
 *     except 03H. 133 MHz on all four family parts, 120 MHz on ZB25Q256A. fR (the
 *     03H limit, 80/83 MHz) is not a basis for clk_max: 03H is used only when the
 *     read mode falls back to 1IO. That fallback is common to every vendor, not
 *     specific to Zbit. After the clock is raised, flash_handshake_highspeed() reads
 *     back and verifies the data and drops to XTAL on a mismatch.
 *   - ZB25VQ32E: its CR bit2 is Reserved, so it has no WPS bit (no Individual Block Lock: 36H/39H/3DH/7EH/98H are
 *     unsupported). The entry's wps points at that bit anyway: nor_flash_unlock_all()
 *     only READS it, and a 0 is taken as "not set", so nothing is ever written.
 *   - DTR: every SoC's CONFIG_NOR_FLASH_DTR is "Not supported on this chip", so no
 *     DTR data is kept. For reference, the vendor figures: fD ZB25VQ32E 80 (DTR DC
 *     tier 104), ZB25VQ128D 66, ZB25VQ128E 80 (DC tier 104), ZB25Q256A 66;
 *     ZB25LQ32B supports DTR per the vendor but its datasheet is not updated yet.
 *   - Between 104 and 133 MHz the DC bit is set and dummy_hpm is used.
 *   If DTR is ever enabled, give the parts that support it their own entry.
 *
 * DC bit is NON-VOLATILE (with a volatile copy). It is written only when it
 * differs from the wanted value, so the non-volatile CR is not rewritten on every
 * boot.
 *
 * CS TIMING
 *   Deliberately NOT the checklist figures (tCSS 5, tCSH 5, tSHSL 20/20 ns). The
 *   architecture change must not also change the CS registers, so every entry keeps
 *   the common worst case flash_nor_get_cs_timing() already reports for a part that
 *   states nothing: tCSS 10, tCHSH 5, tSHSL 60 ns. Switch the entries over to the
 *   checklist numbers in a separate change, once the other vendors' data is in.
 *
 * ALSO IN THE CONFIG REGISTER, not handled here (recorded so it is not lost):
 *   HFM  bit4 on ZB25LQ32B/VQ128D - high frequency mode, defaults to 1, which is
 *        what the rated frequencies assume; nothing to write.
 *   bit4 on ZB25VQ128E and ZB25VQ32E is Reserved (the VQ128E datasheet text says
 *        "reads 1" while its Default column says 0 - self-contradictory; the
 *        vendor says it is 0). Not used.
 *   ADP/ADS bits on ZB25Q256A - 32MB part, 4-byte addressing. This driver never
 *        touches addressing: ROM boot sets FLASH_addr_phase_len from
 *        SYSCFG_OTP_SPICAddr4ByteEn() and nothing here reloads the template, so
 *        that setting simply stays. ADP defaults to 0 and ADS follows it, so the
 *        part always powers up in 3-byte mode, matching ROM's default.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA in the STR profiles, not 8. SPIC's 1IO
 * auto-read uses plain READ (03H), which takes no dummy cycles; the checklist's
 * DMY=8 belongs to FREAD (0BH), which SPIC does not issue for 1IO here.
 * Putting a non-zero value in rd_1io would be written into
 * FLASH_rd_dummy_cycle[Spic1IOBitMode] - the mode the read-mode switch falls
 * back to when everything else fails - and would break that fallback.
 * -------------------------------------------------------------------------- */

/* Protection-bit layout of the Status Register sheet:
 *   SR1 bit2..bit6 = BP0..BP2 + TB + SEC on LQ32B / VQ128D / VQ128E / VQ32E,
 *                    BP0..BP3 + TB          on Q256A       -> bp_mask 0x7C
 *   SR1 bit7       = SRP0              -> deliberately NOT in bp_mask
 *   SR2 bit0       = SRP1              -> deliberately NOT in bp_mask
 *   SR2 bit6       = CMP               -> cmp
 *   CR  bit2       = WPS               -> wps (Reserved on VQ32E - see ENTRIES)
 *
 * SRP0/SRP1 are excluded because 0b11 is PERMANENT LOCK - see the warning on
 * struct nor_bp_info. Only BP and CMP are ever cleared.
 *
 * Used by nor_flash_unlock_all(), which no boot path calls. */
#define ZBIT_BP_INFO   { .bp_mask = 0x7C,                  \
		 .cmp = { NOR_SR2, BIT(6) },       \
		 .wps = { NOR_CR,  BIT(2) } }

/* Every ZBIT entry shares these CS figures - see the CS TIMING note above. */
#define ZBIT_CS_TIMING   { .setup_ns = 10, .hold_ns = 5, .cs_high_ns = 60 }

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops zbit_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_zbit_devs[] = {
	/* ZB25Q256A - 5E 40 19. No DC bit (CR bit0 is the read-only ADS flag): fixed
	 * dummy cycles, so dc_bit stays NOR_SR_NONE and only dummy_def is given.
	 * Must stay ahead of the fallback entry. */
	{
		.name = "ZBIT ZB25Q256A",
		.id = NOR_ID(0x5E, 0x40, 0x19),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.bp = ZBIT_BP_INFO,
		.cs = ZBIT_CS_TIMING,
		.ops = &zbit_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 120 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
		/* DTR not used - see ENTRIES - .dtr stays zero */
	},

	/* ZB25LQ32B - 0x5E, 0x50, 0x16. DC bit CR bit0 (SR!J11). */
	{
		.name = "ZBIT ZB25LQ32B",
		.id = NOR_ID(0x5E, 0x50, 0x16),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(0) },
		.bp = ZBIT_BP_INFO,
		.cs = ZBIT_CS_TIMING,
		.ops = &zbit_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - see ENTRIES - .dtr stays zero */
	},

	/* ZB25VQ32E - 0x5E, 0x40, 0x16. DC bit CR bit0 (Zbit_8720F SR!K11). */
	{
		.name = "ZBIT ZB25VQ32E",
		.id = NOR_ID(0x5E, 0x40, 0x16),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(0) },
		.bp = ZBIT_BP_INFO,
		.cs = ZBIT_CS_TIMING,
		.ops = &zbit_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - see ENTRIES - .dtr stays zero */
	},

	/* ZB25VQ128D/E - 0x5E, 0x40, 0x18. Shared ID, only SFDP tells D and E apart; CR bit0 is DC on both (SR!J12 / J13). */
	{
		.name = "ZBIT ZB25VQ128D/E",
		.id = NOR_ID(0x5E, 0x40, 0x18),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(0) },
		.bp = ZBIT_BP_INFO,
		.cs = ZBIT_CS_TIMING,
		.ops = &zbit_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - see ENTRIES - .dtr stays zero */
	},

	/* Fallback for any other ZBIT part: no dc_bit and no bp, because their CR / SR layout
	 * is unknown (a Q256-class part has CR bit0 = read-only ADS, not DC). Capped at 104
	 * MHz like every fallback entry; a part that needs more gets its own entry above. */
	{
		.name = "ZBIT",
		.id = NOR_ID(0x5E),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.cs = ZBIT_CS_TIMING,
		.ops = &zbit_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
		/* DTR not used - .dtr stays zero */
	},
};
