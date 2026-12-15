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

/* 3.x is used with the legacy crypto API only; the PSA branch (CONFIG_MBEDTLS_USE_LEGACY_API=n) needs mbedTLS 4.x. */
#if !defined(CONFIG_MBEDTLS_USE_LEGACY_API)
#error "mbedTLS 3.x supports the legacy API only (PSA is not supported): set CONFIG_MBEDTLS_USE_LEGACY_API=y"
#endif

/*
 * we select different Mbedtls configuration files according to different target.
 */
#if defined(CONFIG_AMEBAGREEN2) || defined(CONFIG_AMEBAL2) || defined(CONFIG_AMEBAPRO3)
#include "ameba.h"
#include "mbedtls/mbedtls_config_green2.h"
#elif defined(CONFIG_RTL8720F)
#include "ameba.h"
#include "mbedtls/mbedtls_config_rtl8720f.h"
#elif defined(CONFIG_RLE1509)
#include "ameba.h"
#include "mbedtls/mbedtls_config_rle1509.h"
#elif defined(CONFIG_AMEBALITE) || defined(CONFIG_AMEBASMART) || defined(CONFIG_AMEBADPLUS)
#include "mbedtls/mbedtls_config_legacy.h"
#else
#include "mbedtls/mbedtls_config.h"
#endif

#if defined(CONFIG_MBEDTLS_THREADING)
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT
#endif

/*
 * enable the support for TLS 1.3.
 */
#if defined(CONFIG_MBEDTLS_SSL_PROTO_TLS1_3) && CONFIG_MBEDTLS_SSL_PROTO_TLS1_3
#define MBEDTLS_SSL_PROTO_TLS1_3
#ifndef MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_PSA_CRYPTO_C
#endif
#else
#undef MBEDTLS_SSL_PROTO_TLS1_3
#endif

#if defined(CONFIG_WPAN_THREAD_EN) && CONFIG_WPAN_THREAD_EN
#include "mbedtls/config_thread.h"
#endif

#endif
