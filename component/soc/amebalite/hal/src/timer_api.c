/** mbed Microcontroller Library
 ******************************************************************************
 * @file    timer_api.c
 * @author
 * @version V1.0.0
 * @date    2016-08-01
 * @brief   This file provides mbed API for gtimer.
 ******************************************************************************
 * @attention
 *
 * This module is a confidential and proprietary property of RealTek and
 * possession or use of this module requires written permission of RealTek.
 *
 * Copyright(c) 2016, Realtek Semiconductor Corporation. All rights reserved.
 ******************************************************************************
 */

#include "objects.h"
#include "timer_api.h"

/** @addtogroup Ameba_Mbed_API
  * @{
  */

/** @addtogroup MBED_TIMER
 *  @brief      MBED_TIMER driver modules.
 *  @{
 */

/** @defgroup MBED_TIMER_Exported_Functions MBED_TIMER Exported Functions
  * @{
  */

/* group: MBED_TIMER_Exported_Functions */
/* Static function in the group should not be extracted to the doxygen doc */

static u32 gtimer_timeout_handler(void *data)
{
	gtimer_t *obj = (gtimer_t *)data;
	uint32_t tid = obj->timer_id;
	gtimer_irq_handler handler;

	RTIM_INTClear(TIMx[tid]);

	if (!obj->is_periodcal) {
		gtimer_stop(obj);
	}

	if (obj->handler != NULL) {
		handler = (gtimer_irq_handler)obj->handler;
		handler(obj->hid);
	}

	/* make sure all intr pending bits cleared ok, to avoid timeout is not enough in rom code */
	RTIM_INTClear(TIMx[tid]);

	return 0;
}

static u64 gtimer_period_ticks_us(u32 tid, u32 period_us)
{
	u64 ticks = tid <= TIMER7 ? ((u64)period_us * 32768 / 1000000) : period_us;

	return ticks;
}

/**
  * @brief  Initialize the timer device, including timer registers and interrupt.
  * @param  obj Timer object defined in application software.
  * @param  tid General timer ID, which can be a value of TIMER_ID enumeration.
  * @internal
  * @note KM4 TIMER0/1/2/3/4/5/6/7/8/9/10/11/12/13/14 are recommended.
  * @endinternal
  */
void gtimer_init(gtimer_t *obj, uint32_t tid)
{
	RTIM_TimeBaseInitTypeDef TIM_InitStruct;

	assert_param(tid < GTIMER_MAX);
	RCC_PeriphClockCmd(APBPeriph_TIMx[tid], APBPeriph_TIMx_CLOCK[tid], ENABLE);

	obj->timer_id = tid;

	RTIM_TimeBaseStructInit(&TIM_InitStruct);
	TIM_InitStruct.TIM_Idx = (u8)tid;

	TIM_InitStruct.TIM_UpdateEvent = ENABLE; /* UEV enable */
	TIM_InitStruct.TIM_UpdateSource = TIM_UpdateSource_Overflow;
	TIM_InitStruct.TIM_ARRProtection = ENABLE;

	RTIM_TimeBaseInit(TIMx[tid], &TIM_InitStruct, TIMx_irq[tid], (IRQ_FUN) gtimer_timeout_handler, (u32)obj);
}

/**
  * @brief  Deinitialize the timer device, including interrupt and timer registers.
  * @param  obj Timer object defined in application software.
  */
void gtimer_deinit(gtimer_t *obj)
{
	uint32_t tid = obj->timer_id;

	assert_param(tid < GTIMER_MAX);

	RTIM_DeInit(TIMx[tid]);
}

/**
  * @brief  Get counter value of the specified timer.
  * @param  obj Timer object defined in application software.
  * @return Counter value.
  */
uint32_t gtimer_read_tick(gtimer_t *obj)
{
	uint32_t tid = obj->timer_id;

	assert_param(tid < GTIMER_MAX);

	return (RTIM_GetCount(TIMx[tid]));
}

/**
  * @brief  Read current timer tick in microsecond.
  * @param  obj Timer object defined in application software.
  * @return 64b tick time in microsecond(us).
  */
uint64_t gtimer_read_us(gtimer_t *obj)   //need to be test in IAR(64bit computing)
{
	assert_param((obj->timer_id < GTIMER_MAX) && (obj->timer_id != TIMER8) && (obj->timer_id != TIMER9));

	uint64_t time_us = 0;
	if (obj->timer_id <= TIMER7) {
		time_us = (uint64_t)gtimer_read_tick(obj) * 1000000 / 32768;
	} else if (obj->timer_id >= TIMER10) {
		time_us = gtimer_read_tick(obj);
	}

	return (time_us);
}

/**
  * @brief  Change period of the specified timer.
  * @param  obj Timer object defined in application software.
  * @param  duration_us Period to be set in microseconds.
  */
void gtimer_reload(gtimer_t *obj, uint32_t duration_us)
{
	uint32_t tid = obj->timer_id;
	u64 ticks;

	assert_param(tid < GTIMER_MAX && tid != TIMER8 && tid != TIMER9);
	ticks = gtimer_period_ticks_us(tid, duration_us);
	if (ticks == 0) {
		RTK_LOGS("TIM", RTK_LOG_ERROR, "period us invalid\n");
		return;
	}
	RTIM_ChangePeriodImmediate(TIMx[tid], (u32)(ticks - 1));
}

/**
  * @brief  Start the specified timer and enable update interrupt.
  * @param  obj Timer object defined in application software.
  */
void gtimer_start(gtimer_t *obj)
{
	uint32_t tid = obj->timer_id;

	assert_param(tid < GTIMER_MAX);

	RTIM_INTConfig(TIMx[tid], TIM_IT_Update, ENABLE);
	RTIM_Cmd(TIMx[tid], ENABLE);
}

/**
  * @brief  Start the specified timer in one-shot mode with specified period and interrupt handler.
  * @param  obj Timer object defined in application software.
  * @param  duration_us Period to be set in microseconds.
  * @param  handler User-defined IRQ callback function.
  * @param  hid User-defined IRQ callback parameter.
  * @note In one-shot mode, timer will stop counting the first time counter overflows.
  */
void gtimer_start_one_shout(gtimer_t *obj, uint32_t duration_us, void *handler, uint32_t hid)
{
	assert_param(obj->timer_id < GTIMER_MAX && obj->timer_id != TIMER8 && obj->timer_id != TIMER9);

	if (gtimer_period_ticks_us(obj->timer_id, duration_us) == 0) {
		RTK_LOGS("TIM", RTK_LOG_ERROR, "period us invalid\n");
		return;
	}

	obj->is_periodcal = FALSE;
	obj->handler = handler;
	obj->hid = hid;

	gtimer_reload(obj, duration_us);
	gtimer_start(obj);
}

/**
  * @brief  Start the specified timer in periodical mode with specified period and interrupt handler.
  * @param  obj Timer object defined in application software.
  * @param  duration_us Period to be set in microseconds.
  * @param  handler User-defined IRQ callback function.
  * @param  hid User-defined IRQ callback parameter.
  * @note In periodical mode, timer will restart from 0 each time the counter overflows.
  */
void gtimer_start_periodical(gtimer_t *obj, uint32_t duration_us, void *handler, uint32_t hid)
{
	assert_param(obj->timer_id < GTIMER_MAX && obj->timer_id != TIMER8 && obj->timer_id != TIMER9);

	if (gtimer_period_ticks_us(obj->timer_id, duration_us) == 0) {
		RTK_LOGS("TIM", RTK_LOG_ERROR, "period us invalid\n");
		return;
	}

	obj->is_periodcal = TRUE;
	obj->handler = handler;
	obj->hid = hid;

	gtimer_reload(obj, duration_us);
	gtimer_start(obj);
}

/**
  * @brief  Disable the specified timer peripheral.
  * @param  obj Timer object defined in application software.
  */
void gtimer_stop(gtimer_t *obj)
{
	uint32_t tid = obj->timer_id;

	assert_param(tid < GTIMER_MAX);

	RTIM_Cmd(TIMx[tid], DISABLE);
}
/** @} */
/** @} */
/** @} */
