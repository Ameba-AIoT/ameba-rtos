/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

static const char *const TAG = "FLASH";

/* RAM copy of the STR fields the retry path reads - see nor_flash_hpm_cache_fill().
 * flash_nor_set_hpm_mode() runs again after a failed read-mode probe, when SPIC is in
 * the failed mode and the XIP-resident device table cannot be read reliably. */

/* ==========================================================================
 * High Performance Mode: dummy cycles and the DC bit.
 *
 * Generic for every device, like nor_flash_lock.c: a vendor entry states only
 * its clock window, the two dummy-cycle profiles and where its DC bit lives
 * (struct nor_dummy_cfg + dc_bit), and the arithmetic happens here once.
 *
 * WHY THIS IS NOT PART OF flash_nor_get_vendor()
 *   The threshold comparison needs the ACTUAL SPIC clock, which only the caller
 *   knows - it is chosen by the SOC layer's PLL setup, after the device has been
 *   identified. Passing a clock into a probe function would be the wrong shape,
 *   so the calibration flow calls this when it has the number.
 *
 * WHICH FUNCTIONS HERE MUST BE SRAM-RESIDENT, AND WHY ONLY THOSE
 *   Nothing in this file touches SPIC: it writes flash_init_para (plain memory)
 *   and issues commands through the ROM helpers, which are themselves
 *   FLASH_RAM_TEXT_SECTION and manage user mode on their own. So the section is
 *   never about what the code does - only about WHERE IT IS CALLED FROM.
 *
 *   flash_nor_set_hpm_mode() -> nor_flash_set_default_dummy() is called from
 *   inside flash_rx_mode_switch()'s fallback loop. On the second and later
 *   iterations SPIC is still programmed for the read mode that just failed to
 *   verify, so XIP fetch is unreliable and every instruction on that path must
 *   already be in SRAM. It is why the legacy driver marked its own
 *   flash_nor_set_hpm_mode() the same way.
 *
 *   nor_flash_set_dc() is also SRAM-resident: between the DC write and the
 *   init() that follows it the device and SPIC disagree on the dummy count, so
 *   an XIP fetch in that window would mis-sample.
 *
 *   nor_flash_quad_enable() does NOT need it: flash_highspeed_setup() calls it
 *   via flash_nor_set_status_register() BEFORE flash_rx_mode_switch(), while SPIC
 *   still runs the ROM's 1IO auto-read setup and XIP works normally.
 *
 * WHY BOTH SIDES MOVE TOGETHER
 *   The DC bit is not an enable - it selects which timing the DEVICE expects.
 *   Raising SPIC's dummy count without setting it, or setting it without raising
 *   the count, mis-samples every read. This file is the only place that touches
 *   either, so they cannot drift apart.
 * ========================================================================== */

/* Pick one mode's dummy count out of a profile.
 *
 * A switch rather than an offset table, for readability: the whole array is
 * written on every call anyway, so this runs five times per call and the
 * difference does not matter. The Spic*BitMode values are plain defines, so a
 * missing case falls to default and returns rd_1io - add new modes here as well
 * as to struct nor_dummy_set. */
SRAMDRAM_ONLY_TEXT_SECTION
static u8 nor_hpm_dummy_for(const struct nor_dummy_set *d, u32 mode)
{
	switch (mode) {
	case Spic2OBitMode:
		return d->rd_2o;
	case Spic2IOBitMode:
		return d->rd_2io;
	case Spic4OBitMode:
		return d->rd_4o;
	case Spic4IOBitMode:
		return d->rd_4io;
	default:
		return d->rd_1io;
	}
}

void nor_flash_hpm_cache_fill(struct nor_flash_dev *dev)
{
	const struct nor_flash_desc *desc = dev->desc;

	dev->str.clk_threshold_hz = desc->str.clk_threshold_hz;
	dev->str.clk_max_hz = desc->str.clk_max_hz;
	dev->str.dummy_def = desc->str.dummy_def;
	dev->str.dummy_hpm = desc->str.dummy_hpm;
	dev->str.dc_bit = desc->dc_bit;
	dev->str.valid = (desc->str.clk_threshold_hz != 0 || desc->str.clk_max_hz != 0);
	dev->str.hpm = 0;
}

/* Load one profile's dummy cycles into flash_init_para for every characterised
 * mode. FLASH_Init() copies them into SPIC. */
SRAMDRAM_ONLY_TEXT_SECTION
static void nor_flash_load_dummy(struct nor_flash_dev *dev, const struct nor_dummy_set *set)
{
	u32 mode;
	u8 dummy;

	for (mode = Spic1IOBitMode; mode <= Spic4IOBitMode; mode++) {
		dummy = nor_hpm_dummy_for(set, mode);
		if (dummy != NOR_DUMMY_NA) {
			dev->para->FLASH_rd_dummy_cycle[mode] = dummy;
		}
	}
}

/* Read the DC bit once, at identification time: str.hpm then says which dummy
 * profile the device expects right now. Read only, never writes. SPIC is still on
 * the ROM's 1IO setup here, which has no dummy cycles and so reads correctly
 * whatever the DC bit is. A read failure counts as DC=0. */
void nor_flash_read_dc(struct nor_flash_dev *dev)
{
	u8 val;

	dev->str.hpm = 0;

	if (!dev->str.valid || dev->str.dc_bit.reg == NOR_SR_NONE) {
		return;
	}

	if (nor_sr_read(dev, dev->str.dc_bit.reg, &val) == RTK_SUCCESS) {
		dev->str.hpm = (val & dev->str.dc_bit.mask) ? 1 : 0;
	}
}

/* Load the dummy cycles of the profile the device is in (str.hpm); no register
 * access. Does nothing for a part that was never characterised. */
SRAMDRAM_ONLY_TEXT_SECTION
static void nor_flash_load_current_dummy(struct nor_flash_dev *dev)
{
	if (!dev->str.valid) {
		return;
	}

	nor_flash_load_dummy(dev, dev->str.hpm ? &dev->str.dummy_hpm : &dev->str.dummy_def);
}

/* Bring the DC bit and the dummy profile in line with flash_clk, called from
 * flash_handshake_highspeed() / flash_calibration_highspeed() just before the
 * clock is raised. Above the DC=0 limit the bit is set, otherwise cleared. When
 * the device is already in the target profile nothing is read, written or
 * re-initialised, so a non-volatile DC bit is written at most once in its life
 * per direction. A failure is not rolled back: DC and the dummy count are then
 * still consistent with each other and the caller stays on the boot clock. */
SRAMDRAM_ONLY_TEXT_SECTION
static int nor_flash_apply_dc_str(struct nor_flash_dev *dev, u32 flash_clk)
{
	u8 want_hpm;
	int ret;

	if (!dev->str.valid) {
		return RTK_SUCCESS;
	}

	want_hpm = (dev->str.clk_threshold_hz != 0 && flash_clk > dev->str.clk_threshold_hz) ? 1 : 0;

	if (dev->str.dc_bit.reg == NOR_SR_NONE) {
		return want_hpm ? RTK_FAIL : RTK_SUCCESS;
	}

	if (want_hpm == dev->str.hpm) {
		return RTK_SUCCESS;
	}

	ret = want_hpm ? nor_sr_set_bits(dev, dev->str.dc_bit.reg, dev->str.dc_bit.mask)
		  : nor_sr_clear_bits(dev, dev->str.dc_bit.reg, dev->str.dc_bit.mask);
	if (ret != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	dev->str.hpm = want_hpm;
	nor_flash_load_current_dummy(dev);
	dev->init(dev->para->FLASH_cur_bitmode);

	return RTK_SUCCESS;
}

int nor_flash_check_clk(struct nor_flash_dev *dev, u32 flash_clk)
{
	if (!dev->str.valid || flash_clk == 0) {
		return RTK_SUCCESS;
	}

	if (dev->str.clk_max_hz != 0 && flash_clk > dev->str.clk_max_hz) {
		RTK_LOGE(TAG, "clk %d over max %d\n", flash_clk, dev->str.clk_max_hz);
		return RTK_FAIL;
	}

	/* Above the threshold the part needs its DC bit, which it must have. */
	if (dev->str.clk_threshold_hz != 0 && flash_clk > dev->str.clk_threshold_hz && dev->str.dc_bit.reg == NOR_SR_NONE) {
		RTK_LOGE(TAG, "clk %d over %d, no DC bit\n", flash_clk, dev->str.clk_threshold_hz);
		return RTK_FAIL;
	}

	RTK_LOGI(TAG, "clk %d, hpm %d\n", flash_clk, dev->str.clk_threshold_hz != 0 && flash_clk > dev->str.clk_threshold_hz);
	return RTK_SUCCESS;
}

#if defined(CONFIG_NOR_FLASH_DTR)
/* DTR path. Reads the XIP device table directly, so it must not be used from the
 * boot retry loop; it is for callers that change rate after boot. */
static int nor_flash_apply_dtr(struct nor_flash_dev *dev, u32 clk_hz)
{
	const struct nor_flash_desc *desc = dev->desc;
	const struct nor_dummy_cfg *cfg = &desc->dtr;
	const struct nor_dummy_set *set;
	u32 mode;
	u8 hpm;
	u8 dummy;

	/* Must stay &&: a zero threshold with a non-zero ceiling is a valid entry
	 * meaning "no HPM tier, but there is a speed limit". */
	if (cfg->clk_max_hz == 0 && cfg->clk_threshold_hz == 0) {
		return RTK_FAIL;
	}

	hpm = (cfg->clk_threshold_hz != 0 && clk_hz > cfg->clk_threshold_hz) ? 1 : 0;
	set = hpm ? &cfg->dummy_hpm : &cfg->dummy_def;

	for (mode = Spic1IOBitMode; mode <= Spic4IOBitMode; mode++) {
		dummy = nor_hpm_dummy_for(set, mode);
		if (dummy != NOR_DUMMY_NA) {
			dev->para->FLASH_rd_dummy_cycle[mode] = dummy;
		}
	}

	if (desc->dc_bit.reg == NOR_SR_NONE) {
		return RTK_SUCCESS;
	}

	return hpm ? nor_sr_set_bits(dev, desc->dc_bit.reg, desc->dc_bit.mask)
		   : nor_sr_clear_bits(dev, desc->dc_bit.reg, desc->dc_bit.mask);
}
#endif

int nor_flash_apply_dc(struct nor_flash_dev *dev, enum nor_rate rate, u32 clk_hz)
{
	if (dev->desc == NULL) {
		return RTK_FAIL;
	}

	if (rate == NOR_RATE_STR) {
		/* Never characterised: nothing to apply */
		if (!dev->str.valid) {
			return RTK_FAIL;
		}
		return nor_flash_apply_dc_str(dev, clk_hz);
	}

#if defined(CONFIG_NOR_FLASH_DTR)
	return nor_flash_apply_dtr(dev, clk_hz);
#else
	RTK_LOGE(TAG, "DTR off in config\n");
	return RTK_FAIL;
#endif
}

int nor_flash_quad_enable(struct nor_flash_dev *dev)
{
	const struct nor_flash_desc *desc = dev->desc;
	struct nor_reg_bit qe;

	/* NULL means flash_nor_get_vendor() has not run yet - a call-order error, not
	 * an unknown device: an unmatched ID yields nor_flash_generic_dev, whose
	 * strategy does set QE. That fallback is the whole reason an unlisted part
	 * still comes up in quad. */
	if (desc == NULL) {
		return RTK_FAIL;
	}

	/* The QE location comes from flash_init_para, which the strategy has already
	 * programmed - see nor_flash_qe_bit(). */
	if (nor_flash_qe_bit(dev, &qe) != RTK_SUCCESS) {
		return RTK_FAIL;
	}

	/* No QE bit is a valid configuration, not a failure: NOR_QE_NONE parts are
	 * quad-capable out of reset. Still run post_quad() - a device may have state
	 * to restore regardless of whether a QE write happened. */
	if (qe.reg != NOR_SR_NONE) {
		/* The generic device only guesses that QE is in SR2: probe SR2 first, and
		 * a 0xFF answer (no such register) leaves the part on 1IO/2IO rather than
		 * writing a status register at a guessed position. */
		if (desc == &nor_flash_generic_dev && qe.reg == NOR_SR2) {
			u8 sr2;

			if (nor_sr_read(dev, NOR_SR2, &sr2) != RTK_SUCCESS) {
				RTK_LOGW(TAG, "generic: no SR2, skip QE\n");
				return RTK_FAIL;
			}
		}

		/* Read-modify-write through the generic SR path, which preserves the
		 * sibling register and skips the write when QE is already set. */
		if (nor_sr_set_bits(dev, qe.reg, qe.mask) != RTK_SUCCESS) {
			return RTK_FAIL;
		}
	}

	/* Device state that a QE write can disturb, repaired after the fact rather
	 * than folded into the write above - see struct nor_ops. */
	if (desc->ops != NULL && desc->ops->post_quad != NULL) {
		desc->ops->post_quad(dev);
	}

	return RTK_SUCCESS;
}

/* ==========================================================================
 * The boot-flow steps ameba_flashclk.c reaches through the flash_nor_*() wrappers.
 *
 * nor_flash_read_dc() runs once from flash_nor_get_vendor(), before any read
 * mode is probed, and records which profile the device is in.
 *
 * nor_flash_set_default_dummy() is called ONCE PER ATTEMPT inside the read-mode
 * fallback loop, before each init(spic_mode). It only copies that profile's dummy
 * cycles into flash_init_para and touches no register. Every mode the part
 * characterises is programmed at once, since FLASH_SetSpiMode() reads the whole
 * array and the loop may land on any entry.
 *
 * nor_flash_set_dc() is called once before the clock is raised and moves the DC
 * bit and the profile to the one the target clock needs, if it is not there yet.
 * ========================================================================== */
SRAMDRAM_ONLY_TEXT_SECTION
void nor_flash_set_default_dummy(struct nor_flash_dev *dev)
{
	nor_flash_load_current_dummy(dev);
}

SRAMDRAM_ONLY_TEXT_SECTION
int nor_flash_set_dc(struct nor_flash_dev *dev, u32 flash_clk)
{
	return nor_flash_apply_dc_str(dev, flash_clk);
}
