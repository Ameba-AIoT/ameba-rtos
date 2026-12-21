/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * BOYA / Hua Hong NOR flash devices (JEDEC manufacturer 0x68).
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
 * PARAMETERS - BOYA
 *
 * Source: "BOYAMICRO_SpiNor_Checklist 20261130.xlsx", sheets "Flash list" and
 * "Status Register", including the supplementary note in Flash list row 61.
 * BY25FQ128ES is drafted from a Rev 0.1 (preview) datasheet.
 *
 * +--------------+----------+----+-----+-----+-----+------+----------------+
 * | CPN          | 9F ID    | fR | fC  | fC1 | fC2 | thr  | DC bit         |
 * +--------------+----------+----+-----+-----+-----+------+----------------+
 * | BY25FQ16ES   | 68 40 15 | 84 | 120 | 104 | 133 | 104  | CR b4, 1-bit   |
 * | BY25FQ32ES   | 68 40 16 | 88 | 133 | 104 | 133 | 104  | CR b4, 1-bit   |
 * | BY25FQ64ES   | 68 40 17 | 88 | 120 | 104 | 133 | 104  | CR b4, 1-bit   |
 * | BY25FQ128ES  | 68 40 18 | 88 | 133 | 104 | 133 | 104  | CR b4, 1-bit   |
 * | BY25FQ256ES  | 68 40 19 | 80 | 133 | 100 | 133 | 100  | CR b4:b3, 2-bit|
 * +--------------+----------+----+-----+-----+-----+------+----------------+
 *   MHz throughout; fC1 = DC=0 ceiling for EBH/BBH, fC2 = DC=1 ceiling, thr =
 *   fC1 (the clock above which the DC bit must be set). The DC bit is
 *   non-volatile. Frequencies are the 2.7V-3.6V guaranteed values.
 *
 * STR dummy cycles (Flash list rows 15-23):
 *   DMY (FREAD) = 8 on every part
 *   BBH DC=0 = 4, DC=1 = 8 on every part
 *   EBH DC=0 = 6 on every part;  DC=1 = 10 on 16ES / 64ES / 256ES, 8 on 32ES / 128ES
 *   (FL!C21 / E21), which therefore have their own entries.
 *   The dummy counts include the M7-0 mode bits (supplementary note 6), the same
 *   total that SPIC's RD_DUMMY_LENGTH counts and the ROM baseline uses.
 * DTR (NOT used by the table - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported
 *   on this chip", so .dtr stays zero). Raw figures for reference:
 *   fD 0DH: 16ES 84, 32ES 104, 64ES 84, 128ES 104, 256ES none (EDH only).
 *   DTR 2IO/4IO ceiling DC=0 / DC=1: 16ES 84/96, 32ES 84/104, 64ES 84/96,
 *   128ES 84/104, 256ES 72/104 (DC=10 and 11 also 104).
 *   DTR dummy 0DH = 6, BDH DC=0/1 = 6/10, EDH DC=0/1 = 8/12 (16ES, 64ES),
 *   8/10 (32ES, 128ES), 6/10 (256ES; DC=10/11: 14/18).
 *
 * QE CORRECTION - this entry used to be NOR_QE_SR1_BIT6, copied from amebad's
 * FlashClass3 (legacy). That is wrong for every part in the checklist: QE is
 * SR2 bit1 (Status Register!J19..J23), written alone with 31H (Flash list
 * B4..F4 = NOR_QE_SR2_BIT1_WR31). SR1 bit6 is BP4 (Status Register!E27..E31), so
 * the old setting wrote BP4 instead of QE, QE never came up and 4IO could not
 * start. Legacy ameba_flashcfg.c agrees with the checklist on every SoC that has
 * SR2 - 0x68 is FlashClass2 (SR2 bit1 + 31H) on:
 *   component/soc/usrcfg/RTL8720F/ameba_flashcfg.c:42
 *   component/soc/usrcfg/amebagreen2/ameba_flashcfg.c:42
 *   component/soc/usrcfg/amebadplus/ameba_flashcfg.c:56
 *   component/soc/usrcfg/RLE1509/ameba_flashcfg.c:42
 *   component/soc/usrcfg/amebalite/ameba_flashcfg.c:52
 *   component/soc/usrcfg/amebasmart/ameba_flashcfg.c:50
 * Only amebad (:50) and amebapro3 (:52) list FlashClass3; they are not new
 * strategy SoCs and are not touched here.
 *
 * ENTRIES - six entries cover the family:
 *   68 40 19  BY25FQ256ES, alone. Its Configure Register is laid out differently:
 *             bit4:bit3 = DC1:DC0 (2-bit), bit2 = WPS (OTP), bit1 = ADP, bit0 = ADS
 *             (read-only), and its CS# high time is longer (tSHSL 22).
 *   68 40 16  BY25FQ32ES and 68 40 18 BY25FQ128ES, one entry each (same figures). fC 133
 *             (FL!C9 / E9) and EBH DC=1 = 8 dummy up to 133 MHz (FL!C21 / E21), which
 *             differ from the other parts, so they are split out.
 *   68 40 15  BY25FQ16ES and 68 40 17 BY25FQ64ES, one entry each: fC 120 (FL!B9 / D9),
 *             EBH DC=1 is 10 dummy (FL!B21 / D21).
 *   68        any other BOYA part: clk_max 104 like every fallback entry.
 *
 * Open points:
 *   - 32ES / 128ES: the datasheet also has an EBH DC=1 10-dummy tier for 166 MHz
 *     ("Please contact BOYA", Flash list A61 notes 2 and 4). Not used: 8 dummy up to
 *     133 MHz is the figure the checklist gives.
 *   - 16ES / 64ES fC2 (EBH ceiling with DC=1, FL!B11/D11) is 133 in the 20261130
 *     checklist; earlier versions gave 104, below their fC = 120. Settled by BOYA, no
 *     open question left. The entries keep clk_max = fC = 120.
 *   - 256ES: the DC=0 ceiling is BBH 108 / EBH 100 (FL!F10). thr stays 100, the EBH
 *     figure, since one threshold serves both commands.
 *   - 128ES is a Rev 0.1 datasheet; re-check it once a final one exists.
 *
 * BY25FQ256ES specifics:
 *   - DC is 2-bit. Only 00 and 01 are used: 01 gives EBH 10 dummy up to 133 MHz.
 *     10 / 11 (EBH 14 / 18 dummy, 166 MHz) are above any SPIC clock. dc_bit points
 *     at DC0 (bit3), so the generic code toggles 00 <-> 01. DC1 (bit4) could have
 *     been left at 1 by other software, which would make the 1-bit model pick the
 *     wrong dummy; late_init() clears it. nor_sr_clear_bits() skips the write when
 *     the bit is already 0, so a normal boot writes nothing.
 *   - thr 100 (Flash list F10), not 104: DC=0 only reaches 100 MHz on this part.
 *   - WPS (bit2) is OTP. bp.wps points at it, and nor_flash_unlock_all() refuses
 *     when WPS is set (Individual Block Lock then governs); it never writes WPS.
 *   - ADP / ADS and 4-byte addressing: as for Zbit ZB25Q256A, this driver never
 *     touches addressing. ADP defaults to 0 and ADS follows it, so the part powers
 *     up in 3-byte mode like the ROM baseline expects.
 *   - DRV defaults to 00 = 100%; the other four parts default to 75% (Status
 *     Register!L15). The driver does not touch DRV.
 *
 * DC is non-volatile: it is written only when it differs from the wanted value,
 * so the non-volatile CR is not rewritten on every boot. Writing it twice during
 * boot is tracked in AMEBA-24.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain
 * READ (03H), which takes no dummy cycles; the checklist's DMY=8 belongs to FREAD
 * (0BH). A non-zero value would be written into FLASH_rd_dummy_cycle[Spic1IOBitMode],
 * the fallback mode of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - BOYA
 *
 * Checklist figures (Flash list rows 41-44): tCSS 5, tCSH 5, tSHSL_R / tSHSL_W
 * 20 (22 on 256ES).
 * Deliberately NOT used. Every entry keeps the common worst case that
 * flash_nor_get_cs_timing() reports for a part that states nothing: tCSS 10,
 * tCHSH 5, tSHSL 60 ns. These are the common worst case defaults of
 * nor_flash_get_cs_timing() (nor_flash_probe.c; tCSS 10 from GD25WQ64E / HW
 * recommendation) and are looser than every BOYA figure above, so they are safe;
 * the cost is only slightly longer CS setup / hold / high time. Same choice as
 * nor_flash_zbit.c: the table-driven change must not also change CS registers.
 * Switch to the checklist figures in a separate change if wanted.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - BOYA
 *   SR1 bit2..bit6 = BP0..BP4 (no TB / SEC)  -> bp_mask 0x7C
 *   SR1 bit7       = SRP0                    -> deliberately NOT in bp_mask
 *   SR2 bit0       = SRP1                    -> deliberately NOT in bp_mask
 *   SR2 bit6       = CMP                     -> cmp
 *   CR  bit2       = WPS on 256ES (OTP)      -> wps; the other parts have no
 *                    Individual Block Lock (Flash list B58..E58), bit2 is Rsv
 *
 * SRP0/SRP1 are excluded because 0b11 is PERMANENT LOCK - see the warning on
 * struct nor_bp_info. Used by nor_flash_unlock_all(), which no boot path calls.
 * -------------------------------------------------------------------------- */

/* Every BOYA entry shares these CS figures - see CS TIMING above. */
#define BOYA_CS_TIMING   { .setup_ns = 10, .hold_ns = 5, .cs_high_ns = 60 }

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops boya_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

static const char *const TAG = "NORFLASH";

/* Clear the DC1 half of the 2-bit DC field so that DC0 alone selects the profile.
 * Runs at boot clock 1IO, before the read mode is probed and calibrated. */
static void boya_by25fq256es_late_init(struct nor_flash_dev *dev)
{
	if (nor_sr_clear_bits(dev, NOR_CR, BIT(4)) != RTK_SUCCESS) {
		RTK_LOGE(TAG, "BY25FQ256ES DC1 clear fail\n");
	}
}

static const struct nor_ops boya_by25fq256es_ops = {
	.late_init = boya_by25fq256es_late_init,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_boya_devs[] = {
	/* BY25FQ256ES - 68 40 19. 2-bit DC in CR bit4:bit3, WPS (OTP) in bit2.
	 * Must stay ahead of the family entry. */
	{
		.name = "BOYA BY25FQ256ES",
		.id = NOR_ID(0x68, 0x40, 0x19),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(3) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_CR,  BIT(2) }
		},
		.cs = BOYA_CS_TIMING,
		.ops = &boya_by25fq256es_ops,
		.str = {
			.clk_threshold_hz = 100 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - .dtr stays zero */
	},

	/* BY25FQ32ES - 68 40 16. fC 133 (FL!C9), EBH DC=1 is 8 dummy
	 * (FL!C21). Must stay ahead of the family entry. */
	{
		.name = "BOYA BY25FQ32ES",
		.id = NOR_ID(0x68, 0x40, 0x16),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(4) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.cs = BOYA_CS_TIMING,
		.ops = &boya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 8 },
		},
		/* DTR not used - .dtr stays zero */
	},

	/* BY25FQ128ES - 68 40 18: same figures as 32ES (FL!E9 / E21). */
	{
		.name = "BOYA BY25FQ128ES",
		.id = NOR_ID(0x68, 0x40, 0x18),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(4) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.cs = BOYA_CS_TIMING,
		.ops = &boya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 8 },
		},
		/* DTR not used - .dtr stays zero */
	},

	/* BY25FQ16ES - 68 40 15. fC 120 (FL!B9), EBH DC=1 is 10 dummy (FL!B21).
	 * Must stay ahead of the family entry. */
	{
		.name = "BOYA BY25FQ16ES",
		.id = NOR_ID(0x68, 0x40, 0x15),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(4) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.cs = BOYA_CS_TIMING,
		.ops = &boya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 120 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - .dtr stays zero */
	},

	/* BY25FQ64ES - 68 40 17. fC 120 (FL!D9), EBH DC=1 is 10 dummy (FL!D21).
	 * Must stay ahead of the family entry. */
	{
		.name = "BOYA BY25FQ64ES",
		.id = NOR_ID(0x68, 0x40, 0x17),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(4) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.cs = BOYA_CS_TIMING,
		.ops = &boya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 120 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - .dtr stays zero */
	},

	/* Family entry: any other BOYA part. Every fallback is capped at 104 MHz; a part
	 * that needs more gets its own entry above. */
	{
		.name = "BOYA",
		.id = NOR_ID(0x68),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(4) },
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_SR_NONE, 0 }
		},
		.cs = BOYA_CS_TIMING,
		.ops = &boya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not used - .dtr stays zero */
	},
};
