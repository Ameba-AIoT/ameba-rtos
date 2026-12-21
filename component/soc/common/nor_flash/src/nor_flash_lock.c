/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

static const char *const TAG = "NORFLASH";

/* ==========================================================================
 * Block protection.
 *
 * Generic for every device: a vendor entry says only WHERE its protection bits
 * live (struct nor_bp_info) and all the arithmetic happens here once.
 *
 * SCOPE IS DELIBERATELY NARROW - whole-device unlock and a read-only query,
 * nothing else:
 *
 *   - There is no range lock(offset, len). It needs BP encoding, top/bottom
 *     selection and a feasibility check against the sector size, which is a few
 *     KB of code in the bootloader's very tight SRAM budget for something no
 *     production path calls. Linux needs it because it exports MTD to user
 *     space; we do not.
 *   - SRP0/SRP1 are never written. 0b11 is PERMANENT LOCK: the device can never
 *     be written again and there is no undo. Only ever clearing bits, and never
 *     including SRP in a mask, makes that state unreachable from this file.
 *   - Nothing here runs at boot. flash_nor_get_vendor() does not call it, so an
 *     ordinary boot cannot change a product's configured protection.
 *
 * ##########################################################################
 * # BOTH ENTRY POINTS REQUIRE INTERRUPTS TO BE DISABLED - see the warning
 * # block in nor_flash_sr.c. Unlike the boot path, these are normally reached
 * # from image2 with interrupts ON, so the caller MUST wrap them:
 * #
 * #     FLASH_Write_Lock();
 * #     ret = nor_flash_unlock_all();
 * #     FLASH_Write_Unlock();
 * #
 * # FLASH_Write_Lock() also takes IPC_SEM_FLASH, which matters on a dual-core
 * # part where the other core may be executing from flash.
 * ##########################################################################
 * ========================================================================== */

/* Read SR1 and report the BP bits, normalised to the device's mask.
 * Returns RTK_FAIL if SR1 is unreadable or the device declares no bp info. */
static int nor_bp_read(struct nor_flash_dev *dev, const struct nor_bp_info *bp, u8 *bp_bits)
{
	u8 sr1;

	if (bp->bp_mask == 0) {
		return RTK_FAIL;
	}

	if (nor_sr_read(dev, NOR_SR1, &sr1) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	*bp_bits = sr1 & bp->bp_mask;
	return RTK_SUCCESS;
}

int nor_flash_is_locked(struct nor_flash_dev *dev, u8 *locked)
{
	const struct nor_flash_desc *desc = dev->desc;
	u8 bp_bits;
	u8 cmp = 0;

	if (locked == NULL || desc == NULL) {
		return RTK_FAIL;
	}

	if (nor_bp_read(dev, &desc->bp, &bp_bits) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	/* CMP inverts what the BP bits mean, so BP == 0 with CMP set protects the
	 * complement of nothing, i.e. the entire device. Both have to be clear for
	 * the part to be genuinely writable. */
	if (desc->bp.cmp.reg != NOR_SR_NONE) {
		u8 val;

		if (nor_sr_read(dev, desc->bp.cmp.reg, &val) != RTK_SUCCESS) {
			return RTK_FAIL;
		}
		cmp = val & desc->bp.cmp.mask;
	}

	*locked = (bp_bits != 0 || cmp != 0) ? 1 : 0;
	return RTK_SUCCESS;
}

int nor_flash_unlock_all(struct nor_flash_dev *dev)
{
	const struct nor_flash_desc *desc = dev->desc;
	u8 bp_bits;
	u8 locked;

	if (desc == NULL || desc->bp.bp_mask == 0) {
		RTK_LOGE(TAG, "unlock: no bp info\n");
		return RTK_FAIL;
	}

	/* WPS switches the part from BP range protection to per-block protection.
	 * With it set, clearing BP unlocks nothing, and the blocks would have to be
	 * released individually with 0x39. Report that rather than return success
	 * on a device that is still protected. */
	if (desc->bp.wps.reg != NOR_SR_NONE) {
		u8 val;

		if (nor_sr_read(dev, desc->bp.wps.reg, &val) != RTK_SUCCESS) {
			return RTK_FAIL;
		}
		if (val & desc->bp.wps.mask) {
			RTK_LOGE(TAG, "unlock: WPS set\n");
			return RTK_FAIL;
		}
	}

	if (nor_bp_read(dev, &desc->bp, &bp_bits) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	/* Clear CMP first. Doing it the other way round would briefly leave BP == 0
	 * with CMP still set, which on a complement-capable part means "protect
	 * everything" - a worse state than where we started.
	 *
	 * Neither clear logs on failure: nor_sr_* is silent, the caller reports. */
	if (desc->bp.cmp.reg != NOR_SR_NONE) {
		if (nor_sr_clear_bits(dev, desc->bp.cmp.reg, desc->bp.cmp.mask) != RTK_SUCCESS) {
			return RTK_FAIL;
		}
	}

	/* nor_sr_clear_bits() is read-modify-write and only touches bp_mask, so
	 * SRP0 and everything else in SR1 keep their values. It also skips the
	 * write entirely when the bits are already clear. */
	if (nor_sr_clear_bits(dev, NOR_SR1, desc->bp.bp_mask) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	/* Verify, because a write to a protected status register can be silently
	 * ignored by the device - notably when SRP is configured and WP# is held
	 * low, where nothing reports an error but nothing changes either. */
	if (nor_flash_is_locked(dev, &locked) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	if (locked) {
		RTK_LOGE(TAG, "unlock fail, BP was %x, check SRP/WP#\n", bp_bits);
		return RTK_FAIL;
	}

	return RTK_SUCCESS;
}
