/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _NOR_FLASH_OTP_H_
#define _NOR_FLASH_OTP_H_

#include "nor_flash.h"

/* ==========================================================================
 * NOR flash Security Register OTP.
 *
 * ##########################################################################
 * # CHECK THE CFG AGAINST THE DATASHEET OF THE FITTED PART. Security Register
 * # access is not standardised: opcodes, region addresses, dummy bytes and
 * # lock-bit positions differ between vendors and between parts of one vendor.
 * # The cfg is passed to every nor_otp_*() call. A cfg that does not match the
 * # fitted part can program the wrong address, including the main array where
 * # the boot image lives.
 * #
 * # nor_otp_cfg_default is the common Winbond-compatible layout, verified on
 * # PUYA PY25Q32HB (read, program, 0->1 refusal and LB3 lock). Use it only
 * # after confirming the fitted part has the same layout; otherwise fill a
 * # struct nor_otp_cfg from its datasheet.
 * ##########################################################################
 *
 * Only the Security Register model is covered: a few small regions at fixed
 * addresses outside the main array, programmed one page at a time, each with its
 * own one-time lock bit LBx in a status register. Parts that need an ENSO/EXSO
 * secured-OTP mode, an OTP-enable status bit, PPB, or that carve OTP out of the
 * main array are not supported.
 *
 * OTP bits only go 1 -> 0 and cannot be erased, and LBx is permanent: a write
 * and a lock cannot be undone. The Security Register can be read by anyone, so
 * it must not hold secrets.
 *
 * Call from task context only, never from an ISR: every call takes the flash
 * lock, which suspends the scheduler and waits for the other core. A program is
 * waited for by polling WIP with no timeout, the same as a main-array write.
 * ========================================================================== */

#define NOR_OTP_MAX_REGIONS   4
#define NOR_OTP_MAX_DUMMY     4

/* Fill every field from the datasheet of the fitted part - see above.
 *
 *   n_regions     number of regions, 1..NOR_OTP_MAX_REGIONS
 *   rd_cmd        read opcode, sent in 1IO with an address phase
 *   rd_dummy      dummy BYTES between the address and the data, 0..NOR_OTP_MAX_DUMMY.
 *                 They are clocked in as data, so the boot driver's 1IO read
 *                 dummy cycle must be 0; a cfg is rejected otherwise.
 *   pp_cmd        program opcode, sent in 1IO with an address phase. On most parts
 *                 this is NOT the 0x02 Page Program: 0x02 at these addresses writes
 *                 the main array.
 *   region_size   bytes per region
 *   page_size     program unit, a power of two; a program never crosses it
 *   base, stride  address of region n is base + n * stride, stride >= region_size,
 *                 in the address space
 *                 rd_cmd/pp_cmd decode. The address phase follows the SPIC address
 *                 length (3 or 4 bytes); check the datasheet for 4-byte mode.
 *   lb[n]         status-register bit locking region n, 1 = locked. The register
 *                 is read and written through the strategy of the boot driver, so
 *                 the other bits sharing it are kept. */
struct nor_otp_cfg {
	u8  n_regions;
	u8  rd_cmd;
	u8  rd_dummy;
	u8  pp_cmd;
	u16 region_size;
	u16 page_size;
	u32 base;
	u32 stride;
	struct nor_reg_bit lb[NOR_OTP_MAX_REGIONS];
};

/* Default cfg - see the warning at the top of this file:
 *   3 regions of 256 bytes at 0x1000 / 0x2000 / 0x3000, page 256
 *   read 0x48 with 1 dummy byte, program 0x42
 *   LB1..LB3 = SR2 bit3..bit5 */
extern const struct nor_otp_cfg nor_otp_cfg_default;

/* nor_otp_read()/nor_otp_write(): region is 0..n_regions-1, offs and len are
 * within the region.
 *
 * Returns RTK_SUCCESS, or:
 *   -RTK_ERR_BADARG   NULL or malformed cfg, bad region or range,
 *                     NULL buffer, buffer in flash, write to a locked region,
 *                     or a write that would turn a 0 bit back to 1 (nothing is
 *                     programmed then). Use nor_otp_is_locked() to tell them apart.
 *   -RTK_ERR_IO       a status register could not be read or written, or the data
 *                     read back after a write does not match */
int nor_otp_read(const struct nor_otp_cfg *cfg, u32 region, u32 offs, u32 len, void *buf);
int nor_otp_write(const struct nor_otp_cfg *cfg, u32 region, u32 offs, u32 len, const void *buf);

/* Set LBx. PERMANENT. Returns RTK_SUCCESS, also when already locked. */
int nor_otp_lock(const struct nor_otp_cfg *cfg, u32 region);

/* Returns 1 locked, 0 not locked, or a negative error as above. */
int nor_otp_is_locked(const struct nor_otp_cfg *cfg, u32 region);

#endif /* _NOR_FLASH_OTP_H_ */
