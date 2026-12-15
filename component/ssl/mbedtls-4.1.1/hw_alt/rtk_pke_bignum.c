/**
 * *****************************************************************************
 * @file    rtk_pke_bignum.c
 * @brief   PKE-accelerated modular exponentiation.
 * *****************************************************************************
 * @attention
 *
 * @note    4.x removed every *_ALT hook, and RSA has no PSA transparent-driver
 *          entry point of its own: psa_asymmetric_encrypt/decrypt and
 *          sign/verify_hash for RSA all end up in mbedtls_rsa_public() /
 *          mbedtls_rsa_private(). Both of those reach the engine through a
 *          single chokepoint, mbedtls_mpi_exp_mod_optionally_safe(), which is
 *          therefore where the hardware call is spliced in (see the RTK hunk in
 *          tf-psa-crypto/drivers/builtin/src/bignum.c). The hunk converts the
 *          mbedtls_mpi operands itself, so this file only sees byte strings
 *          and uses no mbedTLS (private) header.
 *
 * @note    Endianness: the PKE engine reads and writes little-endian byte
 *          buffers, which is exactly the in-memory layout of mbedtls_mpi limbs
 *          on this little-endian core, so limb arrays are handed over directly.
 *
 * @note    Constant-time: the engine is not constant time with respect to the
 *          exponent, so this path is only taken for RSA-sized operands where
 *          the software replacement would be prohibitively slow. Callers that
 *          need a secret-independent exponent must not enable this.
 *
 * This module is a confidential and proprietary property of RealTek and
 * possession or use of this module requires written permission of RealTek.
 *
 * Copyright(c) 2025, Realtek Semiconductor Corporation. All rights reserved.
 * *****************************************************************************
 */

#include "rtk_pke_bignum.h"

#include "ameba_soc.h"

/* The engine's RSA parameter window is PKE_RSA_PARAMETER_SIZE bytes wide. */
#define RTK_PKE_RSA_MAX_BYTES PKE_RSA_PARAMETER_SIZE
/* Below this size the software path is faster than the engine hand-off. */
#define RTK_PKE_RSA_MIN_BYTES 64

int rtk_pke_exp_mod_le(uint8_t *X, const uint8_t *A, size_t a_len, const uint8_t *E, size_t e_len,
					   const uint8_t *N, size_t n_len)
{
	if (n_len < RTK_PKE_RSA_MIN_BYTES || n_len > RTK_PKE_RSA_MAX_BYTES ||
		a_len == 0 || a_len > n_len ||
		e_len == 0 || e_len > RTK_PKE_RSA_MAX_BYTES) {
		return RTK_PKE_EXP_MOD_NOT_ACCEPTED;
	}

	if (pke_rsa_exp_mod(X, n_len, (uint8_t *) A, a_len, (uint8_t *) E, e_len, (uint8_t *) N, n_len) != RTK_SUCCESS) {
		return RTK_PKE_EXP_MOD_NOT_ACCEPTED;
	}
	return RTK_PKE_EXP_MOD_DONE;
}
