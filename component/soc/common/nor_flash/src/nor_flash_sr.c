/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

/* ##########################################################################
 * # EVERY FUNCTION IN THIS FILE REQUIRES INTERRUPTS TO BE DISABLED.
 * #
 * # FLASH_RxCmd() / FLASH_SetStatus() put SPIC into user mode. While SPIC is
 * # in user mode XIP fetch does not work, so any interrupt whose handler lives
 * # in flash - which is every handler not explicitly placed in SRAM -
 * # hardfaults. The ROM helpers enter and leave user mode themselves but do
 * # NOT mask interrupts; that is the caller's job.
 * #
 * # Boot path: flash_highspeed_setup() holds irq_disable_save() across the
 * # whole sequence, so flash_nor_get_vendor() / _set_status_register() /
 * # _set_hpm_mode() are covered.
 * #
 * # Anywhere else (image2, tooling): the caller must use FLASH_Write_Lock() /
 * # FLASH_Write_Unlock(). Those additionally take IPC_SEM_FLASH, which a bare
 * # irq_disable_save() does not - on a dual-core part the other core can be
 * # executing from flash while this one holds SPIC in user mode.
 * ##########################################################################
 *
 * WHY EVERY FUNCTION HERE IS SRAM-RESIDENT
 *   Not for anything this file does - SPIC is never reprogrammed from here, and
 *   the only XIP-unavailable window is inside the ROM helpers, which are
 *   themselves FLASH_RAM_TEXT_SECTION.
 *
 *   It is one caller that forces it: nor_flash_set_dc() updates the device's DC
 *   bit through nor_sr_set_bits()/nor_sr_clear_bits() while SPIC may still be
 *   programmed for a read mode that was only just probed, and nor_flash_read_dc()
 *   reads it through nor_sr_read(). The retry loop itself calls none of them. The
 *   whole chain set_bits/clear_bits -> rmw -> read + write -> rd_cmd is reachable
 *   from there, which is why all six are marked rather than a subset.
 *
 * NOR_CMD_RD_CR / NOR_CMD_WR_CR come from nor_flash.h. This file assumes a
 * 1-byte CR; parts where it is wider must open-code the access in their own
 * hook - see nor_flash_mxic.c. */

/* Resolve the read opcode for a register, or 0 when unreachable. */
SRAMDRAM_ONLY_TEXT_SECTION
static u8 nor_sr_rd_cmd(struct nor_flash_dev *dev, u8 reg)
{
	FLASH_InitTypeDef *para = dev->para;

	switch (reg) {
	case NOR_SR1:
		return para->FLASH_cmd_rd_status;
	case NOR_SR2:
		/* Only when the strategy says SR2 exists. Falling back to the
		 * SR1 opcode here would silently return SR1's contents and a
		 * later read-modify-write would then write SR1's value into
		 * SR2. */
		return para->FLASH_Status2_exist ? para->FLASH_cmd_rd_status2 : 0;
	case NOR_CR:
		return NOR_CMD_RD_CR;
	default:
		return 0;
	}
}

/* Read one status register and sanity-check the result.
 *
 * FLASH_RxCmd() returns void, so a chip that does not answer cannot be
 * detected from its return value - the buffer simply keeps whatever the bus
 * left there. Two cheap checks catch the realistic failures:
 *
 *   1. 0xFF is what a floating bus reads back (MISO idle high, no device
 *      driving it). It is not a plausible status byte: it would claim BUSY
 *      and WEL set at once with every protection bit on, and no real CR reads
 *      all-ones either.
 *   2. BUSY set means a program/erase is still running, so the value is about
 *      to change and must not become the base of a read-modify-write. Checked
 *      for SR1 only - bit0 elsewhere is not BUSY but an unrelated bit such as
 *      GD's SRP1.
 *
 * NOTE 0x00 is deliberately NOT rejected. An unprotected, idle part reads SR1
 * as 0x00 (BUSY, WEL and all BP bits clear), which is the single most common
 * case on a fresh board - treating it as an error would break normal parts to
 * catch a bus stuck low.
 *
 * Reading twice and comparing was considered and rejected: two identical
 * garbage reads look exactly like two identical good reads on a stuck bus, so
 * it costs a transfer and proves nothing. */
SRAMDRAM_ONLY_TEXT_SECTION
int nor_sr_read(struct nor_flash_dev *dev, u8 reg, u8 *val)
{
	u8 cmd = nor_sr_rd_cmd(dev, reg);
	u8 tmp;

	if (cmd == 0 || val == NULL) {
		return RTK_FAIL;
	}

	dev->rx_cmd(cmd, 1, &tmp);

	if (tmp == 0xFF) {
		return RTK_FAIL;
	}

	if (reg == NOR_SR1 && (tmp & dev->para->FLASH_Busy_bit)) {
		return RTK_FAIL;
	}

	*val = tmp;
	return RTK_SUCCESS;
}

/* Write a register, preserving the other one when the two share a command.
 *
 * The awkward case is a strategy with wr_sr2 == 0: there SR1 and SR2 are
 * written by ONE 2-byte 0x01 command, so writing either register means
 * supplying both bytes. Reading the sibling back first is what keeps a QE
 * write from clearing the block-protection bits, and a protection write from
 * clearing QE.
 *
 * Callers never see this - that is the whole point of routing every SR
 * access through here. */
SRAMDRAM_ONLY_TEXT_SECTION
static int nor_sr_write(struct nor_flash_dev *dev, u8 reg, u8 val)
{
	FLASH_InitTypeDef *para = dev->para;
	u8 sr[2];

	switch (reg) {
	case NOR_SR1:
		if (para->FLASH_Status2_exist && para->FLASH_cmd_wr_status2 == 0) {
			/* 2-byte form: must carry the current SR2 along */
			sr[0] = val;
			if (nor_sr_read(dev, NOR_SR2, &sr[1]) != RTK_SUCCESS) {
				return RTK_FAIL;
			}
			dev->set_status(para->FLASH_cmd_wr_status, 2, sr);
		} else {
			dev->set_status(para->FLASH_cmd_wr_status, 1, &val);
		}
		return RTK_SUCCESS;

	case NOR_SR2:
		if (!para->FLASH_Status2_exist) {
			return RTK_FAIL;
		}
		if (para->FLASH_cmd_wr_status2 != 0) {
			/* SR2 has its own command (0x31 / 0x3E) */
			dev->set_status(para->FLASH_cmd_wr_status2, 1, &val);
		} else {
			/* 2-byte form: must carry the current SR1 along, or the
			 * protection bits are wiped */
			if (nor_sr_read(dev, NOR_SR1, &sr[0]) != RTK_SUCCESS) {
				return RTK_FAIL;
			}
			sr[1] = val;
			dev->set_status(para->FLASH_cmd_wr_status, 2, sr);
		}
		return RTK_SUCCESS;

	case NOR_CR:
		dev->set_status(NOR_CMD_WR_CR, 1, &val);
		return RTK_SUCCESS;

	default:
		return RTK_FAIL;
	}
}

/* Read-modify-write. Skipping the write when the value already matches keeps
 * these idempotent and avoids touching a chip that needs no change. */
SRAMDRAM_ONLY_TEXT_SECTION
static int nor_sr_rmw(struct nor_flash_dev *dev, u8 reg, u8 mask, u8 set)
{
	u8 old_val, new_val;

	/* No log in this file: it runs from SRAM while XIP may be down, and the format strings sit in flash rodata. */
	if (nor_sr_read(dev, reg, &old_val) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	new_val = set ? (old_val | mask) : (old_val & ~mask);
	if (new_val == old_val) {
		return RTK_SUCCESS;
	}

	if (nor_sr_write(dev, reg, new_val) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	/* The write command returns no status: read back so a bit the device did not
	 * take is reported instead of leaving SPIC and the flash disagreeing. */
	if (nor_sr_read(dev, reg, &old_val) != RTK_SUCCESS || ((old_val ^ new_val) & mask)) {
		return RTK_FAIL;
	}

	return RTK_SUCCESS;
}

SRAMDRAM_ONLY_TEXT_SECTION
int nor_sr_set_bits(struct nor_flash_dev *dev, u8 reg, u8 mask)
{
	return nor_sr_rmw(dev, reg, mask, 1);
}

SRAMDRAM_ONLY_TEXT_SECTION
int nor_sr_clear_bits(struct nor_flash_dev *dev, u8 reg, u8 mask)
{
	return nor_sr_rmw(dev, reg, mask, 0);
}
