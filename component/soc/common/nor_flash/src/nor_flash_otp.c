/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nor_flash_otp.h"
#include "nor_flash.h"

static const char *const TAG = "NORFLASH";

/* ==========================================================================
 * Security Register OTP - see nor_flash_otp.h. The engine only sequences; every
 * part-specific value comes from the struct nor_otp_cfg passed in, either
 * nor_otp_cfg_default or one the caller filled from the datasheet.
 *
 * Only the code flash (the XIP flash on SPIC) is driven. The data flash is not:
 * its XIP-safe lock and status-register helpers do not exist yet.
 *
 * Built into image2 only, and only what a caller references is linked: the
 * image is compiled with -ffunction-sections and linked with --gc-sections.
 * ========================================================================== */

/* Verified on PUYA PY25Q32HB; see nor_flash_otp.h before using it on another part. */
const struct nor_otp_cfg nor_otp_cfg_default = {
	.n_regions   = 3,
	.rd_cmd      = 0x48,
	.rd_dummy    = 1,
	.pp_cmd      = 0x42,
	.region_size = 256,
	.page_size   = 256,
	.base        = 0x1000,
	.stride      = 0x1000,
	.lb          = { { NOR_SR2, BIT(3) }, { NOR_SR2, BIT(4) }, { NOR_SR2, BIT(5) } },
};

/* Bytes read per chunk when checking or verifying a write. Bounds the stack. */
#define NOR_OTP_CHUNK   32

/* Program one page-bounded piece with two self-contained ROM calls, each of
 * which enters and leaves SPIC user mode itself, so no instruction is fetched
 * from flash while user mode is active.
 *
 * WREN: ROM has no standalone write enable. FLASH_SetStatus() with no data
 * enters user mode, sends WREN, then the zero-length command (WREN again) and
 * waits for WIP before leaving, so the latch is set on return. WEL is device
 * state and survives the return to auto mode.
 *
 * Program: FLASH_TxBasic() sends cmd + address + data in 1IO and waits for WIP
 * before leaving user mode, like FLASH_TxData() does for a main-array write.
 *
 * Do not split either step into FLASH_UserMode_Enter() / *_InUserMode() calls
 * from here: returning into XIP code while user mode is active hangs on the
 * first instruction-cache miss. The flash lock is held across both steps. */
static void nor_otp_pp(u8 cmd, u32 addr, u32 len, u8 *data)
{
	FLASH_SetStatus(flash_init_para.FLASH_cmd_wr_en, 0, NULL);
	FLASH_TxBasic(cmd, addr, len, data);
}

/* Reject a cfg that cannot be driven safely, so a half-filled transcription of a
 * datasheet fails every call instead of reaching the device. */
static int nor_otp_cfg_ok(const struct nor_otp_cfg *cfg)
{
	u32 i;

	if (cfg == NULL) {
		return 0;
	}

	if (cfg->n_regions == 0 || cfg->n_regions > NOR_OTP_MAX_REGIONS || cfg->region_size == 0 || cfg->page_size == 0 ||
		(cfg->page_size & (cfg->page_size - 1)) != 0 || cfg->rd_cmd == 0 || cfg->pp_cmd == 0 || cfg->rd_dummy > NOR_OTP_MAX_DUMMY) {
		RTK_LOGE(TAG, "bad otp cfg\n");
		return 0;
	}

	/* Overlapping regions defeat the per-region lock: a write through region n
	 * would reach cells of region n + 1, whose LB is not checked. */
	if (cfg->n_regions > 1 && cfg->stride < cfg->region_size) {
		RTK_LOGE(TAG, "otp cfg: regions overlap\n");
		return 0;
	}

	/* rd_dummy is consumed in software; a hardware 1IO dummy phase would add to it */
	if (flash_init_para.FLASH_rd_dummy_cycle[Spic1IOBitMode] != 0) {
		RTK_LOGE(TAG, "otp: 1IO dummy %d\n", flash_init_para.FLASH_rd_dummy_cycle[Spic1IOBitMode]);
		return 0;
	}

	for (i = 0; i < cfg->n_regions; i++) {
		if (cfg->lb[i].reg == NOR_SR_NONE || cfg->lb[i].mask == 0) {
			RTK_LOGE(TAG, "otp cfg: no LB%d\n", i);
			return 0;
		}
	}

	return 1;
}

static int nor_otp_range_ok(const struct nor_otp_cfg *cfg, u32 region, u32 offs, u32 len, const void *buf)
{
	return region < cfg->n_regions && buf != NULL && len != 0 && offs < cfg->region_size && len <= cfg->region_size - offs;
}

/* The dummy bytes are clocked in as data and dropped: FLASH_RxBasic() sends the
 * address with no dummy phase. */
static void nor_otp_rx(const struct nor_otp_cfg *cfg, u32 addr, u32 len, u8 *buf)
{
	u8 tmp[NOR_OTP_MAX_DUMMY + NOR_OTP_CHUNK];
	u32 n;

	while (len != 0U) {
		n = MIN(len, NOR_OTP_CHUNK);
		FLASH_RxBasic(cfg->rd_cmd, addr, cfg->rd_dummy + n, tmp);
		_memcpy(buf, &tmp[cfg->rd_dummy], n);
		addr += n;
		buf += n;
		len -= n;
	}
}

/* Caller holds the flash lock. */
static int nor_otp_locked(const struct nor_otp_cfg *cfg, u32 region)
{
	u8 val;

	if (nor_sr_read(&xip_flash, cfg->lb[region].reg, &val) != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}

	return (val & cfg->lb[region].mask) ? 1 : 0;
}

/* Caller holds the flash lock and has checked the arguments. */
static int nor_otp_program(const struct nor_otp_cfg *cfg, u32 addr, u32 len, const u8 *buf)
{
	u8 cur[NOR_OTP_CHUNK];
	u32 done, n, i;

	/* OTP bits only go 1 -> 0: refuse the whole write before programming any of
	 * it if a single bit would have to go back to 1. */
	for (done = 0; done < len; done += n) {
		n = MIN(len - done, NOR_OTP_CHUNK);
		nor_otp_rx(cfg, addr + done, n, cur);
		for (i = 0; i < n; i++) {
			if ((cur[i] & buf[done + i]) != buf[done + i]) {
				return -RTK_ERR_BADARG;
			}
		}
	}

	/* Split at page boundaries: a program that crosses one wraps inside the page */
	for (done = 0; done < len; done += n) {
		n = MIN(len - done, cfg->page_size - ((addr + done) & (cfg->page_size - 1)));
		nor_otp_pp(cfg->pp_cmd, addr + done, n, (u8 *)&buf[done]);
	}

	for (done = 0; done < len; done += n) {
		n = MIN(len - done, NOR_OTP_CHUNK);
		nor_otp_rx(cfg, addr + done, n, cur);
		if (_memcmp(cur, &buf[done], n) != 0) {
			RTK_LOGE(TAG, "otp verify fail at %x\n", addr + done);
			return -RTK_ERR_IO;
		}
	}

	return RTK_SUCCESS;
}

int nor_otp_read(const struct nor_otp_cfg *cfg, u32 region, u32 offs, u32 len, void *buf)
{
	if (!nor_otp_cfg_ok(cfg) || !nor_otp_range_ok(cfg, region, offs, len, buf) || IS_FLASH_ADDR((u32)buf)) {
		return -RTK_ERR_BADARG;
	}

	FLASH_Write_Lock();
	nor_otp_rx(cfg, cfg->base + region * cfg->stride + offs, len, buf);
	FLASH_Write_Unlock();

	return RTK_SUCCESS;
}

int nor_otp_write(const struct nor_otp_cfg *cfg, u32 region, u32 offs, u32 len, const void *buf)
{
	int ret;

	/* The data is sent from user mode, when the flash cannot be read */
	if (!nor_otp_cfg_ok(cfg) || !nor_otp_range_ok(cfg, region, offs, len, buf) || IS_FLASH_ADDR((u32)buf)) {
		return -RTK_ERR_BADARG;
	}

	FLASH_Write_Lock();
	ret = nor_otp_locked(cfg, region);
	if (ret == 0) {
		ret = nor_otp_program(cfg, cfg->base + region * cfg->stride + offs, len, buf);
	} else if (ret == 1) {
		ret = -RTK_ERR_BADARG;
	}
	FLASH_Write_Unlock();

	return ret;
}

int nor_otp_lock(const struct nor_otp_cfg *cfg, u32 region)
{
	int ret;

	if (!nor_otp_cfg_ok(cfg) || region >= cfg->n_regions) {
		return -RTK_ERR_BADARG;
	}

	FLASH_Write_Lock();
	ret = nor_otp_locked(cfg, region);
	if (ret == 0) {
		/* Read-modify-write through the strategy: QE, BP, CMP and SRP sharing
		 * the register are carried along, and the bit is read back. */
		ret = (nor_sr_set_bits(&xip_flash, cfg->lb[region].reg, cfg->lb[region].mask) == RTK_SUCCESS) ? RTK_SUCCESS : -RTK_ERR_IO;
	} else if (ret == 1) {
		ret = RTK_SUCCESS;
	}
	FLASH_Write_Unlock();

	return ret;
}

int nor_otp_is_locked(const struct nor_otp_cfg *cfg, u32 region)
{
	int ret;

	if (!nor_otp_cfg_ok(cfg) || region >= cfg->n_regions) {
		return -RTK_ERR_BADARG;
	}

	FLASH_Write_Lock();
	ret = nor_otp_locked(cfg, region);
	FLASH_Write_Unlock();

	return ret;
}
