/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"
#include "ameba_secure_boot.h"
#include "bootloader_km4tz.h"
#include "boot_ota_km4tz.h"
#include "ameba_ota_rollback.h"
#ifdef CONFIG_COMPRESS_OTA_IMG
#include "ameba_boot_lzma.h"
#endif

static const char *const TAG = "BOOT";
static Certificate_TypeDef Cert[2]; //Certificate of SlotA & SlotB
static Manifest_TypeDef Manifest[2]; //Manifest of SlotA & SlotB
u8 Signature[2][SIGN_MAX_LEN];
s64 Ver[2] = {0};  //32-bit full version

//static SubImgInfo_TypeDef SubImgInfo[12]; //store sub image addr and length

static const u32 ImagePattern[2] = {
	APP_IMAGE_PATTERN_1, APP_IMAGE_PATTERN_2,
};

static const u32 CompressFlag[2] = {
	0x504D4F43, 0x53534552,
};

static u8 ValidIMGNum = 0;
/*
* @brif	OTA start address. Because NP & AP IMG2 are combined, users only need to set the start address of NP IMG2.
*  In each entry, the first address is OTA1 address(SlotA address), the second address is OTA2 address (SlotB address)
*/
u32 OTA_Region[IMG_TYPE_CNT][2] = {0};

/**
  * @brief  Get Version Number from OTP
  * @param  none
  * @retval Certificate version in OTP
  */
static s64 BOOT_OTA_GetCertRollbackVer(void)
{
	/* Only Check MajorImgVer with the APP version in otp, the BOOT version is checked by the ROM */
	return (s64)OTA_AntiRollback_GetAppVer() << 16;
}

static void BOOT_OTA_ValidIMGNum(void)
{
	s64 VN_CERT; //32-bit full version in OTP
	/* --------------------------------- Get bootldr version in OTP if anti-rollback --------------------------------- */
	VN_CERT = BOOT_OTA_GetCertRollbackVer();

	/* --------------------------------- Check full KeyVerion in certificate--------------------------------- */
	if ((VN_CERT > Ver[0]) && (VN_CERT > Ver[1])) {
		ValidIMGNum = NONEVALIDIMG;
	} else if ((VN_CERT <= Ver[0]) && (VN_CERT <= Ver[1])) {
		ValidIMGNum = TWOVALIDIMG;
	} else {
		ValidIMGNum = ONEVALIDIMG;
	}
}

/**
  * @brief  check Certificate pattern and version
  * @param none
  * @retval 0:Slot A  1:Slot B  2:V1 = V2
  */
u8 BOOT_OTA_SlotSelect(void)
{
	u16 MajorVer[2] = {0}; //16-bit major
	u16 MinorVer[2] = {0}; //16-bit minor
	u32 Vertemp;
	u8 i;

	/* ----1 load certificate(Slot A & Slot B) from flash to SRAM, get full version and check validation---- */
	for (i = 0; i < 2; i++) {
		BOOT_ImgCopy((void *)&Cert[i], (void *)OTA_Region[IMG_CERT][i], sizeof(Certificate_TypeDef));

		if ((_memcmp(Cert[i].Pattern, ImagePattern, sizeof(ImagePattern)) == 0) && (Cert[i].TableSize <= sizeof(Certificate_TypeDef))) {
			/*do signature copy only when cert valid*/
			BOOT_ImgCopy((void *)&Signature[i], (void *)(OTA_Region[IMG_CERT][i] + Cert[i].TableSize), SIGN_MAX_LEN);
			BOOT_ImgCopy((void *)&Manifest[i], (void *)OTA_Region[IMG_IMG2][i], sizeof(Manifest_TypeDef)); // load img2 manifest together

			MajorVer[i] = (u16)Cert[i].MajorKeyVer;
			MinorVer[i] = (u16)Cert[i].MinorKeyVer;
			Vertemp = (MajorVer[i] << 16) | MinorVer[i]; // get 32-bit full version number
			Ver[i] = (s64)Vertemp;
		} else {
			Ver[i] = -1;
		}
	}

	BOOT_OTA_ValidIMGNum();

	return (Ver[0] >= Ver[1]) ? BOOT_FROM_OTA1 : BOOT_FROM_OTA2;
}

/* The address and the size in a sub-image header are not authenticated before the image is copied.
 * Only the memory space and the bootloader's own memory are checked, not how the layout divides it.
 * A copy may go anywhere in SRAM or PSRAM, in the non-secure or the secure alias, whose limits are
 * SRAM_END and PSRAM_END of the layout. Peripherals are outside of both. It must not overlap the RAM
 * that the layout fixes for the CPUs and the bootloader: [SRAM_BASE, __boot_fixed_end__), which is ROM BSS,
 * MSP and the IMG1 slot, and [__boot_loader_start__, __boot_loader_end__), the FULLMAC bootloader and manifest. */
/* true if [addr, addr + len) and [start, end) have a byte in common, without adding addr and len */
static bool BOOT_RangeOverlap(u32 addr, u32 len, u32 start, u32 end)
{
	return (addr < end) && ((addr >= start) || (len > (start - addr)));
}

static bool BOOT_SubImgDstValid(u32 DstAddr, u32 Len)
{
	u32 Alias;

	for (Alias = 0; Alias <= TZ_IDAU_SEC_OFFSET; Alias += TZ_IDAU_SEC_OFFSET) {
		if (BOOT_RangeOverlap(DstAddr, Len, SRAM_BASE + Alias, (u32)__boot_fixed_end__ + Alias)
			|| BOOT_RangeOverlap(DstAddr, Len, (u32)__boot_loader_start__ + Alias, (u32)__boot_loader_end__ + Alias)) {
			return false;
		}
	}

	return is_memory_range_valid(DstAddr, Len, SRAM_BASE, (u32)__sram_end__)
		   || is_memory_range_valid(DstAddr, Len, SRAM_BASE + TZ_IDAU_SEC_OFFSET, (u32)__sram_end__ + TZ_IDAU_SEC_OFFSET)
		   || is_memory_range_valid(DstAddr, Len, PSRAM_BASE, (u32)__non_secure_psram_end__)
		   || is_memory_range_valid(DstAddr, Len, PSRAM_BASE_S, (u32)__non_secure_psram_end__ + TZ_IDAU_SEC_OFFSET);
}

u8 BOOT_LoadSubImage(SubImgInfo_TypeDef *SubImgInfo, u32 StartAddr, u8 Num, char **ImgName, u8 ErrLog)
{
	IMAGE_HEADER ImgHdr;
	u32 DstAddr, Len;
	u32 i;

	for (i = 0; i < Num; i++) {
		/* StartAddr moves by the unauthenticated size of the previous sub-image, keep it in flash */
		if (!IS_FLASH_ADDR(StartAddr)) {
			RTK_LOGD(TAG, "%s invalid\n", ImgName[i]);
			return FALSE;
		}
		BOOT_ImgCopy((void *)&ImgHdr, (void *)StartAddr, IMAGE_HEADER_LEN);
		if (_memcmp(ImgHdr.signature, ImagePattern, sizeof(ImagePattern)) != 0) {
			if (ErrLog == TRUE) {
				RTK_LOGI(TAG, "%s Invalid\n", ImgName[i]);
			}
			return FALSE;
		}

		DstAddr = ImgHdr.image_addr - IMAGE_HEADER_LEN;
		Len = ImgHdr.image_size + IMAGE_HEADER_LEN;

		/* header-only sub-image is not copied, skip the destination check */
		/* anything but flash has to be memory outside of the bootloader, this also refuses a wrapped DstAddr */
		if (!IS_FLASH_ADDR(DstAddr) && (Len != IMAGE_HEADER_LEN) && !BOOT_SubImgDstValid(DstAddr, Len)) {
			RTK_LOGD(TAG, "%s invalid\n", ImgName[i]);
			return FALSE;
		}

		/* np rom code jump address is from NP_BOOT_INDEX */
		if (ImgHdr.boot_index == NP_BOOT_INDEX) {
			HAL_WRITE32(SYSTEM_CTRL_BASE, REG_LSYS_BOOT_ADDR_NS, ImgHdr.image_addr);
		}

		/* If not XIP sub-image, then copy it to specific address (include the IMAGE_HEADER)*/
		if ((!IS_FLASH_ADDR(DstAddr)) && (Len > IMAGE_HEADER_LEN)) {
			BOOT_ImgCopy((void *)DstAddr, (void *)StartAddr, Len);
			DCache_CleanInvalidate(DstAddr, Len);
		}

		/* empty Image, Just put in flash, for image hash later */
		if (Len == IMAGE_HEADER_LEN) {
			DstAddr = StartAddr;
		}

		if (SubImgInfo != NULL) {
			SubImgInfo[i].Addr = DstAddr;
			SubImgInfo[i].Len = Len;
			RTK_LOGI(TAG, "%s[%08lx:%lx]\n", ImgName[i], DstAddr, Len);
		}

		StartAddr += Len;
	}

	return TRUE;
}

void BOOT_RSIPIvSet(Manifest_TypeDef *Manifest, u32 IV_index)
{
	u8 iv[8] = {0};

	/* 1. check if RSIP enable */
	if (SYSCFG_OTP_RSIPEn() == FALSE) {
		return;
	}

	/* get iv from manifest */
	_memcpy(iv, Manifest->RsipIV, 8);
	RSIP_IV_Set(IV_index, iv);
}

/**
 * @brief  Set GCM Tag addr and tag len
 * @param  start_addr: bus addr (VA) for XIP image
 * @param  tag_addr: bus addr (VA) for tags
 * @param  tag_len: valid value: 4 / 8 / 16 Bytes
 */
void BOOT_OTF_GCM_Set(u32 start_addr, u32 tag_addr, u8 tag_len)
{
	if (SYSCFG_OTP_RSIPEn() == FALSE) {
		return;
	}

#ifndef AMEBAGREEN2_TODO //Cannot get GCM mode from OTP
	if (SYSCFG_OTP_RSIPMode() == RSIP_GCM_MODE) {
		RSIP_OTF_Set_GCM_Tag(start_addr, tag_addr, tag_len);
	}
#endif
}

/* start addr --> logical addr.
 * IMG2 RSIP mode is taken from the manifest (per-image), so image2 can use a
 * different mode than image1 (whose mode comes from OTP, read by ROM). */
fih_ret BOOT_OTFCheck(u32 start_addr, u32 end_addr, u32 IV_index, u32 OTF_index, u8 RSIP_KEY_ID, u8 RSIPConfig, u8 img_index)
{
	u32 manifest_value, mode;

	/* 1. check if RSIP enable */
	if (FIH_EQ(FALSE, SYSCFG_OTP_RSIPEn())) {
		FIH_RET(FIH_SUCCESS);
	}

	/* 2. prefer per-image manifest mode, fall back to OTP if not CTR/XTS */
	manifest_value = MANIFEST_RSIP_GET_IMG_MODE(img_index, RSIPConfig);
	if (manifest_value == MANIFEST_RSIP_CTR_MODE) {
		mode = OTF_CTR_MODE;
	} else if (manifest_value == MANIFEST_RSIP_XTS_MODE) {
		mode = OTF_XTS_MODE;
	} else {
		mode = (SYSCFG_OTP_RSIPMode() == RSIP_CTR_MODE) ? OTF_CTR_MODE : OTF_XTS_MODE;
	}

	RSIP_OTF_Enable(OTF_index, start_addr, end_addr, ENABLE, IV_index, RSIP_KEY_ID, mode);
	RSIP_OTF_Cmd(ENABLE);
	RTK_LOGI(TAG, "IMG%d OTF EN\n", img_index);

	FIH_RET(FIH_SUCCESS);
}

/* Load np/ap img and check pattern if secure boot enabled*/
fih_ret BOOT_OTA_LoadIMGAll(u8 ImgIndex)
{
	SubImgInfo_TypeDef SubImgInfo[10];
	u32 LogAddr, PhyAddr, ImgAddr, TotalLen = 0;
	u8 Cnt, i;
	u32 Index = 0;
	FIH_DECLARE(fih_rc, FIH_FAILURE);
	/* IMG2 (NP & AP) RSIP key group is selected by the manifest, defaults to Key Group 1 */
	u8 Img2KeyGrp = MANIFEST_RSIP_IMG2_KEY_GROUP(&Manifest[ImgIndex]);

	char *NpLabel[] = {"NP XIP IMG", "NP SRAM", "NP PSRAM"};
	char *ApLabel[] = {"AP XIP IMG", "AP SRAM", "AP PSRAM"};

	PhyAddr = OTA_Region[IMG_IMG2][ImgIndex];

	/* set IMG2 IV */
	BOOT_RSIPIvSet(&Manifest[ImgIndex], RSIP_IV1);

	/* remap NP XIP image */
	PhyAddr += MANIFEST_SIZE_4K_ALIGN;
	LogAddr = (u32)__km4ns_flash_text_start__ - IMAGE_HEADER_LEN;

	RSIP_MMU_Config(MMU_ID1, LogAddr, (u32)__km4ns_flash_text_end__, PhyAddr);
	RSIP_MMU_Cmd(MMU_ID1, ENABLE);
	RSIP_MMU_Cache_Clean();

	/* check set GCM settings */
	BOOT_OTF_GCM_Set((u32)__km4tz_flash_text_start__ - IMAGE_HEADER_LEN, SPI_FLASH_BASE + 0x100000, 4);

	/*NP IMG2 RSIP configurations*/
	FIH_CALL(BOOT_OTFCheck, fih_rc, LogAddr, (u32)__km4ns_flash_text_end__, RSIP_IV1, RSIP_REGION1, Img2KeyGrp,
			 Manifest[ImgIndex].RSIPConfig, MANIFEST_AP_NP_IMG2_ID);

	/* NP XIP & SRAM, read with virtual addr in case of encryption */
	Cnt = sizeof(NpLabel) / sizeof(char *);
	ImgAddr = SYSCFG_OTP_BootFromNor() ? LogAddr : PhyAddr;
	if (BOOT_LoadSubImage(&SubImgInfo[Index], ImgAddr, Cnt, NpLabel, TRUE) == FALSE) {
		FIH_RET(FIH_FAILURE);
	}

	for (i = 0; i < Cnt; i++) {
		TotalLen += SubImgInfo[i].Len;
	}
	Index += Cnt;

	/* Remove 4K-align padding info for nand secure boot */

	/* remap AP XIP image */
	PhyAddr += TotalLen;
	LogAddr = (u32)__km4tz_flash_text_start__ - IMAGE_HEADER_LEN;

	RSIP_MMU_Config(MMU_ID2, LogAddr, (u32)__km4tz_flash_text_end__, PhyAddr);
	RSIP_MMU_Cmd(MMU_ID2, ENABLE);
	RSIP_MMU_Cache_Clean();

	FIH_CALL(BOOT_OTFCheck, fih_rc, LogAddr, (u32)__km4tz_flash_text_end__, RSIP_IV1, RSIP_REGION2, Img2KeyGrp,
			 Manifest[ImgIndex].RSIPConfig, MANIFEST_AP_NP_IMG2_ID);

	/* AP XIP & SRAM, read with virtual addr in case of encryption */
	Cnt = sizeof(ApLabel) / sizeof(char *);
	ImgAddr = SYSCFG_OTP_BootFromNor() ? LogAddr : PhyAddr;
	if (BOOT_LoadSubImage(&SubImgInfo[Index], ImgAddr, Cnt, ApLabel, TRUE) == FALSE) {
		FIH_RET(FIH_FAILURE);
	}

	/* Get RDP image Addr */
	for (i = 0; i < Cnt; i++) {
		PhyAddr += SubImgInfo[Index + i].Len;
	}
	Index += Cnt;

#if defined (CONFIG_TRUSTZONE_EN) && (CONFIG_TRUSTZONE_EN == 1U)
#ifndef AMEBAGREEN2_TODO
	HAL_WRITE32(OTPC_REG_BASE, SEC_OTP_SYSCFG0, HAL_READ32(OTPC_REG_BASE, SEC_OTP_SYSCFG0) | SEC_BIT_LOGIC_RDP_EN);
#endif

	/* Load IMG3 when TrustZone enabled */
	if (BOOT_DecRDPImg(PhyAddr, Manifest[ImgIndex].RsipIV, &SubImgInfo[Index], &Cnt) == FALSE) {
		FIH_RET(FIH_FAILURE);
	}
	Index += Cnt;
#endif

	assert_param(Index <= sizeof(SubImgInfo) / sizeof(SubImgInfo_TypeDef));

	/* IMG2(NP and AP) ECC verify if need */
	FIH_CALL(BOOT_SignatureCheck, fih_rc, &Manifest[ImgIndex], SubImgInfo, Index, &Cert[ImgIndex], KEYID_NSPE);

	FIH_RET(fih_rc);
}

void BOOT_OTA_Region_Init(void)
{

	flash_get_layout_info(IMG_APP_OTA1, &OTA_Region[IMG_CERT][0], NULL);
	flash_get_layout_info(IMG_APP_OTA2, &OTA_Region[IMG_CERT][1], NULL);

	OTA_Region[IMG_IMG2][0] = OTA_Region[IMG_CERT][0] + CERT_SIZE_4K_ALIGN;
	OTA_Region[IMG_IMG2][1] = OTA_Region[IMG_CERT][1] + CERT_SIZE_4K_ALIGN;
}

/**
  * @brief check manifest pattern and version
  * @param none
  * @retval first Extract OTA Idx
  */
u8 BOOT_Extract_SlotSelect(void)
{
	u32 Vertemp;
	u8 i, ExtractIdx;

	/* 1. load manifest(Slot A & Slot B) from flash to SRAM, treat OTA1's certificate as Manifest because header 24B is same */
	for (i = 0; i < 2; i++) {
		_memcpy((void *)&Manifest[i], (void *)OTA_Region[IMG_CERT][i], sizeof(Manifest_TypeDef));
		if (_memcmp(Manifest[i].Pattern, CompressFlag, sizeof(CompressFlag)) == 0) {
			Vertemp = (Manifest[i].MajorImgVer << 16) | Manifest[i].MinorImgVer; // get 32-bit full version number
			Ver[i] = (s64)Vertemp;
			/* Ignore two OTA IMG are compressed image and Bootloader extract. */
			break;
		} else {
			Ver[i] = -1;
		}
	}

	if (i < 2) {
		ExtractIdx = i;
		/* slot M need to extract, Get slot N Img version(Certificate use ImagePattern) */
		i = (i + 1) % 2;
		_memcpy((void *)&Manifest[i], (void *)OTA_Region[IMG_CERT][i], sizeof(Manifest_TypeDef));
		if (_memcmp(Manifest[i].Pattern, ImagePattern, sizeof(ImagePattern)) == 0) {
			Vertemp = (Manifest[i].MajorImgVer << 16) | Manifest[i].MinorImgVer; // get 32-bit full version number
			Ver[i] = (s64)Vertemp;
		}
	} else {
		/* No CompressFlag found, No need extract */
		ValidIMGNum = NONEVALIDIMG;
		return 0;
	}

	BOOT_OTA_ValidIMGNum();

	return ExtractIdx;
}

#ifdef CONFIG_COMPRESS_OTA_IMG
/* Package that was decompressed in this boot, 0: none. Its CompressFlag is kept until the extracted IMG2 passes verification. */
static u32 ExtractClearAddr;
static u8 ExtractOverrideIdx;

/* The package is not needed any more, its try counter goes with it */
static void BOOT_OTA_ClearCompressFlag(u32 ExtractAddr)
{
	u8 EmpSig[8] = {0};

	FLASH_TxData(ExtractAddr - SPI_FLASH_BASE, sizeof(EmpSig), EmpSig);
	DCache_Invalidate(ExtractAddr, sizeof(EmpSig));
	bootLzma_try_clear(BKUP_MASK_EXTRACT_CNT_APP);
}

void BOOT_OTA_Extract(void)
{
	u8 ExtractIdx = BOOT_Extract_SlotSelect();
	u8 OverrideIdx = (ExtractIdx + 1) % 2;

	u32 ExtractAddr = OTA_Region[IMG_CERT][ExtractIdx];
	u32 OverrideAddr = OTA_Region[IMG_CERT][OverrideIdx];
	u32 OverrideStart, OverrideEnd;

	Manifest_TypeDef *pManifest = &Manifest[ExtractIdx];
	SubImgInfo_TypeDef SubImgInfo[1];
	FIH_DECLARE(fih_rc, FIH_FAILURE);

	/* No need to Extract IMG */
	if (ValidIMGNum == NONEVALIDIMG) {
		return;
	}

	if (Ver[ExtractIdx] >= Ver[OverrideIdx]) {
		/* Counted before the package is read, a reset during extraction counts too. After 8 tries it is skipped but
		 * CompressFlag stays: the count is lost at power off and the package gets another 8 tries. */
		if (bootLzma_try(BKUP_MASK_EXTRACT_CNT_APP) == FALSE) {
			return;
		}

		/* 1. secure Boot Check */
		SubImgInfo[0].Addr = ExtractAddr + MANIFEST_SIZE_4K_ALIGN;
		SubImgInfo[0].Len = pManifest->ImgSize;

		FIH_CALL(BOOT_Extract_SignatureCheck, fih_rc, pManifest, SubImgInfo, 1);

		/* 2. Extract to override other slot After Check Pass */
		if (FIH_EQ(fih_rc, FIH_SUCCESS)) {
			RTK_LOGI(TAG, "Extract from 0x%x to Override 0x%x, Compress Len is 0x%x\n", SubImgInfo[0].Addr, OverrideAddr, SubImgInfo[0].Len);

			/* OverrideIdx is 0 or 1 */
			flash_get_layout_info(IMG_APP_OTA1 + OverrideIdx, &OverrideStart, &OverrideEnd);
			assert_param(OverrideStart == OverrideAddr);

			bootLzma_buffer_set(__km4tz_bd_ram_start__);
			/* If decompression fails, CompressFlag stays and the next boot extracts again.
			 * An image that does not fit in the slot never will, its flag is cleared below. */
			u8 result = bootLzma_main_function(SubImgInfo[0].Addr, OverrideStart, OverrideEnd);
			if (result == TRUE) {
				ExtractClearAddr = ExtractAddr;
				ExtractOverrideIdx = OverrideIdx;
				return;
			} else if (result != BOOTLZMA_TOO_BIG) {
				return;
			}
		}

		/* 3. Invalid CompressFlag if sboot check fail or the image does not fit, this package can never be extracted. */
		BOOT_OTA_ClearCompressFlag(ExtractAddr);
	}
}
#endif

u8 BOOT_OTA_IMG(void)
{
	u8 i, ImgIndex = 0;
	FIH_DECLARE(fih_rc, FIH_FAILURE);
	u32 version;

	/* step 1: init OTA region */
	BOOT_OTA_Region_Init();

#ifdef CONFIG_COMPRESS_OTA_IMG
	/* 1. OTA2 is made up of manifest & an newer compressed OTA1 IMG.
	 * 2. Extract OTA2 to override OTA1 After OTA2 secure boot check pass.
	 * 3. Special pattern in manifest indicate extract is needed, clear pattern to 0 after the extracted IMG2 is verified.
	 */
	if (SYSCFG_OTP_BootFromNor()) {
		BOOT_OTA_Extract();
	}
#endif

	/* step2: Select Slot according to Cert Version */
	ImgIndex = BOOT_OTA_SlotSelect();

	/* step2.1: boot fail if no valid, trap */
	if (ValidIMGNum == NONEVALIDIMG) {
		goto Fail;
	}

	/* step2.2: pick the APP slot for this boot by the ROM BootCnt */
	ImgIndex = OTA_Rollback_SelectApp(ImgIndex, ValidIMGNum);

	/* step3: check img from selected idx */
	for (i = 0; i < ValidIMGNum; i++) {

		/* step3.1: check cert if sboot enabled */
		FIH_CALL(BOOT_CertificateCheck, fih_rc, &Cert[ImgIndex], ImgIndex);

		/* step3.2: try another cert if bigger ver failed and smaller ver is valid */
		if (FIH_NOT_EQ(fih_rc, FIH_SUCCESS)) {
			ImgIndex = (ImgIndex + 1) % 2;
			continue;
		}

		/* step3.3: load and check img2 if cert passed */
		FIH_CALL(BOOT_OTA_LoadIMGAll, fih_rc, ImgIndex);

		/* step3.4: try another ver from cert if valid ver exist */
		if (FIH_NOT_EQ(fih_rc, FIH_SUCCESS)) {
			/* OTA1 and OTA2 share one MMU virtual address. when image header of one OTA is error, will cause another OTA fail, here invalid all D-cache to avoid corner case. */
			DCache_CleanInvalidate(0xFFFFFFFF, 0xFFFFFFFF);
			ImgIndex = (ImgIndex + 1) % 2;
			continue;
		} else {
			break;
		}
	}

	/* step4: check if boot pass */
	if (FIH_EQ(ValidIMGNum, i)) {
		goto Fail;
	}

#ifdef CONFIG_COMPRESS_OTA_IMG
	/* step4.1: the extracted IMG2 is verified, the package is not needed any more.
	 * ExtractClearAddr must be checked: ExtractOverrideIdx is also 0 when nothing was extracted. */
	if ((ExtractClearAddr != 0) && (ImgIndex == ExtractOverrideIdx)) {
		BOOT_OTA_ClearCompressFlag(ExtractClearAddr);
	}
#endif

	version = (u32)(Ver[ImgIndex] & 0xFFFFFFFF);
	RTK_LOGI(TAG, "IMG2 BOOT from OTA %d, Version: %x.%x \n", ImgIndex + 1, ((version >> 16) & 0xFFFF), (version & 0xFFFF));

	/* Save RSIP remap regs to retention RAM so the app can query the running OTA index
	 * (ota_get_cur_index) without accessing RSIP registers. Index by OTA_IMGID_x. */
	RRAM_DEV->OTA_IMG_REMAP[0] = RSIP_BASE->FLASH_MMU[0].RSIP_REMAPxOR;
	RRAM_DEV->OTA_IMG_REMAP[1] = RSIP_BASE->FLASH_MMU[1].RSIP_REMAPxOR;

	return ImgIndex;

Fail:
	RTK_LOGE(TAG, "OTA Certificate & IMG2 invalid, ret = %x, BOOT FAIL!!\n", fih_rc);

	/* step5: stuck and clear msp if boot fail */
	SBOOT_Validate_Fail_Stuck(FALSE);

	return RTK_FAIL;
}
