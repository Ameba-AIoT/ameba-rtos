/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"

/*
 * Backup and restore of the per-world core state: SysTick, NVIC, SCB and MPU.
 *
 * These blocks are banked between the security states, so the unsuffixed SysTick/NVIC/SCB/MPU
 * always address the registers of the world the code runs in. This file is built into both
 * image2 (Non-Secure) and image3 (Secure); each image gets its own private backup, so a world
 * only ever saves and restores itself.
 */

struct cpu_state_backup {
	u32 ccr_cache;
	u32 basepri;
	u32 primask;
	u32 systick_ctrl;
	u32 systick_load;
	u32 systick_val;
	u32 nvic_iser[MAX_NVIC_ISER_NUM];
	u32 nvic_ispr[MAX_NVIC_ISER_NUM];
	u8 nvic_ipr[MAX_PERIPHERAL_IRQ_NUM];
	u32 scb_vtor;
	u8 scb_shpr[12];
	u32 mpu_ctrl;
	u32 mpu_mair0;
	u32 mpu_mair1;
	u32 mpu_rbar[MPU_MAX_REGION];
	u32 mpu_rlar[MPU_MAX_REGION];
};

static struct cpu_state_backup cpu_bk;

static void cpu_mask_save(void)
{
	cpu_bk.basepri = __get_BASEPRI();
	cpu_bk.primask = __get_PRIMASK();
}

static void cpu_mask_restore(void)
{
	__set_PRIMASK(cpu_bk.primask);
	__set_BASEPRI(cpu_bk.basepri);
}

static void cpu_cache_save(void)
{
	cpu_bk.ccr_cache = SCB->CCR & (SCB_CCR_IC_Msk | SCB_CCR_DC_Msk);
}

static void cpu_cache_restore(void)
{
	/* After power gating the caches are off and hold stale lines. ICache_Enable() and DCache_Enable()
	 * invalidate before they turn the cache on, so only the caches that were on before sleep need enabling. */
	if (cpu_bk.ccr_cache & SCB_CCR_IC_Msk) {
		ICache_Enable();
	}
	if (cpu_bk.ccr_cache & SCB_CCR_DC_Msk) {
		DCache_Enable();
	}
}

static void cpu_systick_save(void)
{
	cpu_bk.systick_ctrl = SysTick->CTRL;
	cpu_bk.systick_load = SysTick->LOAD;
	cpu_bk.systick_val = SysTick->VAL;
}

static void cpu_systick_restore(void)
{
	SysTick->CTRL = cpu_bk.systick_ctrl;
	SysTick->LOAD = cpu_bk.systick_load;
	SysTick->VAL = cpu_bk.systick_val;
}

static void cpu_nvic_save(void)
{
	int i;

	for (i = 0; i < MAX_NVIC_ISER_NUM; i++) {
		cpu_bk.nvic_iser[i] = NVIC->ISER[i];
		cpu_bk.nvic_ispr[i] = NVIC->ISPR[i];
	}

	for (i = 0; i < MAX_PERIPHERAL_IRQ_NUM; i++) {
		cpu_bk.nvic_ipr[i] = NVIC->IPR[i];
	}
}

static void cpu_nvic_restore(void)
{
	int i;

	for (i = 0; i < MAX_NVIC_ISER_NUM; i++) {
		NVIC->ISPR[i] = cpu_bk.nvic_ispr[i];
	}

	for (i = 0; i < MAX_PERIPHERAL_IRQ_NUM; i++) {
		NVIC->IPR[i] = cpu_bk.nvic_ipr[i];
	}

	for (i = 0; i < MAX_NVIC_ISER_NUM; i++) {
		NVIC->ISER[i] = cpu_bk.nvic_iser[i];
	}
}

static void cpu_scb_save(void)
{
	u32 i;

	cpu_bk.scb_vtor = SCB->VTOR;
	for (i = 0; i < sizeof(cpu_bk.scb_shpr); i++) {
		cpu_bk.scb_shpr[i] = SCB->SHPR[i];
	}
}

static void cpu_scb_restore(void)
{
	u32 i;

	/* Restore VTOR first so any exception or IRQ taken from now on uses the right vector table */
	SOCPS_CPUVectorRestore();

	/* System exception priorities (SVCall, PendSV, SysTick...) are lost in power gating */
	for (i = 0; i < sizeof(cpu_bk.scb_shpr); i++) {
		SCB->SHPR[i] = cpu_bk.scb_shpr[i];
	}

	/* Enable divide-by-zero fault, it is lost in power gating */
	SCB->CCR |= SCB_CCR_DIV_0_TRP_Msk;
}

static void cpu_mpu_save(void)
{
	int i;

	cpu_bk.mpu_ctrl = MPU->CTRL;
	cpu_bk.mpu_mair0 = MPU->MAIR0;
	cpu_bk.mpu_mair1 = MPU->MAIR1;
	for (i = 0; i < MPU_MAX_REGION; i++) {
		MPU->RNR = i;
		cpu_bk.mpu_rbar[i] = MPU->RBAR;
		cpu_bk.mpu_rlar[i] = MPU->RLAR;
	}
}

static void cpu_mpu_restore(void)
{
	int i;

	MPU->CTRL = 0;
	MPU->MAIR0 = cpu_bk.mpu_mair0;
	MPU->MAIR1 = cpu_bk.mpu_mair1;
	for (i = 0; i < MPU_MAX_REGION; i++) {
		MPU->RNR = i;
		MPU->RBAR = cpu_bk.mpu_rbar[i];
		MPU->RLAR = cpu_bk.mpu_rlar[i];
	}
	MPU->CTRL = cpu_bk.mpu_ctrl;
	__DSB();
	__ISB();
}

/**
 * @brief Restore the vector table offset saved before power gating
 *
 * After power gating VTOR is back at its reset value, which points at a ROM start-up table
 * without SVCall. It must be restored before the SVC that returns to the sleep function.
 *
 * @return None
 */
SRAM_ONLY_TEXT_SECTION
void SOCPS_CPUVectorRestore(void)
{
	SCB->VTOR = cpu_bk.scb_vtor;
	__DSB();
	__ISB();
}

void SOCPS_CPUStateSave(void)
{
	cpu_mask_save();
	cpu_cache_save();
	cpu_systick_save();
	cpu_nvic_save();
	cpu_scb_save();
	cpu_mpu_save();

	/* The PG path no longer disables the D-cache, so write the backup back to SRAM here before power gating.
	 * The Non-Secure side cannot clean lines tagged Secure, the Secure side cleans its own after saving. */
	DCache_Clean((u32)&cpu_bk, sizeof(cpu_bk));
}

void SOCPS_CPUStateRestore(void)
{
	/* Mask first, so nothing is taken before the vector table, MPU and NVIC are back */
	cpu_mask_restore();
	cpu_scb_restore();
	cpu_mpu_restore();
	cpu_systick_restore();
	cpu_cache_restore();
	cpu_nvic_restore();
}

/*
 * Backup and restore of the general purpose registers, PSR and PC.
 * SOCPS_CPURegBackup() is always inlined into SOCPS_SleepPG_RAM(), so the PC it saves lies inside that
 * function and it returns to its caller after waking up. Keep both in this file, and both unoptimized.
 */
/**
 * @brief Backup CPU regs, only for SOCPS_SleepPG_RAM()
 *
 * @return None
 */
_OPTIMIZE_NONE_
__STATIC_INLINE void SOCPS_CPURegBackup(void)
{
	asm volatile("MOV %0, r0\n"	:"=r"(PMC_BK.CPURegbackup_HP[0])::"memory");
	asm volatile("MOV %0, r1\n"	:"=r"(PMC_BK.CPURegbackup_HP[1])::"memory");
	asm volatile("MOV %0, r2\n"	:"=r"(PMC_BK.CPURegbackup_HP[2])::"memory");
	asm volatile("MOV %0, r3\n"	:"=r"(PMC_BK.CPURegbackup_HP[3])::"memory");
	asm volatile("MOV %0, r4\n"	:"=r"(PMC_BK.CPURegbackup_HP[4])::"memory");
	asm volatile("MOV %0, r5\n"	:"=r"(PMC_BK.CPURegbackup_HP[5])::"memory");
	asm volatile("MOV %0, r6\n"	:"=r"(PMC_BK.CPURegbackup_HP[6])::"memory");
	asm volatile("MOV %0, r7\n"	:"=r"(PMC_BK.CPURegbackup_HP[7])::"memory");
	asm volatile("MOV %0, r8\n"	:"=r"(PMC_BK.CPURegbackup_HP[8])::"memory");
	asm volatile("MOV %0, r9\n"	:"=r"(PMC_BK.CPURegbackup_HP[9])::"memory");
	asm volatile("MOV %0, r10\n":"=r"(PMC_BK.CPURegbackup_HP[10])::"memory");
	asm volatile("MOV %0, r11\n":"=r"(PMC_BK.CPURegbackup_HP[11])::"memory");
	asm volatile("MOV %0, r12\n":"=r"(PMC_BK.CPURegbackup_HP[12])::"memory");
	asm volatile("MOV %0, r13\n":"=r"(PMC_BK.CPURegbackup_HP[13])::"memory");//PSP
	asm volatile("MOV %0, r14\n" :"=r"(PMC_BK.CPURegbackup_HP[14])::"memory");
	asm volatile("MRS %0, PSR\n":"=r"(PMC_BK.CPURegbackup_HP[16])::"memory");
	asm volatile("MOV %0, pc\n" :"=r"(PMC_BK.CPURegbackup_HP[15])::"memory");
	asm volatile("NOP");
	asm volatile("NOP");
}

/**
 * @brief Back up the CPU registers and wait for power gating. Exit here when waking up.
 *
 * @param bk Structure to store CPU/stack/MMU/NVIC
 * @param wait_type SLEEP_WAIT_INT for the CPU that issued the sleep request, SLEEP_WAIT_EVENT for the one that did not
 * @return None
 */
_OPTIMIZE_NONE_
SRAM_ONLY_TEXT_SECTION
void SOCPS_SleepPG_RAM(struct CPU_BackUp_TypeDef *bk, u8 wait_type)
{
	SOCPS_CPURegBackup();
	/* Enable low power mode:  */
	if (WakeEventFlag != TRUE) {
		WakeEventFlag = TRUE;
		bk->CPUPSP_HP = bk->CPURegbackup_HP[13];
		/* when read the value of pc, the value returned will increase by 4 */
		bk->CPURegbackup_HP[15] -= 4;

		/* Write back what was stored since the last clean: register snapshot, stack and WakeEventFlag */
		DCache_Clean(0xFFFFFFFF, 0xFFFFFFFF);

		if (wait_type == SLEEP_WAIT_INT) {
			/* it will take 6.5us to enter clock gating mode after register set */
			__WFI();
		} else {
			__WFE();
			__WFE();
		}
	}
}

/**
 * @brief Restore CPU regs
 *
 * @return None
 */
SRAM_ONLY_TEXT_SECTION
void SOCPS_CPURegRestore(void)
{
	asm volatile("mov r0, %0\n"::"r"(PMC_BK.CPUPSP_HP):"r0");
	asm volatile
	(
		"ldmia r0!, {r4-r11}			\n" /* Pop the registers that are not automatically saved on exception entry and the critical nesting count. */
		"msr psp, r0					\n" /* Restore the task stack pointer. */
		"orr r14, r14, #0xc				\n"
		"bx r14							\n"
	);
}

/**
 * @brief Return to the code that called SOCPS_CPURegBackup() before power gating
 *
 * Rebuild the exception frame of the backed up registers on the PSP and take an SVC,
 * SOCPS_CPURegRestore() runs as the SVC handler and exits the exception into that frame.
 * It does not return.
 *
 * @return None
 */
_OPTIMIZE_NONE_
SRAM_ONLY_TEXT_SECTION
void SOCPS_CPURegResume(void)
{
	SVCall_irqfunc_set(SOCPS_CPURegRestore);
	/* push cpu register into stack based on SOCPS_CPURegRestore */
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 4))) = (PMC_BK.CPURegbackup_HP[16] | 0x1000000);     //PSR
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 8))) = PMC_BK.CPURegbackup_HP[15];     //PC
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 12))) = PMC_BK.CPURegbackup_HP[14];     //LR
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 16))) = PMC_BK.CPURegbackup_HP[12];     //R12
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 20))) = PMC_BK.CPURegbackup_HP[3];      //R3
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 24))) = PMC_BK.CPURegbackup_HP[2];      //R2
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 28))) = PMC_BK.CPURegbackup_HP[1];      //R1
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 32))) = PMC_BK.CPURegbackup_HP[0];      //R0
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 36))) = PMC_BK.CPURegbackup_HP[11];     //R11
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 40))) = PMC_BK.CPURegbackup_HP[10];     //R10
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 44))) = PMC_BK.CPURegbackup_HP[9];      //R9
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 48))) = PMC_BK.CPURegbackup_HP[8];      //R8
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 52))) = PMC_BK.CPURegbackup_HP[7];      //R7
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 56))) = PMC_BK.CPURegbackup_HP[6];      //R6
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 60))) = PMC_BK.CPURegbackup_HP[5];      //R5
	(* ((volatile unsigned long *)(PMC_BK.CPUPSP_HP - 64))) = PMC_BK.CPURegbackup_HP[4];      //R4
	PMC_BK.CPUPSP_HP = PMC_BK.CPUPSP_HP - 64; //PSP

	asm volatile(
		" cpsie i				\n" /* Globally enable interrupts. */
		" svc 0					\n" /* System call to start first task. */
		" nop					\n"
	);
}
