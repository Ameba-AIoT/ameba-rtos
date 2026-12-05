/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"

#ifdef CONFIG_TRUSTZONE
#define PMC_ENTRY_SECTION  IMAGE3_ENTRY_SECTION
#define PMC_ENTRY          NS_ENTRY
#else
#define PMC_ENTRY_SECTION
#define PMC_ENTRY
#endif

/* IPs the PMC drives while the CPU sleeps: hand them to the Non-Secure zone before sleep */
#define SLEEP_BPC_MASK		(LSYS_BIT_BPC_ATIM | LSYS_BIT_BPC_ADC | LSYS_BIT_BPC_GPIO | LSYS_BIT_BPC_TRNG | LSYS_BIT_BPC_PKE | LSYS_BIT_BPC_CRYPTO)
#define SLEEP_PPC_MASK		(LSYS_BIT_BPC_PSRAM | LSYS_BIT_BPC_SPIC | LSYS_BIT_BPC_CPU0 | LSYS_BIT_BPC_PMC)
/* PSRAM and SPIC go back to the Secure zone after wake, CPU0 and PMC stay released */
#define SLEEP_PPC_TAKEBACK_MASK	(LSYS_BIT_BPC_PSRAM | LSYS_BIT_BPC_SPIC)

static void sleep_permission_release(void)
{
	SOCPS_BitPermissionControl(SLEEP_BPC_MASK, ENABLE);
	SOCPS_PeriPermissionControl(SLEEP_PPC_MASK, ENABLE);
}

/**
  *  @brief set work modules/wake up event after sleep.
  *  @retval None
  */
PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_SleepInitEntry(struct PSCFG_TypeDef *ps_config)
{
	/*2. Clock configuration*/
	SOCPS_ClockSourceConfig(ps_config->xtal_mode_in_sleep, ps_config->keep_osc2m_on);

	/*3. Power settings*/
	SOCPS_PowerManage();

#ifndef CONFIG_TRUSTZONE
	/*4. Without TrustZone nothing needs taking back, release the permissions once here */
	sleep_permission_release();
#endif
}

PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_HWSleepFilter(u32 enable)
{
	SOCPS_HWSleepFilter_AP(enable);
}

/* With TrustZone the masks live in Image3 so the Non-Secure side cannot choose which IPs to release */
PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_SleepPermissionReleaseEntry(void)
{
#ifdef CONFIG_TRUSTZONE
	sleep_permission_release();
#endif
}

PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_SleepPermissionTakeBackEntry(void)
{
#ifdef CONFIG_TRUSTZONE
	SOCPS_BitPermissionControl(SLEEP_BPC_MASK, DISABLE);
	SOCPS_PeriPermissionControl(SLEEP_PPC_TAKEBACK_MASK, DISABLE);
#endif
}

/* Secure world saves/restores its own banked CPU state (SysTick/NVIC/SCB/MPU); without TrustZone there is no Secure world */
PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_CPUStateSaveEntry(void)
{
#ifdef CONFIG_TRUSTZONE
	SOCPS_CPUStateSave();
	/* The Non-Secure cache maintenance cannot clean lines tagged Secure, clean the whole D-cache here */
	DCache_Clean(0xFFFFFFFF, 0xFFFFFFFF);
#endif
}

PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_CPUStateRestoreEntry(void)
{
#ifdef CONFIG_TRUSTZONE
	SOCPS_CPUStateRestore();
#endif
}

PMC_ENTRY_SECTION
void PMC_ENTRY SOCPS_PeriRestoreEntry(void)
{
	SOCPS_PeriRestore();
}
