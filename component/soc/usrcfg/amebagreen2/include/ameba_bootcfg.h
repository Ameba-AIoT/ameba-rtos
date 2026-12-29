/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _AMEBA_BOOTCFG_H_
#define _AMEBA_BOOTCFG_H_

#ifdef __cplusplus
extern "C" {
#endif

/* Certificate is suggested to use SEC_PKKEY_PK1_0 */
extern u32 Cert_PKHash_OTP_ADDR;


// Fields: USBPLL_CLK, SYSPLL_CLK, Vol_Type (CORE_VOL_0P9 / CORE_VOL_1P0),
// CPU_CKD = CLKDIV(n) | IS_USB_PLL or IS_SYS_PLL, n checked by IS_CPU_CLK_DIV_RANGE(). See ameba_bootcfg.c
extern SocClk_Info_TypeDef SocClk_Info[];

/**
* @brif  SocClk_Info select. Configured via menuconfig "SoC Clock Config".
* Boot_SocClk_Info_Idx is [0, sizeof(SocClk_Info)), Soc will set socclk by SocClk_Info[Boot_SocClk_Info_Idx]
*/
extern u8 Boot_SocClk_Info_Idx;


/**
* @brif  TRUSTZONE enable or disable
* 	FALSE: disable
*	TRUE: enable
*/
extern const u8 Boot_Tzcfg_En;

#ifdef __cplusplus
}
#endif

#endif
