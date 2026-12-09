/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"
#include "bootloader_km55tz.h"
#include "ameba_dump_stack.h"
#include "ameba_secure_boot.h"
#include "boot_ota_km55tz.h"
#if (!defined (CONFIG_WHC_INTF_IPC) && defined (CONFIG_WHC_DEV))
#include "hci_core.h"
#endif

static const char *const TAG = "BOOT";

static void _Init_SDIO_By_PinGrp(void)
{
	u8 idx;

	assert_param(SDIO_Pin_Grp <= 0x6);
	RTK_LOGW(TAG, "Modify SDIO_Pin_Grp by Board...\n");

	/* Pinmux function and Pad control */
	for (idx = 0; idx < 6; idx++) {
		PAD_PullCtrl(SDIO_PAD[SDIO_Pin_Grp][idx], GPIO_PuPd_UP);
		Pinmux_Config(SDIO_PAD[SDIO_Pin_Grp][idx], PINMUX_FUNCTION_SDIO_DEVICE);
	}

	/* SDIO function enable and clock enable*/
	RCC_PeriphClockCmd(APBPeriph_SDD, APBPeriph_SDD_CLOCK, ENABLE);

	/* CCCR Autoload done */
	SDIO_WIFI->SPDIO_SYS_CPU_INDICATION |= SDIO_WIFI_BIT_READEE_DONE;

	/* SDIO pinmux function enable */
	HAL_WRITE32(SYSTEM_CTRL_BASE, REG_LSYS_SDIO_CTRL, HAL_READ32(SYSTEM_CTRL_BASE, REG_LSYS_SDIO_CTRL) | LSYS_BIT_SDD_PMUX_FEN);
}

void Boot_SDIO_Pinmux_init(void)
{
	u32 boot_src = SYSCFG_OTP_BOOTSEL();
	/* When not boot from sdio, sdio pinmux shall init early in bootloader.
	 * If done too late, it may cause host side SDIO card recognition timeout, resulting in sdio power supply failure. */
	if (boot_src != BOOT_FROM_SDIO) {
		_Init_SDIO_By_PinGrp();
	} else {
		/* boot from sdio, which means sdio fen&cke are both set already */
		/* sw wa: revert SDIO ECO design */
		SDIO_WIFI->SPDIO_HCI_RX_REQ |= TXBD_UPD_OPT_BIT;
	}
}

#if (!defined (CONFIG_WHC_INTF_IPC) && defined (CONFIG_WHC_DEV))
static void Boot_Fullmac_SetImgInfo(SubImgInfo_TypeDef *SubImgInfo, IMAGE_HEADER *ImgHdr, const char *Label)
{
	RTK_LOGI(TAG, "%s[%08lx:%lx]\n", Label, ImgHdr->image_addr, ImgHdr->image_size);
	if (ImgHdr->image_size > 0) {
		SubImgInfo->Addr = ImgHdr->image_addr - IMAGE_HEADER_LEN;
		SubImgInfo->Len = ImgHdr->image_size + IMAGE_HEADER_LEN;
		assert_param(SubImgInfo->Addr == (u32)ImgHdr);
	} else {
		SubImgInfo->Addr = (u32)ImgHdr;
		SubImgInfo->Len = IMAGE_HEADER_LEN;
	}
}

static IMAGE_HEADER *Boot_Fullmac_ResolveImgHdr(u8 Valid, u32 RealAddr)
{
	IMAGE_HEADER *EmptyHdr = HCI_SelectEmptyHdr(RealAddr);

	if (Valid && (EmptyHdr->image_addr == 0)) {
		return (IMAGE_HEADER *)RealAddr;
	}
	assert_param((EmptyHdr->image_addr != 0) && (EmptyHdr->image_size == 0));
	return EmptyHdr;
}

void Boot_Fullmac_Secure_Check(u8 FlashValid, u8 PsramValid)
{
	SubImgInfo_TypeDef SubImgInfo[6];
	const char *NpLabel[] = {"NP XIP IMG", "NP SRAM", "NP PSRAM"};
	const char *ApLabel[] = {"AP XIP IMG", "AP SRAM", "AP PSRAM"};
	FIH_DECLARE(fih_rc, FIH_FAILURE);
	Manifest_TypeDef *Manifest;
	IMAGE_HEADER *ImgHdr;

	/* for sram recycle, manifest is locate at 0x3007F000. */
	Manifest = (Manifest_TypeDef *)0x3007F000;

	/* set IMG2 IV */
	BOOT_RSIPIvSet(Manifest, RSIP_IV1);

	/* --- NP sub-images [0..2] --- */
	RSIP_MMU_Config(MMU_ID1, (u32)__km4ns_flash_text_start__ - IMAGE_HEADER_LEN, (u32)__km4ns_flash_text_end__, 0x08010000);
	RSIP_MMU_Cmd(MMU_ID1, ENABLE);
	RSIP_MMU_Cache_Clean();

	ImgHdr = Boot_Fullmac_ResolveImgHdr(FlashValid, (u32)__km4ns_flash_text_start__ - IMAGE_HEADER_LEN);
	Boot_Fullmac_SetImgInfo(&SubImgInfo[0], ImgHdr, NpLabel[0]);

	ImgHdr = (IMAGE_HEADER *)((u32)__km4ns_bd_ram_start__);
	Boot_Fullmac_SetImgInfo(&SubImgInfo[1], ImgHdr, NpLabel[1]);
	if (ImgHdr->boot_index == NP_BOOT_INDEX) {
		HAL_WRITE32(SYSTEM_CTRL_BASE, REG_LSYS_BOOT_ADDR_KM4NS, ImgHdr->image_addr);
	}

	ImgHdr = Boot_Fullmac_ResolveImgHdr(PsramValid, (u32)__km4ns_bd_psram_start__);
	Boot_Fullmac_SetImgInfo(&SubImgInfo[2], ImgHdr, NpLabel[2]);

	/* --- AP sub-images [3..5] --- */
	u32 ap_xip_phys;
	if (SubImgInfo[0].Len == IMAGE_HEADER_LEN) { // No NP XIP IMG
		ap_xip_phys = 0x08010000;
	} else {
		ImgHdr = (IMAGE_HEADER *)(0x08010000);
		ap_xip_phys = (0x08010000) + (((ImgHdr->image_size + IMAGE_HEADER_LEN) + PAGE_SIZE_4K - 1) & ~(PAGE_SIZE_4K - 1));
	}
	RSIP_MMU_Config(MMU_ID2, (u32)__km4tz_flash_text_start__ - IMAGE_HEADER_LEN, (u32)__km4tz_flash_text_end__, ap_xip_phys);
	RSIP_MMU_Cmd(MMU_ID2, ENABLE);
	RSIP_MMU_Cache_Clean();

	ImgHdr = Boot_Fullmac_ResolveImgHdr(FlashValid, (u32)__km4tz_flash_text_start__ - IMAGE_HEADER_LEN);
	Boot_Fullmac_SetImgInfo(&SubImgInfo[3], ImgHdr, ApLabel[0]);

	ImgHdr = (IMAGE_HEADER *)((u32)__image2_entry_func__ - IMAGE_HEADER_LEN);
	Boot_Fullmac_SetImgInfo(&SubImgInfo[4], ImgHdr, ApLabel[1]);

	ImgHdr = Boot_Fullmac_ResolveImgHdr(PsramValid, (u32)__km4tz_bd_psram_start__);
	Boot_Fullmac_SetImgInfo(&SubImgInfo[5], ImgHdr, ApLabel[2]);

	DCache_CleanInvalidate(0xFFFFFFFF, 0xFFFFFFFF);

	FIH_CALL(BOOT_Extract_SignatureCheck, fih_rc, Manifest, &SubImgInfo[0], sizeof(SubImgInfo) / sizeof(SubImgInfo[0]));
	if (FIH_EQ(fih_rc, FIH_SUCCESS)) {
		return;
	}

	RTK_LOGE(TAG, "FULLMAC IMG2 Load IMG Fail!\n");
	/* stuck and clear msp if boot fail */
	SBOOT_Validate_Fail_Stuck(FALSE);
}

static void Boot_ResetSystem(void)
{
	WDG_InitTypeDef WDG_InitStruct;
	WDG_StructInit(&WDG_InitStruct);
	WDG_InitStruct.Window = 65535;
	WDG_InitStruct.Timeout = 1;
	WDG_InitStruct.EICNT = 1;
	WDG_InitStruct.EIMOD = 0;

	WDG_Init(IWDG_DEV, &WDG_InitStruct);
	WDG_Enable(IWDG_DEV);
	WDG_Refresh(IWDG_DEV);

	while (1);
}

/** Note:
 *  1. HCI_WriteImage receive empty EmptyImgHdr if size is 0x20
 *  2. Manifest is download at 0x3007F000
 */
void Boot_Fullmac_ImgDownload(void)
{
	int status;

	/* Init host control interface */
	status = HCI_Init();
	if (status == HAL_OK) {
		/* Wait for image2 download */
		status = HCI_WaitForExit();
		HCI_DeInit();
		if (status == HAL_OK) {
			/* Boot to image2 */
		} else {
			/* Abort download */
			Boot_ResetSystem();
		}
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "HCI init failed: %d\n", status);
	}
}

void Boot_Fullmac_LoadIMGAll(void)
{
	u8 mem_type = ChipInfo_MemoryType();

	switch (mem_type) {
	case MCM_TYPE_NOR_FLASH:
		/* ROM sets valid_img1_addr when booting from flash; overwriting it would lose which bootloader is running */
		if (valid_img1_addr == 0) {
			valid_img1_addr = SPI_FLASH_BASE;
			if (!FLASH_Read_DataIsRight(valid_img1_addr)) {
				FLASH_Erase(EraseSector, 0);
				FLASH_TxData(0, sizeof(SPIC_CALIB_PATTERN), (u8 *)SPIC_CALIB_PATTERN);
			}
		}

		flash_highspeed_setup(flash_get_readmode(Flash_ReadMode), CLK_LIMIT_SPIC);

		Boot_Fullmac_ImgDownload();
		Boot_Fullmac_Secure_Check(TRUE, FALSE);
		break;
	case MCM_TYPE_PSRAM:
		/* Ensure BOOT_PSRAM_Init() in called in Bootloader */
		Boot_Fullmac_ImgDownload();
		Boot_Fullmac_Secure_Check(FALSE, TRUE);
		break;
	default:
	case MCM_SINGLE_DIE:
		Boot_Fullmac_ImgDownload();
		Boot_Fullmac_Secure_Check(FALSE, FALSE);
		break;
	}
}
#endif
