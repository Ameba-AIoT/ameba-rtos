/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _AMEBA_SOCPS_H_
#define _AMEBA_SOCPS_H_

#ifdef __cplusplus
extern "C" {
#endif

enum wakeup_mask {
	WAKEUP_NULL	= 0,
	WAKEUP_NP	= 1,
	WAKEUP_AP	= 2,
};

struct WakeEvent_TypeDef {
	u32 Module;
	enum wakeup_mask Wakeup;
};

struct PSCFG_TypeDef {
	u8 keep_osc2m_on;			/* keep OSC2M on or off for sleep and dslp*/
	u8 xtal_mode_in_sleep;		/* set xtal mode during sleep mode*/
};

struct CPU_BackUp_TypeDef {
	u32 CPURegbackup_HP[25];
	u32 CPUPSP_HP;
	u32 PortSVC_Backup_HP;
};

extern struct CPU_BackUp_TypeDef PMC_BK;
extern u32 WakeEventFlag;
/*1. Sleep init*/
void SOCPS_SleepInit(void);
/*1.1 wake source settings.*/
void SOCPS_SetNPWakeEvent(u32 Option, u32 NewStatus);
void SOCPS_SetAPWakeEvent(u32 Option, u32 NewStatus);
void SOCPS_WakeSourceSet(const struct WakeEvent_TypeDef *sleep_wevent_config);
/*1.2 Power setting*/
void SOCPS_ReguDelayAdjust(void);
void SOCPS_PowerManage(void);
void SOCPS_SleepVoltRaiseTo0P9(void);
/*1.3 Clock setting: XTAL and OSC2.5M. */
void SOCPS_ClockSourceConfig(u8 xtal_mode, u8 osc_option);
/*1.4 Peripheral clock settings. */
/*2. Sleep entry/exit*/
void SOCPS_DeepSleep_RAM(void);
void SOCPS_SleepPG(void);
void SOCPS_SleepCG(void);
#define SLEEP_WAIT_INT	0
#define SLEEP_WAIT_EVENT	1
void SOCPS_SleepPeriSuspend(u8 type);
void SOCPS_SleepPeriResume(u8 type);
void SOCPS_SleepPG_RAM(struct CPU_BackUp_TypeDef *bk, u8 wait_type);
void SOCPS_SleepCG_RAM(void);
void SOCPS_PeriRestore(void);
/*4. Reg backup/restore*/
void SOCPS_CPUStateSave(void);
void SOCPS_CPUStateRestore(void);
void SOCPS_CPUVectorRestore(void);
void SOCPS_CPURegRestore(void);
void SOCPS_CPURegResume(void);
/*5.Sleep trigger*/
void SOCPS_SleepModeRequest(u8 sleep_mode);
void SOCPS_SleepModeClear(void);
/*6.Others*/
void SOCPS_PowerGatingFlagSet(u32 flag);
void SOCPS_PowerGatingFlagClear(u32 flag);
int SOCPS_AONWakeReason(void);
void SOCPS_HWSleepFilter(u32 enable);
void SOCPS_WifiWakeupStatusPolling(void);
u32 SOCPS_CPURoleGet(void);
void SOCPS_HWSleepFilter_AP(u32 enable);
void SOCPS_HWSleepFilter_NP(u32 enable);
void SOCPS_PeriPermissionControl(uint32_t ip_mask, u32 enable);
void SOCPS_BitPermissionControl(uint32_t ip_mask, u32 enable);
void SOCPS_UartRxPinWakeSet(u32 status);
u8 SOCPS_SDIOWakeCheck(void);
#ifdef __cplusplus
}
#endif

#endif  //_AMEBA_SOCPS_H_
