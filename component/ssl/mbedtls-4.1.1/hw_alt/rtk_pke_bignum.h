/**
 * *****************************************************************************
 * @file    rtk_pke_bignum.h
 * @brief   PKE-accelerated modular exponentiation for the builtin bignum layer.
 * *****************************************************************************
 * @attention
 *
 * This module is a confidential and proprietary property of RealTek and
 * possession or use of this module requires written permission of RealTek.
 *
 * Copyright(c) 2025, Realtek Semiconductor Corporation. All rights reserved.
 * *****************************************************************************
 */

#ifndef RTK_PKE_BIGNUM_H
#define RTK_PKE_BIGNUM_H

#include <stddef.h>
#include <stdint.h>

/* Return codes of rtk_pke_exp_mod_le(). */
#define RTK_PKE_EXP_MOD_DONE            0   /* X written */
#define RTK_PKE_EXP_MOD_NOT_ACCEPTED    1   /* operands out of range or engine error: run the software path */

/**
 * @brief  Compute X = A^E mod N on the PKE engine.
 * @note   Plain little-endian byte strings, so this file needs no mbedTLS header (the mbedtls_mpi side stays in
 *         the RTK hunk of tf-psa-crypto/drivers/builtin/src/bignum.c). The caller guarantees N odd and A < N.
 * @param  X      Output, n_len bytes.
 * @retval RTK_PKE_EXP_MOD_DONE / RTK_PKE_EXP_MOD_NOT_ACCEPTED
 */
int rtk_pke_exp_mod_le(uint8_t *X, const uint8_t *A, size_t a_len, const uint8_t *E, size_t e_len,
					   const uint8_t *N, size_t n_len);

#endif /* RTK_PKE_BIGNUM_H */
