/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

static const char *const TAG = "FLASH";



/* ==========================================================================
 * Strategy-based replacement for the FlashClass half of ameba_nor_flash.c.
 *
 * This file provides the SAME FOUR SYMBOLS as the legacy ameba_nor_flash.c -
 * flash_nor_get_vendor(), flash_nor_set_qe_register(),
 * flash_nor_get_chip_info() and flash_nor_set_hpm_mode() - with identical
 * signatures. ameba_flashclk.c, its header and the floader build therefore need
 * no modification; only which .c is compiled changes.
 *
 * What is different is underneath:
 *
 *   legacy                          this file
 *   ------                          ---------
 *   Flash_AVL[] + flash_class       per-vendor tables in a linker section
 *   switch on flash_class           one named strategy per table entry
 *   sta_mask, whole-byte SR write   read-modify-write, siblings preserved
 *   assert_param(0) on unknown ID   warn and keep the ROM default
 *   4IO dummy hardcoded 0xA         per-device, per-mode dummy profiles
 *   PUYA DC bit by flash_id == 0x85 per-device dc_bit (reg, mask)
 *
 * Division of labour with ameba_flashclk.c is UNCHANGED and deliberate: that
 * file owns SPIC clock, handshake and the read-mode calibration loop; this one
 * owns the flash chip. Nothing here touches the PLL or SPIC timing registers.
 * ========================================================================== */

/* --------------------------------------------------------------------------
 * Device identification.
 *
 * Entries live in per-vendor .c files and are collected by the linker into
 * .nor.flash.table.data, so adding a device means editing one vendor file -
 * no central table, no registration, no end marker.
 *
 * Matching is variable-length prefix, first match wins, in section order.
 * Section order across .o files follows LINK order, not source order, which
 * is why entries sharing an ID prefix must stay in one file. See the ordering
 * comment at the top of every vendor file.
 *
 * Never returns NULL: a JEDEC ID that matches no vendor entry falls back to
 * nor_flash_generic_dev, so every caller downstream always has a device. See
 * nor_flash_generic.c for what that entry assumes and why it is safe.
 * -------------------------------------------------------------------------- */
static const struct nor_flash_desc *nor_flash_match(const u8 *id)
{
	const struct nor_flash_desc *dev = (const struct nor_flash_desc *)__nor_flash_table_start__;
	u32 count = (__nor_flash_table_end__ - __nor_flash_table_start__) / sizeof(struct nor_flash_desc);
	u32 i;

	for (i = 0; i < count; i++) {
		/* Guard the read: a malformed entry must not walk off the ID
		 * buffer, which only ever holds NOR_MAX_ID_LEN bytes. */
		if (dev[i].id.len == 0 || dev[i].id.len > NOR_MAX_ID_LEN) {
			continue;
		}

		if (_memcmp((void *)dev[i].id.bytes, (void *)id, dev[i].id.len) == 0) {
			return &dev[i];
		}
	}

	/* Unlisted part: run on the generic entry rather than on nothing. */
	RTK_LOGW(TAG, "ID %x %x %x not in table, generic\n", id[0], id[1], id[2]);

	return &nor_flash_generic_dev;
}

/* Identify the chip and establish how its status registers are reached.
 *
 * Reads the JEDEC ID and applies the matched device's strategy. Writes no
 * register except from an ops->late_init hook.
 *
 *   S0 read the JEDEC ID with whatever ROM already set up
 *   S1 match the vendor tables, falling back to the generic device
 *   S2 ops->init, parameter fixups
 *   S3 apply the strategy: the four status-register fields, all together
 *   S4 ops->late_init, may drive the device
 *
 * WHY THERE IS NO FLASH_StructInit() CALL HERE
 *   ROM boot already did it (ameba_boot_rom_s.c) and flash_init_para survives
 *   untouched until this point: it is a ROM BSS symbol at a fixed 0x20001000, in
 *   the KM4TZ_ROMBSS_RAM_NS region, whereas image1 lives at 0x20002000 upwards
 *   and its startup only clears __image1_bss_start__..__image1_bss_end__. The two
 *   do not overlap, so nothing has reset the template.
 *
 *   The legacy code had to call FLASH_StructInit_XXX() because it SWITCHED
 *   templates per FlashClass - MXIC moved QE to SR1 bit6, Micron rewrote the
 *   dummy cycles. Those four status-register fields now come from the strategy
 *   table, so the only template left to load would be the plain generic one,
 *   which is byte-for-byte what ROM already programmed. Calling it would be pure
 *   overhead - and worse than that:
 *
 *     - FLASH_StructInit() sets FLASH_baud_rate = 1, while ROM sets it from OTP
 *       (SYSCFG_OTP_BootFlashBaud() + 1). On a board with a non-zero OTP baud
 *       setting, calling it would silently force the SPIC BAUDR back to 1 and
 *       skew the dummy-cycle arithmetic in FLASH_SetSpiMode(), which multiplies
 *       by FLASH_baud_rate. The legacy driver had this same flaw.
 *     - It resets FLASH_addr_phase_len to ADDR_3_BYTE, which then has to be
 *       undone by re-reading SYSCFG_OTP_SPICAddr4ByteEn(). Not calling it means
 *       ROM's 4-byte setting simply stays, and a >16MB part keeps access above
 *       its first 16MB without this file touching addressing at all.
 *
 *   So both the template load and the OTP re-apply that compensated for it are
 *   gone. FLASH_Id is likewise left as ROM set it; nothing outside
 *   verification/ reads it now that Micron is out of scope.
 */
void nor_flash_get_vendor(struct nor_flash_dev *dev)
{
	FLASH_InitTypeDef *para = dev->para;
	const struct nor_flash_desc *desc;
	u8 id[NOR_MAX_ID_LEN];

	/* S0 */
	dev->rx_cmd(para->FLASH_cmd_rd_id, NOR_MAX_ID_LEN, id);

	/* S1: never NULL - an unlisted part gets nor_flash_generic_dev, so
	 * everything below follows one path. The legacy code called assert_param(0)
	 * here, which bricked a board that merely had an unlisted part fitted. */
	desc = nor_flash_match(id);
	dev->desc = desc;

	/* S2: device-private parameter fixups, before the strategy so the strategy
	 * stays the single authority on the four status-register fields. */
	if (desc->ops != NULL && desc->ops->init != NULL) {
		desc->ops->init(dev);
	}

	/* S3 */
	if (nor_flash_apply_strategy(dev, desc->qe) != RTK_SUCCESS) {
		return;
	}

	nor_flash_hpm_cache_fill(dev);
	nor_flash_read_dc(dev);
	dev->cs = desc->cs;

	RTK_LOGI(TAG, "Flash %s\n", desc->name);

	/* S4: device-private state independent of clock and IO mode. */
	if (desc->ops != NULL && desc->ops->late_init != NULL) {
		desc->ops->late_init(dev);
	}
}

/* Set up the status register for boot: QE only.
 *
 * DELIBERATE BEHAVIOUR CHANGE vs the legacy flash_nor_set_qe_register(),
 * which built a whole status word from current_IC->sta_mask and wrote it back.
 * On PUYA (sta_mask 0x43FC) that wrote SR1 = 0x00 and SR2 = 0x02, i.e. it also
 * cleared every BP bit, SRP0 and CMP on every single boot.
 *
 * This only sets QE, and only when a quad read mode was asked for. Clearing
 * block protection at power-on would remove protection a product deliberately
 * configured, and the bootloader only reads flash so it has no need for it.
 * nor_flash_unlock_all() does that job and no boot path calls it - see
 * nor_flash_lock.c. A board that RELIED on the old behaviour to make image2
 * writable must now call nor_flash_unlock_all() from image2 explicitly.
 *
 * Quad is only enabled when Flash_ReadMode actually asks for a quad mode. The
 * legacy code set QE unconditionally; doing it only when needed keeps a
 * non-quad board from writing a status register at all.
 */
void nor_flash_set_qe(struct nor_flash_dev *dev, u32 read_mode)
{
	if (read_mode != Spic4IOBitMode && read_mode != Spic4OBitMode) {
		return;
	}

	if (nor_flash_quad_enable(dev) != RTK_SUCCESS) {
		RTK_LOGW(TAG, "QE fail\n");
	}
}

/* Expose the matched device. A function rather than a non-static g_dev so the
 * pointer stays read-only outside this file. Not for the read-mode retry loop,
 * which reads the RAM copy g_str in nor_flash_hpm.c instead. */
const struct nor_flash_desc *nor_flash_cur_dev(struct nor_flash_dev *dev)
{
	return dev->desc;
}

SRAMDRAM_ONLY_TEXT_SECTION
void nor_flash_get_cs_timing(struct nor_flash_dev *dev, u32 *tcss_ns, u32 *tchsh_ns, u32 *tshsl_ns)
{
	/* Common datasheet worst case, used when the part states nothing: some full
	 * voltage range Flash e.g. GD25WQ64E need tCSS 10ns / tCSH 10ns, HW recommend at least 10ns */
	*tcss_ns = 10;
	*tchsh_ns = 10;
	*tshsl_ns = 60;

	if (dev->cs.setup_ns != 0) {
		*tcss_ns = dev->cs.setup_ns;
	}
	if (dev->cs.hold_ns != 0) {
		*tchsh_ns = dev->cs.hold_ns;
	}
	if (dev->cs.cs_high_ns != 0) {
		*tshsl_ns = dev->cs.cs_high_ns;
	}
}
