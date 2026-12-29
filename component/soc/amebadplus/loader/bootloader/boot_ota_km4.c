/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"
#include "boot_security_km4.h"
#include "boot_ota_km4.h"
#include "ameba_ota_rollback.h"
#ifdef CONFIG_COMPRESS_OTA_IMG
#include "ameba_boot_lzma.h"
#endif

static const char *const TAG = "BOOT";
static Certificate_TypeDef Cert[2]; //Certificate of SlotA & SlotB
static Manifest_TypeDef Manifest[2]; //Manifest of SlotA & SlotB
u8 Signature[2][SIGN_MAX_LEN];
s64 Ver[2] = {0};  //32-bit full version

/* Secure boot enable flags (defined in boot_security_km4.c) */
extern u8 SecureBootEn;
extern u8 SecureBootEn_PQC;

static const u32 ImagePattern[2] = {
	APP_IMAGE_PATTERN_1, APP_IMAGE_PATTERN_2,
};

static const u32 CompressFlag[2] = {
	0x504D4F43, 0x53534552,
};

static u8 ValidIMGNum = 0;
/*
* @brif	OTA start address. Because KM0 & KM4 IMG2 are combined, users only need to set the start address of KM0 IMG2.
*  In each entry, the first address is OTA1 address(SlotA address), the second address is OTA2 address (SlotB address)
*/
u32 OTA_Region[IMG_TYPE_CNT][2] = {0};

/**
  * @brief  Get manifest size based on version field
  * @param  Manifest: Pointer to manifest structure
  * @retval Size of manifest (MANIFEST_SIZE_4K_ALIGN or MANIFEST_SIZE_8K_ALIGN)
  */
u32 BOOT_OTA_GetManifestSize(Manifest_TypeDef *Manifest)
{
	if (Manifest->Ver == MANIFEST_VERSION_8KB) {
		return MANIFEST_SIZE_8K_ALIGN;
	} else {
		/* Default to 4KB for backward compatibility */
		return MANIFEST_SIZE_4K_ALIGN;
	}
}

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
	s64 VN_CERT; //32-bit full version in OTP
	u8 ImgIndex, i;

	/* ----1 load certificate(Slot A & Slot B) from flash to SRAM, get full version and check validation---- */
	for (i = 0; i < 2; i++) {
		_memcpy((void *)&Cert[i], (void *)OTA_Region[IMG_CERT][i], sizeof(Certificate_TypeDef));

		if ((_memcmp(Cert[i].Pattern, ImagePattern, sizeof(ImagePattern)) == 0) && (Cert[i].TableSize <= sizeof(Certificate_TypeDef))) {
			/* Update 8K certificate size if cert version is 2 */
			if (Cert[i].Ver >= CERT_VERSION_8KB) {
				OTA_Region[IMG_IMG2][i] = OTA_Region[IMG_CERT][i] + CERT_SIZE_8K_ALIGN;
			}

			/*do signature copy only when cert valid*/
			_memcpy((void *)&Signature[i], (void *)(OTA_Region[IMG_CERT][i] + Cert[i].TableSize), SIGN_MAX_LEN);
			_memcpy((void *)&Manifest[i], (void *)OTA_Region[IMG_IMG2][i], sizeof(Manifest_TypeDef)); // load img2 manifest together

			MajorVer[i] = (u16)Cert[i].MajorKeyVer;
			MinorVer[i] = (u16)Cert[i].MinorKeyVer;
			Vertemp = (MajorVer[i] << 16) | MinorVer[i]; // get 32-bit full version number
			Ver[i] = (s64)Vertemp;
		} else {
			Ver[i] = -1;
		}
	}

	/* ---------------------------------2 Get bootldr version in OTP if anti-rollback --------------------------------- */
	VN_CERT = BOOT_OTA_GetCertRollbackVer();

	/* ---------------------------------3 Check full KeyVerion in certificate--------------------------------- */
	if ((VN_CERT > Ver[0]) && (VN_CERT > Ver[1])) {
		ValidIMGNum = NONEVALIDIMG;
	} else if ((VN_CERT <= Ver[0]) && (VN_CERT <= Ver[1])) {
		ValidIMGNum = TWOVALIDIMG;
	} else {
		ValidIMGNum = ONEVALIDIMG;
	}

	ImgIndex = (Ver[0] >= Ver[1]) ? BOOT_FROM_OTA1 : BOOT_FROM_OTA2;
	return ImgIndex;
}

/* The address and the size in a sub-image header are not authenticated before the image is copied.
 * Only the memory space and the bootloader's own memory are checked, not how the layout divides it.
 * A copy may go anywhere in SRAM or PSRAM, in the non-secure or the secure alias, whose limits are
 * SRAM_END and PSRAM_END of the layout. Peripherals are outside of both. It must not overlap:
 *  - the RAM that is fixed for KM0 and KM4: ROM BSS, MSP and the bootloader (IMG1 slot), from SRAM_BASE
 *    to the end of the IMG1 slot, except the part of KM4_ROMBSS_RAM_COM behind the ROM BSS, which holds
 *    the IMG2 entry, IPC RAM and PMC RAM that the sub-images are loaded to.
 * The loader does not link the ROM symbols, so the end of the ROM BSS in KM4_ROMBSS_RAM_COM is the ROM
 * constant: __rom_bss_end__ in project_km4/ld/ameba_rom_symbol_acut.ld:402 (start is :385, 0x20004000). */
#define BOOT_ROM_BSS_COM_END	0x200048E0
/* true if [addr, addr + len) and [start, end) have a byte in common, without adding addr and len */
static bool BOOT_RangeOverlap(u32 addr, u32 len, u32 start, u32 end)
{
	return (addr < end) && ((addr >= start) || (len > (start - addr)));
}

static bool BOOT_SubImgDstValid(u32 DstAddr, u32 Len)
{
	u32 FixedEnd = (u32)__rtk_fixed_addr__ + (u32)__img1_sram_size__;
	u32 ComEnd = (u32)__km4_romcom_ram_end__;
	u32 Alias;

	for (Alias = 0; Alias <= TZ_IDAU_SEC_OFFSET; Alias += TZ_IDAU_SEC_OFFSET) {
		if (BOOT_RangeOverlap(DstAddr, Len, SRAM_BASE + Alias, BOOT_ROM_BSS_COM_END + Alias)
			|| BOOT_RangeOverlap(DstAddr, Len, ComEnd + Alias, FixedEnd + Alias)) {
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
		_memcpy((void *)&ImgHdr, (void *)StartAddr, IMAGE_HEADER_LEN);

		if ((ImgHdr.signature[0] != APP_IMAGE_PATTERN_1) || (ImgHdr.signature[1] != APP_IMAGE_PATTERN_2)) {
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

		/* If not XIP sub-image, then copy it to specific address (include the IMAGE_HEADER)*/
		if ((!IS_FLASH_ADDR(DstAddr)) && (Len > IMAGE_HEADER_LEN)) {
			_memcpy((void *)DstAddr, (void *)StartAddr, Len);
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


/* start addr --> logical addr */
void BOOT_OTFCheck(u32 start_addr, u32 end_addr, u32 IV_index, u32 OTF_index)
{
	u32 mode;

	/* 1. check if RSIP enable */
	if (SYSCFG_OTP_RSIPEn() == FALSE) {
		return;
	}

	if (IS_FLASH_ADDR(start_addr) && IS_FLASH_ADDR(end_addr)) {
		RTK_LOGI(TAG, "IMG2 OTF EN\n");
		mode = SYSCFG_OTP_RSIPMode();

		switch (mode) {
		case RSIP_XTS_MODE:
			mode = OTF_XTS_MODE;
			break;
		case RSIP_CTR_MODE:
			mode = OTF_CTR_MODE;
			break;
		default:
			RTK_LOGE(TAG, "OTF Mode error\r\n");
			return;
		}

		RSIP_OTF_Enable(OTF_index, start_addr, end_addr, ENABLE, IV_index, mode);
		RSIP_OTF_Cmd(ENABLE);
	}

	return;
}

/* Load km0/km4 img and check pattern if secure boot enabled*/
u8 BOOT_OTA_LoadIMGAll(u8 ImgIndex)
{
	SubImgInfo_TypeDef SubImgInfo[10];
	u32 LogAddr, PhyAddr, ImgAddr, TotalLen = 0;
	u8 Cnt;
	u8 i;
	u32 Index = 0;
	u8 ret;

	char *Km0Label[] = {"KM0 XIP IMG", "KM0 SRAM", "KM0 PSRAM", "KM0 ENTRY"};
	char *Km4Label[] = {"KM4 XIP IMG", "KM4 SRAM", "KM4 PSRAM", "KM4 ENTRY"};

	PhyAddr = OTA_Region[IMG_IMG2][ImgIndex];

	/* set IMG2 IV */
	BOOT_RSIPIvSet(&Manifest[ImgIndex], RSIP_IV1);

	/* remap KM0 XIP image */
	PhyAddr += BOOT_OTA_GetManifestSize(&Manifest[ImgIndex]);
	LogAddr = (u32)__km0_flash_text_start__ - IMAGE_HEADER_LEN;

	RSIP_MMU_Config(MMU_ID1, LogAddr, LogAddr + 0x01000000 - 0x20, PhyAddr);
	RSIP_MMU_Cmd(MMU_ID1, ENABLE);
	RSIP_MMU_Cache_Clean();
	/*KM0 IMG2 RSIP configurations*/
	BOOT_OTFCheck(LogAddr, LogAddr + 0x01000000 - 0x20, RSIP_IV1, RSIP_REGION1);

	/* KM0 XIP & SRAM, read with virtual addr in case of encryption */
	Cnt = sizeof(Km0Label) / sizeof(char *);
	ImgAddr = LogAddr;
	if (BOOT_LoadSubImage(&SubImgInfo[Index], ImgAddr, Cnt, Km0Label, TRUE) == FALSE) {
		return FALSE;
	}

	for (i = 0; i < Cnt; i++) {
		TotalLen += SubImgInfo[i].Len;
	}
	Index += Cnt;

	/* remap KM4 XIP image */
	PhyAddr += TotalLen;
	LogAddr = (u32)__km4_flash_text_start__ - IMAGE_HEADER_LEN;

	RSIP_MMU_Config(MMU_ID2, LogAddr, LogAddr + 0x01000000 - 0x20, PhyAddr);
	RSIP_MMU_Cmd(MMU_ID2, ENABLE);
	RSIP_MMU_Cache_Clean();

	BOOT_OTFCheck(LogAddr, LogAddr + 0x01000000 - 0x20, RSIP_IV1, RSIP_REGION2);

	/* KM4 XIP & SRAM, read with virtual addr in case of encryption */
	Cnt = sizeof(Km4Label) / sizeof(char *);
	ImgAddr = LogAddr;
	if (BOOT_LoadSubImage(&SubImgInfo[Index], ImgAddr, Cnt, Km4Label, TRUE) == FALSE) {
		return FALSE;
	}

	/* Get RDP image Addr */
	for (i = 0; i < Cnt; i++) {
		PhyAddr += SubImgInfo[Index + i].Len;
	}
	Index += Cnt;

	/* check if TrustZone enabled - try to load IMG3 */
#if defined (CONFIG_TRUSTZONE_EN) && (CONFIG_TRUSTZONE_EN == 1U)
	if (BOOT_DecRDPImg(PhyAddr, Manifest[ImgIndex].RsipIV, &SubImgInfo[Index], &Cnt) == FALSE) {
		return FALSE;
	}
	Index += Cnt;
#endif

	assert_param(Index <= sizeof(SubImgInfo) / sizeof(SubImgInfo_TypeDef));

	/* IMG2(KM0 and KM4) ECC verify if need */
	ret = BOOT_SignatureCheck(&Manifest[ImgIndex], SubImgInfo, Index, &Cert[ImgIndex], KEYID_NSPE);
	if (ret != 0) {
		return FALSE;
	}

#ifdef CONFIG_IMG1_PQC_SBOOT
	/* IMG2(KM0 and KM4) PQC verify if manifest version >= 2 (dual verification) */
	if (ret == 0) {
		ret = BOOT_SignatureCheck_PQC(&Manifest[ImgIndex], &Cert[ImgIndex], ImgIndex, KEYID_NSPE_PQC);
	}
#endif

	if (ret != 0) {
		return FALSE;
	}

	/* Calculate and validate image hash AFTER both signature verifications pass.*/
	CRYPTO_SHA_Init(NULL);
	ret = SBOOT_Validate_ImgHash(Manifest[ImgIndex].HashAlg, Manifest[ImgIndex].ImgHash, SubImgInfo, Index);
	if (ret != 0) {
		goto SBOOT_FAIL;
	}

	RTK_LOGI(TAG, "IMG2 VERIFY PASS\n");

	return TRUE;

SBOOT_FAIL:
	RTK_LOGE(TAG, "IMG2 VERIFY FAIL, ret = %d\n", ret);
	/* clear copied image */
	for (i = 0; i < Index; i++) {
		if (!IS_FLASH_ADDR(SubImgInfo[i].Addr)) {
			_memset((void *)SubImgInfo[i].Addr, 0, SubImgInfo[i].Len);
			DCache_CleanInvalidate(SubImgInfo[i].Addr, SubImgInfo[i].Len);
		}
	}
	return FALSE;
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
	s64 VN_CERT; //32-bit full version in OTP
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

	/* ---------------------------------2 Get anti-rollback version in OTP --------------------------------- */
	VN_CERT = (s64)BOOT_OTA_GetCertRollbackVer();

	/* ---------------------------------3 Check full KeyVerion in certificate--------------------------------- */
	if ((VN_CERT > Ver[0]) && (VN_CERT > Ver[1])) {
		/* No IMG Valid, let BOOT_OTA_IMG2 handle this */
		ValidIMGNum = NONEVALIDIMG;
	} else if ((VN_CERT <= Ver[0]) && (VN_CERT <= Ver[1])) {
		ValidIMGNum = TWOVALIDIMG;
	} else {
		ValidIMGNum = ONEVALIDIMG;
	}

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
	u8 ret;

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
		SubImgInfo[0].Addr = ExtractAddr + BOOT_OTA_GetManifestSize(pManifest);
		SubImgInfo[0].Len = pManifest->ImgSize;

		ret = BOOT_Extract_SignatureCheck(pManifest, SubImgInfo, 1);

		/* 2. Extract to override other slot After Check Pass */
		if (ret == 0) {
			RTK_LOGI(TAG, "Extract from 0x%x to Override 0x%x, Compress Len is 0x%x\n", SubImgInfo[0].Addr, OverrideAddr, SubImgInfo[0].Len);

			/* OverrideIdx is 0 or 1 */
			flash_get_layout_info(IMG_APP_OTA1 + OverrideIdx, &OverrideStart, &OverrideEnd);
			assert_param(OverrideStart == OverrideAddr);

			bootLzma_buffer_set(__km4_bd_ram_start__);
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
	u8 ImgIndex = 0;
	u8 ret, i;
	u32 version;

	/* step 1: init OTA region */
	BOOT_OTA_Region_Init();

#ifdef CONFIG_COMPRESS_OTA_IMG
	/* 1. OTA2 is made up of manifest & an newer compressed OTA1 IMG.
	 * 2. Extract OTA2 to override OTA1 After OTA2 secure boot check pass.
	 * 3. Special pattern in manifest indicate extract is needed, clear pattern to 0 after the extracted IMG2 is verified.
	 */
	BOOT_OTA_Extract();
#endif

	/* step2: Select Slot according to Cert Version */
	ImgIndex = BOOT_OTA_SlotSelect();

	/* step2.1: boot fail if no valid, trap */
	if (ValidIMGNum == NONEVALIDIMG) {
		goto Fail;
	}

	/* step2.2: pick the APP slot for this boot by the ROM BootCnt */
	ImgIndex = OTA_Rollback_SelectApp(ImgIndex, ValidIMGNum);

	version = (u32)(Ver[ImgIndex] & 0xFFFFFFFF);
	/* step3: check img from selected idx */
	for (i = 0; i < ValidIMGNum; i++) {

		/* step3.1: check cert if sboot enabled */
		ret = BOOT_CertificateCheck(&Cert[ImgIndex], ImgIndex);

#ifdef CONFIG_IMG1_PQC_SBOOT
		/* step3.1.5: check PQC cert if manifest version >= 2 (dual verification) */
		if (ret == 0) {
			ret = BOOT_CertificateCheck_PQC(&Manifest[ImgIndex], &Cert[ImgIndex], ImgIndex);
		}
#endif
		/* step3.2: try another cert if bigger ver failed and smaller ver is valid */
		if (ret != 0) {
			ImgIndex = (ImgIndex + 1) % 2;
			continue;
		}

		/* step3.3: load and check img2 if cert passed */
		ret = BOOT_OTA_LoadIMGAll(ImgIndex);

		/* step3.4: try another ver from cert if valid ver exist */
		if (ret != TRUE) {
			/* OTA1 and OTA2 share one MMU virtual address. when image header of one OTA is error, will cause another OTA fail, here invalid all D-cache to avoid corner case. */
			DCache_CleanInvalidate(0xFFFFFFFF, 0xFFFFFFFF);
			ImgIndex = (ImgIndex + 1) % 2;
			continue;
		} else {
			break;
		}
	}

	/* step4: check if boot pass */
	if (i == ValidIMGNum) {
		goto Fail;
	}

#ifdef CONFIG_COMPRESS_OTA_IMG
	/* step4.1: the extracted IMG2 is verified, the package is not needed any more.
	 * ExtractClearAddr must be checked: ExtractOverrideIdx is also 0 when nothing was extracted. */
	if ((ExtractClearAddr != 0) && (ImgIndex == ExtractOverrideIdx)) {
		BOOT_OTA_ClearCompressFlag(ExtractClearAddr);
	}
#endif

#ifdef CONFIG_TRUSTZONE
	PRAM_START_FUNCTION Image3EntryFun = (PRAM_START_FUNCTION)__ram_image3_start__;
	Image3EntryFun->VectorNS = (u32)&Manifest[ImgIndex];
#endif

	version = (u32)(Ver[ImgIndex] & 0xFFFFFFFF);
	RTK_LOGI(TAG, "IMG2 BOOT from OTA %d, Version: %x.%x \n", ImgIndex + 1, ((version >> 16) & 0xFFFF), (version & 0xFFFF));

	/* Save RSIP remap regs to retention RAM so the app can query the running OTA index
	 * (ota_get_cur_index) without accessing RSIP registers. Index by OTA_IMGID_x. */
	RRAM_DEV->OTA_IMG_REMAP[0] = RSIP_BASE->FLASH_MMU[0].RSIP_REMAPxOR;
	RRAM_DEV->OTA_IMG_REMAP[1] = RSIP_BASE->FLASH_MMU[1].RSIP_REMAPxOR;

	return ImgIndex;

Fail:
	RTK_LOGE(TAG, "OTA Certificate & IMG2 invalid, BOOT FAIL!!\n");

	/* step5: stuck and clear msp if boot fail */
	BOOT_Validate_Fail_Stuck();

	return 0;
}
