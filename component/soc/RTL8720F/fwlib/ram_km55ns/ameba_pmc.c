/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"

// static const char *TAG = "PMC";

/**
  *  @brief set work modules/wake up event after sleep.
  *  @retval None
  */
void SOCPS_SleepInitEntry(struct PSCFG_TypeDef *ps_config)
{
	/*2. Clock configuration*/
	SOCPS_ClockSourceConfig(ps_config->xtal_mode_in_sleep, ps_config->keep_osc2m_on);

	/*3. Power settings*/
	SOCPS_PowerManage();
}

void SOCPS_HWSleepFilter(u32 enable)
{
#ifdef CONFIG_IOT_MCU_COMBINED
	UNUSED(enable);
#else
	SOCPS_HWSleepFilter_NP(enable);
#endif
}

void SOCPS_PeriRestoreEntry(void)
{
	SOCPS_PeriRestore();
}
