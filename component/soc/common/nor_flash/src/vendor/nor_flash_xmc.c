/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * XMC NOR flash devices (JEDEC manufacturer 0x20).
 *
 * 0x20 is shared with Micron, which is a different device class entirely
 * (different dummy cycles, chip-erase opcode and a volatile configuration
 * register). Micron is out of scope, so a Micron part fitted here would be
 * misidentified as XMC - same limitation as the legacy driver, where the Micron
 * entry sat commented out for this very reason. Distinguishing them needs more
 * than the manufacturer byte.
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
 * PARAMETERS - XMC
 *
 * Source: "XMC_SpiNor_Checklist 20261130.xlsx", sheets "Flash list" (FL, one
 * column per part: B..H) and "Status Register" (SR). "CMD compatibility" is still
 * "to be verified" (FL!B57..H57) and the AVL level "to be confirmed" (FL!B60..H60):
 * treat the figures as unconfirmed by the vendor.
 *
 * +------------+----------+-----+-----+-----+---------+------+---------------+
 * | CPN        | 9F ID    | fR  | fC  | fC1 | fC_DC3  | thr  | DC bits       |
 * +------------+----------+-----+-----+-----+---------+------+---------------+
 * | XM25QH32D  | 20 40 16 | 108 | 166 | 108 | 166     | 108  | CR b1:b0      |
 * | XM25QH64D  | 20 40 17 | 108 | 166 | 108 | 166     | 108  | CR b1:b0      |
 * | XM25QH64C  | 20 40 17 |  66 | 133 | 108 | 133     | 108  | CR b1:b0      |
 * | XM25QH128D | 20 40 18 | 108 | 166 | 108 | 166     | 108  | CR b1:b0      |
 * | XM25QH128C | 20 40 18 |  66 | 133 | 108 | 133     | 108  | CR b1:b0      |
 * | XM25QH512D | 20 40 20 | 108 | 166 | 108 | 166     | 108  | CR b4:b3      |
 * | XM25QW256C | 20 42 19 |  66 | 133 | 108 | 133     | 108  | CR b4:b3      |
 * +------------+----------+-----+-----+-----+---------+------+---------------+
 *   MHz throughout (FL!B8..H13); fC1 = DC=00 ceiling for EBH/BBH, thr = fC1
 *   (FL!B10..H10); fC166 needs 2.7-3.6V (2.3-2.7V: fC 133, fR 80; supplementary
 *   note 1, FL!A61). The DC bits are non-volatile (FL!B5..H5). CR = "SR3": read 15H,
 *   write 11H (SR!B11..C17).
 *
 * STR dummy cycles (FL!B15..H23), identical on all seven parts, clocks:
 *   DMY (FREAD) = 8
 *                 BBH           EBH
 *     DC=00       4             6      power-on default
 *     DC=01       8             4      only up to fC2 (108 on D parts, 54 on C parts)
 *     DC=10       4             8      108 MHz, no gain over DC=00
 *     DC=11       8             10     the only setting above 108 MHz
 *   The dummy counts include the mode bits, the same total that SPIC's
 *   RD_DUMMY_LENGTH counts and the ROM baseline uses (BBH 4 / EBH 6).
 * DTR (NOT used by the table - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported
 *   on this chip", so .dtr stays zero). Raw figures for reference (FL!B25..H39):
 *   fD 0DH 80 (QH32D / QH64D), 90 (QH128D / QH512D), none on the C parts;
 *   DTR dummy 0DH = 6, BDH DC=00/01/10/11 = 6/4/8/10, EDH = 8/4/6/10.
 *
 * DC ENCODING (for a future entry; none is set today) - the DC field is 2-bit, while
 * the table models one "DC bit". dc_bit would be the MASK of BOTH bits, so the generic
 * code sets and clears them together: HPM is DC=11, the default is DC=00. DC=01 and
 * DC=10 are never selected. Clearing both bits at boot also recovers a part left on
 * 01 / 10 by other software.
 * The bit position DIFFERS by part: CR bit1:bit0 on the QH 32/64/128 parts (CR
 * bit7..0 = HOLD/RST DRV1 DRV0 - - - DC1 DC0, SR!D11..K15), but bit4:bit3 on
 * XM25QH512D and XM25QW256C (SR!G16..H17), where bit1:bit0 are ADP / ADS - ADP is a
 * non-volatile POWER-UP 4-BYTE ADDRESS MODE bit. Writing the QH mask to such a part
 * would turn that on. So a DC entry must carry the exact 9F ID of a part from the
 * checklist, and the DC mask must NEVER be applied by prefix.
 *
 * DC bits are NON-VOLATILE: written only when the value differs from the wanted
 * one, so the non-volatile CR is not rewritten on every boot. Writing it twice
 * during boot is tracked in AMEBA-24.
 *
 * QE - SR2 bit1, written alone with 31H (SR!J21..J27, FL!B4..H4 =
 * NOR_QE_SR2_BIT1_WR31), used by the fallback entry too. The legacy FlashClass1 used
 * the 2-byte 01H form; 31H does not touch SR1. The checklist lists 31H on all seven
 * parts, so an unlisted XMC part is assumed to take it as well.
 *
 * ONE ENTRY ONLY - the fallback. No SoC runs a flash clock above 104 MHz, and 108 MHz
 * is the DC=00 ceiling of EVERY part in the checklist (FL!B10..H10), so no part needs
 * its DC bit set. The DC position / mask, the 9F ID conflicts and the per-part
 * ceilings above are recorded for the day a clock above 104 MHz is introduced: add
 * the per-ID entries ahead of the fallback then (exact IDs only, see DC ENCODING).
 *   20        every XMC (or Micron) part: default dummy profile (FREAD 8, BBH 4, EBH
 *             6, the DC=00 power-on values and the ROM-compatible ones), so the dummy
 *             counts are always set. No dc_bit, no threshold, no dummy_hpm: nothing is
 *             ever written to CR. clk_max 104 (the cap of every fallback entry, below the 108 DC=00 ceiling) makes nor_flash_check_clk() refuse a
 *             higher clock instead of running the default dummy count out of spec.
 *             QE is NOR_QE_SR2_BIT1_WR31 like every checklist part (FL!B4..H4).
 *
 * Also in the registers, not handled: DRV default 75% (SR!F11..F17), except
 * XM25QH128C which defaults to 25% (SR!E14, F14 = 1/1); ADP / ADS on QH512D and
 * QW256C (4-byte addressing, never touched here); HOLD/RST.
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain
 * READ (03H), which takes no dummy cycles; the checklist's DMY=8 belongs to FREAD
 * (0BH). A non-zero value would be written into FLASH_rd_dummy_cycle[Spic1IOBitMode],
 * the fallback mode of the read-mode switch, and break it.
 *
 * For a future per-ID entry, clk_max would be the checklist fC (FL row 9, ceiling of
 * every command except 03H), same rule as nor_flash_zbit.c and nor_flash_boya.c, and
 * the shared IDs (20 40 17 / 18) would take the lower of the two parts, 133.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - XMC
 *
 * Checklist figures (FL!B41..H44): tCSS 5, tCSH 5, tSHSL_R 7 (10 on XM25QH512D),
 * tSHSL_W 30.
 * Deliberately NOT used. Every entry keeps the common worst case that
 * flash_nor_get_cs_timing() reports for a part that states nothing: tCSS 10,
 * tCHSH 5, tSHSL 60 ns. These are the common worst case defaults of
 * nor_flash_get_cs_timing() (nor_flash_probe.c; tCSS 10 from GD25WQ64E / HW
 * recommendation) and are looser than every XMC figure above, so they are safe;
 * the cost is only slightly longer CS setup / hold / high time. Same choice as
 * nor_flash_zbit.c: the table-driven change must not also change CS registers.
 * Switch to the checklist figures in a separate change if wanted.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - XMC (SR!D21..K37) - recorded only, .bp is NOT set on the fallback
 * (the layout differs between parts, so unlock_all reports "layout unknown")
 *   SR1 bit2..bit6 = BP0..BP2 + TB + SEC on QH 32/64/128 (SR!D31..K35);
 *                    BP0..BP4 on XM25QH512D; BP0..BP3 + TB on XM25QW256C
 *                                                              -> bp_mask 0x7C
 *   SR1 bit7       = SRP0                -> deliberately NOT in bp_mask
 *   SR2 bit0       = SRP1 (SRL on QW256C) -> deliberately NOT in bp_mask
 *   SR2 bit6       = CMP                 -> cmp
 *   no WPS: no Individual Block Lock on any part (FL!B58..H58), CR bit2 is Rsv
 *                                                              -> wps NONE
 *
 * SRP0/SRP1 are excluded because 0b11 is PERMANENT LOCK - see the warning on
 * struct nor_bp_info. Used by nor_flash_unlock_all(), which no boot path calls.
 * -------------------------------------------------------------------------- */
/* CS figures of the XMC entry - see CS TIMING above. */
#define XMC_CS_TIMING   { .setup_ns = 10, .hold_ns = 5, .cs_high_ns = 60 }

/* No device-specific behaviour beyond the table data. */
static const struct nor_ops xmc_ops = {
	.init      = NULL,
	.late_init = NULL,
	.post_quad = NULL,
};

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_xmc_devs[] = {
	/* Every XMC part (or Micron, see the top of this file). QE as the checklist
	 * parts (31H), default dummy profile only: no dc_bit and no threshold, so CR is never
	 * written. clk_max 104, the cap of every fallback entry; the DC=00 ceiling shared by
	 * all checklist parts is 108 (FL!B10..H10). */
	{
		.name = "XMC",
		.id = NOR_ID(0x20),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.cs = XMC_CS_TIMING,
		.ops = &xmc_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
	},
};
