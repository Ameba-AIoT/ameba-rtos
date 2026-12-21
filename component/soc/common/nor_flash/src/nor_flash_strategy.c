/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash.h"

static const char *const TAG = "NORFLASH";

/* ==========================================================================
 * The strategy table - the ONLY place a strategy turns into register values.
 *
 * Every entry was translated from the legacy driver. The mapping is:
 *
 *   NOR_QE_SR2_BIT1       FlashClass1, FLASH_StructInit()
 *   NOR_QE_SR2_BIT1_WR31  FlashClass2, FLASH_StructInit_GD() + wr_status2=0x31
 *   NOR_QE_SR1_BIT6       FlashClass3/6, FLASH_StructInit_MXIC()
 *   NOR_QE_NONE           FlashClass4, MXIC template then QuadEn_bit=0
 *   NOR_QE_SR2_BIT7       no legacy equivalent, JESD216 QER=011
 *
 * The table stores the four target values DIRECTLY - there is no intermediate
 * struct. Once a strategy has been applied, flash_init_para IS the description
 * of how this chip's status registers are reached, and every later operation
 * (QE, DC bit, block protection) reads it from there. Nothing needs a second
 * copy of the same facts.
 *
 * quad_en_bit uses the 16-bit encoding ROM and the HAL already consume
 * (FLASH_SetStatusBits() in ameba_flash_rom.c, flash_api.c): bits 0-7 are SR1,
 * bits 8-15 are SR2. nor_flash_qe_bit() unpacks it back into a (register, mask)
 * pair for code that writes the bit itself.
 *
 * WHY READING IT BACK FROM flash_init_para IS SAFE
 *   Under CONFIG_NOR_FLASH_NEW_STRATEGY this module is the ONLY writer of
 *   flash_init_para.FLASH_QuadEn_bit:
 *     - fwlib/ram_km4tz/ameba_nor_flash.c is the mutually exclusive alternative
 *       to this driver (ameba_list_append_ifnot in its CMakeLists), so it is not
 *       even compiled into the image.
 *     - ameba_data_flashclk.c writes data_flash_init_para, a separate symbol for
 *       the SECOND flash device; it never touches this one.
 *     - ROM's FLASH_StructInit*() write it only when called, and this driver
 *       deliberately does not call them - see flash_nor_get_vendor().
 *   So the packed field cannot be changed behind this module's back.
 *
 * wr_sr2 == 0 does NOT mean "SR2 cannot be written". It selects the write
 * FORM: 0 means SR2 is written as the second byte of a 2-byte 0x01 command,
 * non-zero means SR2 gets its own command. ROM branches on exactly this.
 * ========================================================================== */

/* The four flash_init_para fields a strategy sets, in the order they are
 * assigned below. Field names match their destinations so the table reads as
 * what it programs. */
struct nor_sr_access {
	u32 quad_en_bit;   /* FLASH_QuadEn_bit: SR1 in bits 0-7, SR2 in bits 8-15 */
	u8 sr2_exist;      /* FLASH_Status2_exist */
	u8 rd_sr2;         /* FLASH_cmd_rd_status2, 0 = none */
	u8 wr_sr2;         /* FLASH_cmd_wr_status2, 0 = write SR2 inside a 2-byte SR1 write */
};

static const struct nor_sr_access nor_strategy_tbl[NOR_QE_STRATEGY_MAX] = {
	/* NOR_QE_UNSET is never applied; kept so the array is indexable by enum */
	[NOR_QE_UNSET]          = { 0,       0, 0,    0    },
	[NOR_QE_SR2_BIT1]       = { BIT(9),  1, 0x35, 0    },   /* SR2 bit1 */
	[NOR_QE_SR2_BIT1_WR31]  = { BIT(9),  1, 0x35, 0x31 },   /* SR2 bit1 */
	[NOR_QE_SR1_BIT6]       = { BIT(6),  0, 0,    0    },   /* SR1 bit6 */
	[NOR_QE_NONE]           = { 0,       0, 0,    0    },   /* no QE bit */
	[NOR_QE_SR2_BIT7]       = { BIT(15), 1, 0x3F, 0x3E },   /* SR2 bit7 */
};

/* Unpack FLASH_QuadEn_bit into the (register, mask) pair that code writing the
 * bit actually needs. qe->reg is NOR_SR_NONE when the part has no QE bit, which
 * is a valid configuration - see nor_flash_quad_enable().
 *
 * Reads flash_init_para, not the table: the strategy has already been applied by
 * then, and taking it from the live field means there is exactly one place where
 * "where is QE on this chip" is recorded.
 *
 * No SRAM section: the only caller is nor_flash_quad_enable(), which runs before
 * flash_rx_mode_switch() while XIP still works. */
int nor_flash_qe_bit(struct nor_flash_dev *dev, struct nor_reg_bit *qe)
{
	u32 packed = dev->para->FLASH_QuadEn_bit;

	if (qe == NULL) {
		return RTK_FAIL;
	}

	if (packed & 0xFF00) {
		qe->reg = NOR_SR2;
		qe->mask = (u8)(packed >> 8);
	} else if (packed & 0xFF) {
		qe->reg = NOR_SR1;
		qe->mask = (u8)packed;
	} else {
		qe->reg = NOR_SR_NONE;
		qe->mask = 0;
	}

	return RTK_SUCCESS;
}

/* No SRAM section needed: this only writes fields of flash_init_para and
 * issues no flash transfer, so it can run from XIP like any other code.
 *
 * A NOR_QE_UNSET or out-of-range strategy means the vendor table entry is
 * malformed - a build-time mistake, caught here at the one place that reads the
 * table rather than propagated to every later caller. */
int nor_flash_apply_strategy(struct nor_flash_dev *dev, u8 strategy)
{
	const struct nor_sr_access *sr;
	FLASH_InitTypeDef *para = dev->para;

	if (strategy == NOR_QE_UNSET || strategy >= NOR_QE_STRATEGY_MAX) {
		RTK_LOGE(TAG, "Bad SR strategy %d\n", strategy);
		return RTK_FAIL;
	}

	sr = &nor_strategy_tbl[strategy];

	/* All four together, never individually - see nor_flash.h */
	para->FLASH_QuadEn_bit     = sr->quad_en_bit;
	para->FLASH_Status2_exist  = sr->sr2_exist;
	para->FLASH_cmd_rd_status2 = sr->rd_sr2;
	para->FLASH_cmd_wr_status2 = sr->wr_sr2;

	return RTK_SUCCESS;
}
