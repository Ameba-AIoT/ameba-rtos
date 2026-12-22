// SPDX-License-Identifier: GPL-2.0-only
/******************************************************************************
 *
 * Copyright(c) Realtek Corporation. All rights reserved.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of version 2 of the GNU General Public License as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110, USA
 *
 *
 ******************************************************************************/

/**
 * @file whc_hal_rle1509.c
 * @brief HAL configuration for RLE1509
 *
 * ROM UBURN loads FW_1 into FULLMAC SRAM [0x30002000, 0x300C0000) and jumps to it.
 * IMG1 downloads FW_2 over HCI; the ROM download window applies only to FW_1.
 */

#include "whc_hal.h"
#include "whc_host_xfer.h"
#include <linux/module.h>
#include <linux/string.h>

/* MP firmware select: mp=1 downloads *_MP.bin images */
static bool mp;
module_param(mp, bool, 0444);
MODULE_PARM_DESC(mp, "Download MP firmware images (*_MP.bin) when set to 1");

/* Memory region configuration for RLE1509 */
static const struct whc_mem_region_t rle1509_mem_regions[] = {
	{WHC_DEFINE_MEM_REGION(0x00000000, 0x00100000, WHC_MEM_TYPE_TCM)},
	{WHC_DEFINE_MEM_REGION(0x00200000, 0x20000000, WHC_MEM_TYPE_FLASH)},  /* also matches empty XIP headers in IMG2_PSRAM */
	{WHC_DEFINE_MEM_REGION(0x20000000, 0x40000000, WHC_MEM_TYPE_SRAM)},   /* covers both SRAM aliases */
	{WHC_DEFINE_MEM_REGION(0x60000000, 0x80000000, WHC_MEM_TYPE_PSRAM)},
	{0}  /* Terminator */
};

#define WHC_FW_1_BASE "RLE1509_FW_1"
#define WHC_FW_2_BASE "RLE1509_FW_2"

#define WHC_FW_1_NAME WHC_FW_1_BASE ".bin"
#define WHC_FW_2_NAME WHC_FW_2_BASE ".bin"
#define WHC_FW_1_MP_NAME WHC_FW_1_BASE "_MP.bin"
#define WHC_FW_2_MP_NAME WHC_FW_2_BASE "_MP.bin"

#define WHC_FW_3_NAME "boot.bin"

/* FW_1/FW_2 use *_MP.bin when mp=1; the FW_2 manifest uses a fixed SRAM slot */
static struct whc_image_t rle1509_images[] = {
	{WHC_DEFINE_IMAGE(WHC_FW_1_NAME, WHC_SIG_LOADER, 0x30002000, WHC_MANIFEST_TAIL_AFTER,       WHC_IMAGE_TYPE_BOOTLOADER, WHC_POST_PROCESS_BOOT)},
	{WHC_DEFINE_IMAGE(WHC_FW_3_NAME, WHC_SIG_LOADER, 0x08000000, WHC_MANIFEST_HEAD_BEFORE,      WHC_IMAGE_TYPE_RAW,         WHC_POST_PROCESS_NONE)},
	{WHC_DEFINE_IMAGE(WHC_FW_2_NAME, WHC_SIG_APP,    0x30002000, WHC_MANIFEST_TAIL(0x3007F000), WHC_IMAGE_TYPE_APPLICATION, WHC_POST_PROCESS_BOOT)},
	{0}  /* Terminator */
};

/* HAL configuration for RLE1509 (images selected at runtime by whc_hal_get_config) */
static struct whc_hal_config_t rle1509_config = {
	/* Chip identification.
	 * chip_id must equal HCI_CHIP_ID reported by the device
	 * (component/soc/RLE1509/loader/bootloader/hci/core/hci_core.h): 0x8721.
	 * whc_host_xfer_dl.c rejects the APPLICATION image on a mismatch, so a
	 * wrong value here lets image1 download but fails right before image2. */
	.chip_id = 0x8721,
	.chip_name = "RLE1509",

	/* Protocol version range */
	.min_protocol_version = 0x0100,
	.max_protocol_version = 0x0000,

	/* XFER parameters */
	.hash_size = 32,
	.xfer_page_size = 2 * 1024,		/* 2KB */
	.read_buf_size = 16 * 1024,		/* 16KB (8 pages) */
	/* Memory regions and images */
	.mem_regions = rle1509_mem_regions,
	.images = rle1509_images,

	/* Firmware paths */
	.image_dir = "/opt/images",
};

/**
 * @brief Get HAL configuration for RLE1509
 * @return Pointer to RLE1509 HAL configuration
 */
const struct whc_hal_config_t *whc_hal_get_config(void)
{
	if (mp) {
		int i;

		for (i = 0; rle1509_images[i].image_name; i++) {
			if (strcmp(rle1509_images[i].image_name, WHC_FW_1_NAME) == 0) {
				rle1509_images[i].image_name = WHC_FW_1_MP_NAME;
			} else if (strcmp(rle1509_images[i].image_name, WHC_FW_2_NAME) == 0) {
				rle1509_images[i].image_name = WHC_FW_2_MP_NAME;
			}
		}
	}
	return &rle1509_config;
}
