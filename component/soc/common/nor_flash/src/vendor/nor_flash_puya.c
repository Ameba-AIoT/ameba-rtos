/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * PUYA NOR flash devices.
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
 * DUMMY-CYCLE / HPM AND CS TIMING - PUYA
 *
 * Source: "puya_SpiNor_Checklist 20261015.xlsx", sheet "Flash list", filled in
 * by the vendor. Every frequency below is copied from it; the two dummy rows
 * noted as NOT VENDOR-FILLED are the exception and are called out as such.
 *
 * +-------------+----------+----+-----+-----+-----+------+------+-------------+
 * | CPN         | 9F ID    | fR | fC  | fC1 | fC2 | thr  | fD   | DC bit      |
 * +-------------+----------+----+-----+-----+-----+------+------+-------------+
 * | PY25Q16HB   | 85 20 15 | 55 | 133 | 104 | 133 | 104  | -    | CFG b1 vol  |
 * | PY25Q32HB   | 85 20 16 | 55 | 133 | 104 | 133 | 104  | -    | CFG b1 vol  |
 * | PY25Q64HA   | 85 20 17 | 80 | 133 | 104 | 133 | 104  |  80  | CFG b1 vol  |
 * | PY25Q64HA*  | 85 20 17 | 80 | 104 |  80 | 104 |  80  |  50  | CFG b1 vol  |
 * | PY25Q128HA  | 85 20 18 | 80 | 133 | 104 | 133 | 104  |  80  | CFG b1 vol  |
 * | PY25Q256HB  | 85 20 19 | 80 | 133 | 104 | 133 | 104  | 100  | CFG b3 vol  |
 * | PY25Q129HA  | 85 20 18 |104 | 200 | 133 | 200 | 133  | 133  | CFG b1 NV   |
 * +-------------+----------+----+-----+-----+-----+------+------+-------------+
 *   (*) the 2.3V-and-up grade of PY25Q64HA. MHz throughout; fC1 = DC=0 ceiling
 *   for EBH/BBH, fC2 = DC=1 ceiling, thr = DC_threshold (= fC1).
 *
 * P25Q32SH (85 60 16) is in the checklist but deliberately NOT in this table:
 * this SDK does not support it. Its own row warned that a 1-byte WRSR clears QE
 * on that part, which the generic SR path cannot express, so listing it would
 * have promised support the code does not deliver.
 *
 * STR dummy cycles, identical across the whole family:
 *   DMY (FREAD/DREAD/QREAD) = 8    BBH DC=0 = 4    BBH DC=1 = 8
 *                                  EBH DC=0 = 6    EBH DC=1 = 10
 * DTR dummy cycles (only on parts with an fD above):
 *   0DH = 6    BDH DC=0 = 6   BDH DC=1 = 6 or 8   EDH DC=0 = 8   EDH DC=1 = 10
 *
 * NOT VENDOR-FILLED: the per-part cells for "DMY (FREAD/DREAD/QREAD)" and
 * "DMY_4IO EBH DC=0" are blank in the sheet. The 8 and 6 above come from the
 * checklist's own instructions page ("Puya 全系固定=8", and 6 as the DMY_4IO
 * example), and 6 also matches the ROM baseline FLASH_DM_CYCLE_4IO. Confirm
 * both with the vendor rather than treating them as measured.
 *
 * All parts are 1-bit DC (DC bits = 1), so only the def/hpm pair is used; the
 * checklist's DC=0b10/0b11 columns are all N/A. struct nor_reg_bit can only
 * describe a single-bit DC field, so a future 2-bit-DC part (4 dummy tiers)
 * cannot be expressed by this table at all - it needs a data-model change, not
 * another entry.
 *
 * ID COLLISIONS - the JEDEC ID cannot tell these apart:
 *   85 20 17  PY25Q64HA (thr 104) vs its 2.3V grade (thr 80)  -> takes the slower, 80 MHz
 *   85 20 18  PY25Q128HA vs PY25Q129HA (thr 133)              -> PY25Q129HA, by decision:
 *             PY25Q128HA is no longer supported on RTL8720F. A board that still fits
 *             one would run between 104 and 133 MHz with DC=0 dummy counts past its
 *             DC=0 ceiling; at the default 100 MHz neither part reaches that.
 * For the 85 20 17 pair the slower value wins: the faster would leave the slower
 * part past its DC=0 ceiling with default dummy cycles, i.e. corrupt reads.
 *
 * PY25Q129HA's DC bit is NON-VOLATILE while every other part's is volatile. The DC
 * bit is written only when the clock goes above the 133 MHz threshold, and cleared
 * only if found set while the clock is at or below it (read first, written only when
 * different), so the non-volatile CR is not rewritten on every boot.
 *
 * PY25Q256HB is the one part whose DC bit is CFG bit3, not bit1 - hence its own
 * entry with a different dc_bit.
 *
 * CS TIMING
 *   Deliberately NOT the checklist figures (tCSS 5, tCSH 5, tSHSL 20/30 ns). The
 *   architecture change must not also change the CS registers, so every entry keeps
 *   the common worst case flash_nor_get_cs_timing() already reports for a part that
 *   states nothing: tCSS 10, tCHSH 5, tSHSL 60 ns. Switch the entries over to the
 *   checklist numbers in a separate change, once the other vendors' data is in.
 *
 * ALSO IN THE CONFIG REGISTER, not handled here (recorded so it is not lost):
 *   DLP  bit0 on PY25Q64HA/128HA/256HB/129HA - DTR data learning pattern, only
 *        relevant once a DTR mode is actually used.
 *   PREDRV bit4 on PY25Q129HA - the vendor recommends setting it above 104 MHz
 *        DTR / 133 MHz STR. That part is not individually addressable (it shares
 *        85 20 18), so there is nowhere correct to act on this yet.
 *   ADP/ADS bits on PY25Q256HB - 4-byte address mode. This driver never touches
 *        addressing: ROM boot sets FLASH_addr_phase_len from
 *        SYSCFG_OTP_SPICAddr4ByteEn() and nothing here reloads the template, so
 *        that setting simply stays. ADS is volatile with ADP defaulting to 0, so
 *        the part always powers up in 3-byte mode, matching ROM's default.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA in BOTH the STR and the DTR profiles, not
 * 8 and not the DTR checklist's 6. SPIC's 1IO auto-read uses plain READ (03H),
 * which takes no dummy cycles; the checklist's DMY=8 belongs to FREAD (0BH) and
 * its DMY_DTR=6 to DTR FREAD (0DH), neither of which SPIC issues for 1IO here.
 * Putting a non-zero value in rd_1io would be written into
 * FLASH_rd_dummy_cycle[Spic1IOBitMode] - the mode the read-mode switch falls
 * back to when everything else fails - and would break that fallback.
 *
 * NOTE ON DTR dummy_hpm: every .dtr below has clk_threshold_hz = 0, because the
 * checklist's DC_threshold_DTR row is empty for all parts (DC gives no DTR
 * speed-up on 64HA/128HA per its own note). With a zero threshold
 * nor_flash_apply_dc() always selects dummy_def, so the dummy_hpm values are
 * currently UNREACHABLE. They are kept because they are real vendor data and
 * become live the moment a threshold is filled in.
 * -------------------------------------------------------------------------- */

/* Protection-bit layout, identical on every part in the checklist's Status
 * Register sheet:
 *   SR1 bit2..bit6 = BP0..BP4          -> bp_mask 0x7C
 *   SR1 bit7       = SRP0              -> deliberately NOT in bp_mask
 *   SR2 bit0       = SRP1              -> deliberately NOT in bp_mask
 *   SR2 bit6       = CMP               -> cmp
 *   CR  bit2       = WPS               -> wps
 *
 * SRP0/SRP1 are excluded because 0b11 is PERMANENT LOCK - see the warning on
 * struct nor_bp_info. Only BP and CMP are ever cleared.
 *
 * Used by nor_flash_unlock_all(), which no boot path calls. */
#define PUYA_BP_INFO   { .bp_mask = 0x7C,                  \
		 .cmp = { NOR_SR2, BIT(6) },       \
		 .wps = { NOR_CR,  BIT(2) } }

/* Every PUYA entry shares these CS figures - see the CS TIMING note above. */
#define PUYA_CS_TIMING   { .setup_ns = 10, .hold_ns = 5, .cs_high_ns = 60 }

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops puya_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

#if defined(CONFIG_RTL8720F)
static const char *const TAG = "NORFLASH";

/* PY25Q32HB output driving on RTL8720F: CR DRV1 (bit6) = 0, DRV0 (bit5) = 1.
 *
 * The legacy driver writes these bits together with the DC bit in
 * flash_nor_set_hpm_mode(). Here they do not depend on clock or IO mode, so
 * late_init() is the place: it runs at boot clock 1IO, before the read mode is
 * probed and calibrated. The later DC write is a read-modify-write of the same
 * CR and the QE write goes to SR2 by 0x31, so neither undoes these bits.
 *
 * bit5 is set before bit6 is cleared, so the transient value is 0b11 rather
 * than 0b00. Each write is read back by nor_sr_*(). */
static void puya_py25q32hb_late_init(struct nor_flash_dev *dev)
{
	if (nor_sr_set_bits(dev, NOR_CR, BIT(5)) != RTK_SUCCESS ||
		nor_sr_clear_bits(dev, NOR_CR, BIT(6)) != RTK_SUCCESS) {
		RTK_LOGE(TAG, "PY25Q32HB drv set fail\n");
	}
}

static const struct nor_ops puya_py25q32hb_ops = {
	.late_init = puya_py25q32hb_late_init,
};
#define PUYA_PY25Q32HB_OPS	(&puya_py25q32hb_ops)
#else
#define PUYA_PY25Q32HB_OPS	(&puya_ops)
#endif

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_puya_devs[] = {
	/* PY25Q16HB - 85 20 15 */
	{
		.name = "PUYA PY25Q16HB",
		.id = NOR_ID(0x85, 0x20, 0x15),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(1) },
		.bp = PUYA_BP_INFO,
		.cs = PUYA_CS_TIMING,
		.ops = &puya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR unsupported on this part (fD = N/A) - .dtr stays zero */
	},

	/* PY25Q32HB - 85 20 16 */
	{
		.name = "PUYA PY25Q32HB",
		.id = NOR_ID(0x85, 0x20, 0x16),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(1) },
		.bp = PUYA_BP_INFO,
		.cs = PUYA_CS_TIMING,
		.ops = PUYA_PY25Q32HB_OPS,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR unsupported on this part (fD = N/A) - .dtr stays zero */
	},

	/* PY25Q64HA - 85 20 17. Threshold and ceiling are the 2.3V grade's, which
	 * shares this ID - see the ID COLLISIONS note above. */
	{
		.name = "PUYA PY25Q64HA",
		.id = NOR_ID(0x85, 0x20, 0x17),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(1) },
		.bp = PUYA_BP_INFO,
		.cs = PUYA_CS_TIMING,
		.ops = &puya_ops,
		.str = {
			.clk_threshold_hz = 80 * MHZ_TICK_CNT,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
#if defined(CONFIG_NOR_FLASH_DTR)
		.dtr = {
			.clk_threshold_hz = 0,                  /* fD2 == fD1, no tier change */
			.clk_max_hz       = 50 * MHZ_TICK_CNT,  /* 2.3V grade's fD */
			.dummy_def = { NOR_DUMMY_NA, NOR_DUMMY_NA, 6, NOR_DUMMY_NA, 8 },
			.dummy_hpm = { NOR_DUMMY_NA, NOR_DUMMY_NA, 6, NOR_DUMMY_NA, 10 },
		},
#endif
	},

	/* PY25Q129HA - 85 20 18. PY25Q128HA shares this ID but is no longer supported,
	 * so the ID is taken as a PY25Q129HA: DC threshold 133 MHz, ceiling 200 MHz.
	 * Its DC bit is NON-VOLATILE - see the note above the table. */
	{
		.name = "PUYA PY25Q129HA",
		.id = NOR_ID(0x85, 0x20, 0x18),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(1) },
		.bp = PUYA_BP_INFO,
		.cs = PUYA_CS_TIMING,
		.ops = &puya_ops,
		.str = {
			.clk_threshold_hz = 133 * MHZ_TICK_CNT,
			.clk_max_hz       = 200 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
#if defined(CONFIG_NOR_FLASH_DTR)
		.dtr = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, NOR_DUMMY_NA, 6, NOR_DUMMY_NA, 8 },
			.dummy_hpm = { NOR_DUMMY_NA, NOR_DUMMY_NA, 8, NOR_DUMMY_NA, 10 },
		},
#endif
	},

	/* PY25Q256HB - 85 20 19. The only part whose DC bit is CFG bit3. */
	{
		.name = "PUYA PY25Q256HB",
		.id = NOR_ID(0x85, 0x20, 0x19),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(3) },
		.bp = PUYA_BP_INFO,
		.cs = PUYA_CS_TIMING,
		.ops = &puya_ops,
		.str = {
			.clk_threshold_hz = 104 * MHZ_TICK_CNT,
			.clk_max_hz       = 133 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
#if defined(CONFIG_NOR_FLASH_DTR)
		.dtr = {
			.clk_threshold_hz = 80 * MHZ_TICK_CNT,
			.clk_max_hz       = 100 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, NOR_DUMMY_NA, 6, NOR_DUMMY_NA, 8 },
			.dummy_hpm = { NOR_DUMMY_NA, NOR_DUMMY_NA, 8, NOR_DUMMY_NA, 10 },
		},
#endif
	},

	/* Family catch-all for any PUYA part not listed above. Uses the figures
	 * every part in the checklist agrees on, with the most conservative
	 * threshold seen (80 MHz), so an unlisted part is driven within spec. */
	{
		.name = "PUYA",
		.id = NOR_ID(0x85),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.dc_bit = { NOR_CR, BIT(1) },
		.bp = PUYA_BP_INFO,
		.cs = PUYA_CS_TIMING,
		.ops = &puya_ops,
		.str = {
			.clk_threshold_hz = 80 * MHZ_TICK_CNT,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
			.dummy_hpm = { NOR_DUMMY_NA, 8, 8, 8, 10 },
		},
		/* DTR not assumed for an unknown part - .dtr stays zero */
	},
};
