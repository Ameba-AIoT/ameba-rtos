#ifndef _EXAMPLE_WIFICAST_SECURITY_H_
#define _EXAMPLE_WIFICAST_SECURITY_H_

#include "../wificast_defs.h"
#include "os_wrapper.h"
#include "PinNames.h"
#include "serial_api.h"
#include "serial_ex_api.h"
#if defined(CONFIG_MBEDTLS_USE_LEGACY_API)
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecdh.h"
#define WIFICAST_ECC_PUBKEY_MAX   MBEDTLS_ECP_MAX_PT_LEN
#define WIFICAST_ECC_PRIVKEY_MAX  MBEDTLS_ECP_MAX_BYTES
#else
#include "psa/crypto.h"
/* 4.x: MBEDTLS_ECP_MAX_* are private, size from the public PSA macros */
#define WIFICAST_ECC_PUBKEY_MAX   PSA_KEY_EXPORT_ECC_PUBLIC_KEY_MAX_SIZE(PSA_VENDOR_ECC_MAX_CURVE_BITS)
#define WIFICAST_ECC_PRIVKEY_MAX  PSA_BITS_TO_BYTES(PSA_VENDOR_ECC_MAX_CURVE_BITS)
#endif

#define UART_IDX  0
#define UART_BAUD_RATE 1500000
#define UART_TX_PIN    PA_26
#define UART_RX_PIN    PA_27

#define UART_RX_BUF_SZ	200

/**
 * @brief Keypair info
 */
struct example_keypair {
	u8 pubkey[WIFICAST_ECC_PUBKEY_MAX];   /* ecdh public key */
	int pubkey_len;                       /* ecdh public key length */
	u8 privkey[WIFICAST_ECC_PRIVKEY_MAX]; /* ecdh private key */
	int privkey_len;                      /* ecdh private key length */
	u8 shared_key[WIFICAST_ECC_PUBKEY_MAX];/* ecdh shared key */
	int shared_key_len;                   /* ecdh shared key length */
};

#endif /* _EXAMPLE_WIFICAST_SECURITY_H_ */
