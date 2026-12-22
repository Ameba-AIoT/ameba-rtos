/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ============================================================================
 * Winbond NOR flash devices.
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
 * PARAMETERS - Winbond
 *
 * Source: "WINBOND_SpiNor_Checklist 20261123_update.xlsx",
 * sheets "Flash list" (FL) and "Status Register" (SR): W25Q32/64/128/256JV,
 * W25Q33/64/12/25RV and W25Q16RL. The RV and RL data is marked preliminary
 * (FL!F48..J48 "to be confirmed"); the JV rows are "Pass" (FL!B48..E48).
 *
 * +-------------+----------------+----+-----+-----+--------------------------+
 * | CPN         | 9F ID (-Q / -M)| fR | fC  | fC1 | DC                       |
 * +-------------+----------------+----+-----+-----+--------------------------+
 * | W25Q32JV    | EF 40 16/70 16 | 50 | 133 | 133 | none, dummy fixed        |
 * | W25Q64JV    | EF 40 17/70 17 | 50 | 133 | 133 | none                     |
 * | W25Q128JV   | EF 40 18/70 18 | 50 | 133 | 133 | none                     |
 * | W25Q256JV   | EF 40 19/70 19 | 50 | 133 | 133 | none                     |
 * | W25Q33RV    | EF 40 16/70 16 | 84 | 166 | 133 | C0H, P[6:4]; fC2 166     |
 * | W25Q64RV    | EF 40 17/70 17 | 84 | 166 | 133 | C0H, P[6:4]; fC2 166     |
 * | W25Q12RV    | EF 40 18/70 18 | 84 | 166 | 133 | C0H, P[6:4]; fC2 166     |
 * | W25Q25RV    | EF 40 19/70 19 | 84 | 133 | 104 | C0H, P[6:4]; fC2 133     |
 * | W25Q16RL    | EF 40 15/70 15 | 84 | 166 | 133 | C0H, P[6:4]; fC2 166     |
 * +-------------+----------------+----+-----+-----+--------------------------+
 *   MHz throughout (FL!B8..J12); fC1 = the ceiling of EBH/BBH with the default dummy.
 *
 * STR dummy cycles with the default setting, identical on every part
 * (FL!B14..J17): DMY (FREAD) 8, BBH 4, EBH 6. The RV / RL parts take 16 for EBH at the
 * higher setting (FL!F18..J18); the JV parts have none (N/A).
 * DTR (-M parts): not used - every SoC's CONFIG_NOR_FLASH_DTR is "Not supported on this
 *   chip", so .dtr stays zero. The 20261123 checklist no longer carries DTR figures.
 *
 * NO DC BIT IS SET: Winbond has NO dc_bit in a status or configuration register. The
 * JV parts have no DC setting at all (SR!L11..L14); the RV / RL parts set it with
 * command C0H into the Read Parameter Register (FL!F5..J5), a command this table
 * cannot issue - the table only models a bit in SR1 / SR2 / CR. Besides, no SoC runs a
 * flash clock above 104 MHz, and the default-dummy ceiling is 133 MHz (104 MHz on W25Q25RV, FL!B10..J10).
 * So the entry carries only the default profile { NA, 8, 4, 8, 6 } with clk_max 104, no
 * threshold, no dummy_hpm. The RV datasheet agrees: C0H only changes EBH / ECH, and the
 * default 6 dummy reaches 104 MHz for 4 byte aligned reads (Rev E, 7.6 and 6.4.50).
 *
 * ONE ENTRY covers the whole family, because the JV and RV parts SHARE their 9F IDs
 * (EF 40 16..19) and only SFDP tells them apart, so nothing that differs between them
 * can be keyed on the ID. fC 133 / 166 (FL!B9..J9) is not used: it would need the RV DC
 * setting above.
 *
 * W25Q25RV (EF 40 19) shares its ID with W25Q256JV. Its 104 MHz holds for reads whose start
 * address is 4 byte aligned; for any start address the RV datasheet gives 66 MHz (Rev E,
 * 7.6, "Aligned" / "Any"). SPIC always issues 4 byte aligned reads, so 104 applies.
 * W25Q25RV is a preliminary datasheet; re-check once Winbond releases the final one.
 *
 * QE - NOR_QE_SR2_BIT1_WR31: QE in SR2 bit1, written alone with 31H. The RV datasheet
 * (W25Q33_64_12_25_51_01_02RV-DTR Rev E, tables 6.2 / 6.3 and 6.4.5) defines 01H as S7-S0
 * only and 31H as S15-S8, so the 2-byte 01H of the legacy FlashClass1 form is not a
 * documented RV write. JV accepts 31H as well (SR!C23..C26), and the checklist now lists
 * "31H/01H" for every RV / RL row too (SR!C27..C30) - it used to say 01H only for W25Q33RV,
 * which the Rev E datasheet never supported.
 * QE is fixed at 1 on the -Q and -N parts and programmable (0) on -M; nor_sr_rmw() skips
 * the write when QE already reads 1.
 *
 * Also in the registers, not handled: DRV (default 25% on JV, 50% on RV / RL),
 * ADP / ADS on W25Q256JV and W25Q25RV (4-byte addressing, never touched here),
 * WPS (CR bit2).
 *
 * NOTE ON 1IO: rd_1io is NOR_DUMMY_NA, not 8. SPIC's 1IO auto-read uses plain
 * READ (03H), which takes no dummy cycles; the checklist's DMY=8 belongs to FREAD
 * (0BH). A non-zero value would be written into FLASH_rd_dummy_cycle[Spic1IOBitMode],
 * the fallback mode of the read-mode switch, and break it.
 * -------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 * CS TIMING - Winbond
 *
 * Checklist figures (FL!B31..J34): tSHSL_R 10, tSHSL_W 50, tCSS 3 (4 on W25Q33RV / 64RV /
 * 12RV / 25RV, 5 on W25Q16RL), tCSH 3.
 * Deliberately NOT used: the entry keeps the common worst case that
 * flash_nor_get_cs_timing() reports for a part that states nothing: tCSS 10, tCHSH 5,
 * tSHSL 60 ns. That is looser than all of them and safe; the cost is only slightly
 * longer CS setup / hold / high time. Same choice as nor_flash_zbit.c: the table-driven
 * change must not also change CS registers.
 * -------------------------------------------------------------------------- */

/* CS figures of the Winbond entry - see CS TIMING above. */
#define WINBOND_CS_TIMING   { .setup_ns = 10, .hold_ns = 5, .cs_high_ns = 60 }

/* ----------------------------------------------------------------------------
 * Operations - Winbond
 *
 * Every entry below points at this one struct even though all its members are
 * NULL, so the hook-up exists the moment a member is needed: filling in e.g.
 * a hook becomes a one-line edit here instead of also touching each entry.
 *
 * A NULL member means "nothing device-specific" and the caller falls back to
 * its own default - see struct nor_ops in nor_flash.h. CS timing and the dummy
 * cycle profiles are plain table data on each entry, not ops members.
 * -------------------------------------------------------------------------- */
static const struct nor_ops winbond_ops = {
	.init      = NULL,   /* ROM template already covers every opcode */
	.late_init = NULL,   /* no private device state to establish */
	.post_quad = NULL,   /* QE write disturbs nothing on this part */
};
/* ----------------------------------------------------------------------------
 * BLOCK PROTECTION - Winbond (SR!D35..K43, E23..E31, I11..I19)
 *   SR1 bit2..bit6 = BP0..BP2 + TB + SEC on JV (32/64/128), RV (33/64/12) and RL;
 *                    BP0..BP3 + TB on W25Q256JV and W25Q25RV          -> bp_mask 0x7C
 *   SR1 bit7 SRP and SR2 bit0 SRL are NOT in bp_mask: 0b11 is PERMANENT LOCK - see
 *     the warning on struct nor_bp_info
 *   SR2 bit6 = CMP -> cmp
 *   CR  bit2 = WPS -> wps (Reserved on W25Q16RL, which has no Individual Block Lock;
 *     reads 0 there, and nor_flash_unlock_all() only ever reads it)
 *
 * Used by nor_flash_unlock_all(), which no boot path calls.
 * -------------------------------------------------------------------------- */

NOR_FLASH_TABLE
static const struct nor_flash_desc nor_winbond_devs[] = {
	/* Legacy FlashClass1 - this is the ROM default template's own vendor. One entry
	 * for the whole family, see PARAMETERS: EF 40 xx (-Q) and EF 70 xx (-M). */
	{
		.name = "Winbond",
		.id = NOR_ID(0xEF),
		.qe = NOR_QE_SR2_BIT1_WR31,
		.bp = {
			.bp_mask = 0x7C,
			.cmp = { NOR_SR2, BIT(6) },
			.wps = { NOR_CR, BIT(2) }
		},
		.cs = WINBOND_CS_TIMING,
		.ops = &winbond_ops,
		.str = {
			.clk_threshold_hz = 0,
			.clk_max_hz       = 104 * MHZ_TICK_CNT,
			.dummy_def = { NOR_DUMMY_NA, 8, 4, 8, 6 },
		},
		/* DTR not used - .dtr stays zero */
	},
};
