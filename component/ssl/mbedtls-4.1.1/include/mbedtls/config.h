/**
 * *****************************************************************************
 * @file    config.h
 * @author
 * @version V1.0.0
 * @date    2023-09-06
 * @brief
 * *****************************************************************************
 * @attention
 *
 * This module is a confidential and proprietary property of RealTek and
 * possession or use of this module requires written permission of RealTek.
 *
 * Copyright(c) 2023, Realtek Semiconductor Corporation. All rights reserved.
 * *****************************************************************************
 */

#ifndef SSL_CONFIG_H
#define SSL_CONFIG_H

#include "platform_autoconf.h"
#include "platform_stdlib.h"

/* 4.x has no legacy crypto API; the project must select the PSA branch (CONFIG_MBEDTLS_USE_LEGACY_API=n). */
#if defined(CONFIG_MBEDTLS_USE_LEGACY_API)
#error "mbedTLS 4.x supports the PSA API only: set CONFIG_MBEDTLS_USE_LEGACY_API=n"
#endif

/* 4.x removed mbedtls_ssl_conf_rng() (TLS always uses the PSA RNG). Keep the 3.x call sites unchanged: swallow the
 * call but still reference every argument so a static RNG callback does not trigger -Werror=unused-function. */
#define mbedtls_ssl_conf_rng(conf, f_rng, p_rng) ((void)(conf), (void)(f_rng), (void)(p_rng))

/*
 * TLS / X.509 layer configuration only. The crypto layer is configured
 * separately through TF_PSA_CRYPTO_CONFIG_FILE (psa/crypto_config_rtk.h).
 */
#if defined(CONFIG_RLE1509) || defined(CONFIG_RTL8720F) || defined(CONFIG_AMEBAGREEN2)
/* [A] SoCs ported to 4.1.1 (PSA drivers in hw_alt/, see crypto_driver_config_rtk.h). */
#include "ameba.h"
#include "mbedtls/mbedtls_config_rtk_tls.h"
#elif defined(CONFIG_AMEBAL2)
/* Still on 3.6.5 (v_MBEDTLS_VER); porting is not validated yet.
 * Fail loudly instead of silently falling back to the upstream config. */
#error "mbedTLS 4.1.1 is only ported for RLE1509, RTL8720F and amebagreen2 so far"
#else
#include "mbedtls/mbedtls_config.h"
#endif

/*
 * enable the support for TLS 1.3.
 */
#if defined(CONFIG_MBEDTLS_SSL_PROTO_TLS1_3) && CONFIG_MBEDTLS_SSL_PROTO_TLS1_3
#define MBEDTLS_SSL_PROTO_TLS1_3
#else
#undef MBEDTLS_SSL_PROTO_TLS1_3
#endif

#endif
