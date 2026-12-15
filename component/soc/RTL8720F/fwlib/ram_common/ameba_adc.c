/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"
#include <math.h>

ADC_CalParaTypeDef CalParaNorm;
ADC_VrefSelTypeDef VrefInit;

/** @addtogroup Ameba_Periph_Driver
 * @{
 */

/** @defgroup ADC ADC
 * @brief ADC driver modules
 * @{
 */

/* Exported functions --------------------------------------------------------*/
/** @defgroup ADC_Exported_Functions ADC Exported Functions
 * @{
 */

/**
 * @brief Initialize the parameters in the ADC_InitStruct with default values.
 * @param ADC_InitStruct Pointer to an ADC_InitTypeDef structure that contains
 * 		the configuration information of the ADC peripheral.
 */
void ADC_StructInit(ADC_InitTypeDef *ADC_InitStruct)
{
	u8 i;

	ADC_InitStruct->ADC_OpMode = ADC_SW_TRI_MODE;
	ADC_InitStruct->ADC_RxThresholdLevel = 0;
	ADC_InitStruct->ADC_CvlistLen = ADC_CH_NUM - 1;
	ADC_InitStruct->ADC_SpecialCh = 0xFF;
	ADC_InitStruct->ADC_SamplePeriodUs = 6;// 6us, 166.67KHz

	for (i = 0; i < ADC_InitStruct->ADC_CvlistLen + 1; i++) {
		ADC_InitStruct->ADC_Cvlist[i] = i;
	}
}

/**
 * @brief Initialize ADC according to the specified parameters in ADC_InitStruct.
 * @param ADC_InitStruct Pointer to an ADC_InitTypeDef structure that contains
 * 		the configuration information of the ADC peripheral.
 */
void ADC_Init(ADC_InitTypeDef *ADC_InitStruct)
{
	ADC_TypeDef *adc = ADC;
	u32 value;
	u32 tm_it = 0;
	u8 chan;
	u8 ch8_found = 0;
	int len, i;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	assert_param(IS_ADC_MODE(ADC_InitStruct->ADC_OpMode));
	assert_param(ADC_InitStruct->ADC_CvlistLen < 16);
	assert_param(ADC_InitStruct->ADC_SamplePeriodUs >= 1 && ADC_InitStruct->ADC_SamplePeriodUs <= 0x400);
	for (i = 0; i < ADC_InitStruct->ADC_CvlistLen + 1; i++) {
		assert_param(IS_ADC_CHN_SEL(ADC_InitStruct->ADC_Cvlist[i]));
	}

	/* Thermal uses ch8 and its interrupts, record them before they are overwritten below */
	len = ADC_GET_CVLIST_LEN(adc->ADC_CONF);
	for (i = 0; i <= len; i++) {
		if (i < 8) {
			chan = (u8)((adc->ADC_CHSW_LIST_0 >> ADC_SHIFT_CHSW0(i)) & 0xF);
		} else {
			chan = (u8)((adc->ADC_CHSW_LIST_1 >> ADC_SHIFT_CHSW1(i)) & 0xF);
		}
		if (chan == ADC_CH8) {
			ch8_found = 1;
			tm_it = adc->ADC_INTR_CTRL & (ADC_BIT_IT_TM_HIGH_WT_EN | ADC_BIT_IT_TM_LOW_WT_EN);
			break;
		}
	}

	/* Clear tm_latch related bits */
	/* Clear status bit */
	adc->ADC_TM_POW_CTRL |= ADC_BIT_TM_POW_LAT_ST; // RW1C

	/* Clear en bit */
	value = HAL_READ32(SYSTEM_CTRL_BASE, REG_AON_DUMMY_AIP_INFO0);
	value &= ~AON_BIT_THM_LATCH_EN;
	HAL_WRITE32(SYSTEM_CTRL_BASE, REG_AON_DUMMY_AIP_INFO0, value);

	/* Delay 2 Tosc(2M) */
	DelayUs(1);

	/* Disable ADC fen & cke, which is required by DD */
	RCC_PeriphClockCmd(APBPeriph_ADC, APBPeriph_ADC_CLOCK, DISABLE);

	/* Enable ADC fen & cke again */
	RCC_PeriphClockCmd(APBPeriph_ADC, APBPeriph_ADC_CLOCK, ENABLE);

	/* Disable ADC, clear pending interrupt, clear FIFO */
	ADC_Cmd(DISABLE);

	/* Calibrate Vref according to EFuse */
	if (!VrefInit.init_done) {
		/* step1: read EFuse */
		OTP_Read8(VREF_SEL_ADDR, &VrefInit.vref_sel);
		/* [3:0]: Vref Selection */
		VrefInit.vref_sel &= 0xF;
		VrefInit.init_done = TRUE;
	}

	/* Reset of ADC fen & cke will reset vref. Update vref again. */
	/* step2: update vref sel para */
	value = ADC_COM->ADC_COM_ADC_VOL_LIST_0;
	value &= ~ADC_COM_MASK_ADC_SEL_VREFP_VOL_0;
	if (VrefInit.vref_sel == ADC_VREF_1P7) {
		value |= ADC_COM_ADC_SEL_VREFP_VOL_0(ADC_VREF_1P7);
	} else if ((VrefInit.vref_sel == ADC_VREF_1P65) || (VrefInit.vref_sel == 0xF)) { // EFuse not programmed
		value |= ADC_COM_ADC_SEL_VREFP_VOL_0(ADC_VREF_1P65); // default
	} else {
		RTK_LOGE(NOTAG, "ADC Vref EFuse 0x%x invalid (expect 0x5, 0x4 or 0xF(NOT Programmed))\n", VrefInit.vref_sel);
		assert_param(0);
		return;
	}
	ADC_COM->ADC_COM_ADC_VOL_LIST_0 = value;

	adc->ADC_INTR_CTRL = tm_it;
	ADC_INTClear();
	ADC_ClearFIFO();

	/* Set adc configuration*/
	value = adc->ADC_CONF;
	value &= ~(ADC_MASK_CVLIST_LEN | ADC_MASK_OP_MOD);
	value |= ADC_OP_MOD(ADC_InitStruct->ADC_OpMode) | ADC_CVLIST_LEN(ADC_InitStruct->ADC_CvlistLen);
	adc->ADC_CONF = value;

	for (i = 0; i < ADC_InitStruct->ADC_CvlistLen + 1; i++) {
		chan = ADC_InitStruct->ADC_Cvlist[i];

		/* ch8 is already in the new list, no need to append it for thermal */
		if (chan == ADC_CH8) {
			ch8_found = 0;
		}

		if (chan != ADC_DUMMY_CYCLE) {
			/* Set channel sample time */
			value = ADC_COM->ADC_COM_ADC_CLK_HCNTx_DIV[chan];
			value &= ~ADC_COM_MASK_ADC_CLK_HCNTx;
			value |= ADC_COM_ADC_CLK_HCNTx(ADC_InitStruct->ADC_SamplePeriodUs * 0x4 - 0x3);
			ADC_COM->ADC_COM_ADC_CLK_HCNTx_DIV[chan] = value;
		}
	}

	/* Set channel switch list */
	value = 0;
	len = ((ADC_InitStruct->ADC_CvlistLen + 1) > 8) ? 8 : (ADC_InitStruct->ADC_CvlistLen + 1);
	for (i = 0; i < len; i++) {
		value |= (u32)(ADC_InitStruct->ADC_Cvlist[i] << ADC_SHIFT_CHSW0(i));
	}
	adc->ADC_CHSW_LIST_0 = value;

	value = 0;
	if ((ADC_InitStruct->ADC_CvlistLen + 1) > 8) {
		for (i = 8; i < (ADC_InitStruct->ADC_CvlistLen + 1); i++) {
			value |= (u32)(ADC_InitStruct->ADC_Cvlist[i] << ADC_SHIFT_CHSW1(i));
		}
	}
	adc->ADC_CHSW_LIST_1 = value;

	/* Append ch8 for thermal if it was in the previous list and is not in the new one */
	if (ch8_found) {
		len = ADC_InitStruct->ADC_CvlistLen + 1;
		if (len >= 0x10) {
			RTK_LOGE(NOTAG, "Thermal ch cannot be added to ch list!!!\n");
			RTK_LOGE(NOTAG, "ADC ch list is full!!!\n");
		} else {
			adc->ADC_CONF = (adc->ADC_CONF & ~ADC_MASK_CVLIST_LEN) | ADC_CVLIST_LEN(len);
			if (len < 8) {
				adc->ADC_CHSW_LIST_0 |= (u32)ADC_CH8 << ADC_SHIFT_CHSW0(len);
			} else {
				adc->ADC_CHSW_LIST_1 |= (u32)ADC_CH8 << ADC_SHIFT_CHSW1(len);
			}
		}
	}

	/* Set particular channel */
	if (ADC_InitStruct->ADC_SpecialCh < ADC_CH_NUM) {
		ADC_INTConfig(ADC_BIT_IT_CHCV_END_EN, ENABLE);
		adc->ADC_IT_CHNO_CON = (u32)ADC_InitStruct->ADC_SpecialCh;
	}

	/* Set FIFO full level */
	adc->ADC_FULL_LVL = (u32)ADC_InitStruct->ADC_RxThresholdLevel;
}

/**
 * @brief Enable or disable the ADC peripheral.
 * @param NewState New state of the ADC peripheral.
 * 		This parameter can be ENABLE or DISABLE.
 */
void ADC_Cmd(u32 NewState)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	if (NewState != DISABLE) {
		adc->ADC_CONF |= ADC_BIT_ENABLE;
	} else {
		adc->ADC_CONF &= ~ADC_BIT_ENABLE;

		/* Need to clear FIFO, or there will be waste data in FIFO next time ADC is enable. Ameba-D A-cut bug */
		ADC_ClearFIFO();
	}
}

/**
 * @brief Set high level tick count in sample period of specified ADC channel.
 * @param ADC_channel This parameter can be a value of @ref ADC_Chn_Selection.
 * @param HCnt ADC high level tick count, where clock frequency is 4MHz.
 */
void ADC_SetChanHCnt(u8 ADC_channel, u16 HCnt)
{
	u32 value;

	assert_param(HCnt < 0x1000);
	assert_param(IS_ADC_CHN_SEL(ADC_channel));

	if (ADC_channel != ADC_DUMMY_CYCLE) {
		/* Set channel sample time */
		value = ADC_COM->ADC_COM_ADC_CLK_HCNTx_DIV[ADC_channel];
		value &= ~ADC_COM_MASK_ADC_CLK_HCNTx;
		value |= ADC_COM_ADC_CLK_HCNTx(HCnt);
		ADC_COM->ADC_COM_ADC_CLK_HCNTx_DIV[ADC_channel] = value;
	} else {
		RTK_LOGE(NOTAG, "Hcnt is ONLY for CH0-CH9!\n");
	}
}

/**
 * @brief Set conversion time.
 * @param ConvMode ADC conversion mode, which can be a value of @ref ADC_Operation_Mode.
 */
void ADC_SetConvTime(u8 ConvMode)
{
	if (ConvMode == ADC_CONV_500NS) {
		ADC_COM->ADC_COM_ADC_CLK_COV &= ~ADC_COM_BIT_ADC_COV_MODE;
	} else {
		ADC_COM->ADC_COM_ADC_CLK_COV |= ADC_COM_BIT_ADC_COV_MODE;
	}
}

/**
 * @brief Enable or disable ADC interrupt(s).
 * @param ADC_IT ADC interrupt(s) to be enabled or disabled.
 *        This parameter is a bitmask of the ADC_INTR_CTRL register bits.
 * @param NewState ENABLE or DISABLE.
 */
void ADC_INTConfig(u32 ADC_IT, u32 NewState)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	if (NewState != DISABLE) {
		adc->ADC_INTR_CTRL |= ADC_IT;
	} else {
		adc->ADC_INTR_CTRL &= ~ADC_IT;
	}
}

/**
 * @brief Clear all the ADC interrupt pending bits.
 * @note This function can also be used to clear raw interrupt status.
 */
void ADC_INTClear(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	/* Clear all the IT pending Bits */
	adc->ADC_INTR_STS = ADC_BIT_IT_ALL_STS;
}

/**
 * @brief Clear specified ADC interrupt pending bits.
 * @param ADC_IT Pending bits to be cleared.
 *        This parameter is a bitmask of the ADC_INTR_STS register bits.
 */
void ADC_INTClearPendingBits(u32 ADC_IT)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	adc->ADC_INTR_STS = ADC_IT;
}

/**
 * @brief Get ADC interrupt status.
 * @return Current interrupt status.
 */
u32 ADC_GetISR(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	return adc->ADC_INTR_STS;
}

/**
 * @brief Get ADC raw interrupt status.
 * @return Current raw interrupt status.
 */
u32 ADC_GetRawISR(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	return adc->ADC_INTR_RAW_STS;
}

/**
 * @brief Set list length and channel ID of ADC channel switch list.
 * @param ChanIdBuf Pointer to ADC channel ID buffer, which contains value of @ref ADC_Chn_Selection.
 * @param ChanLen ADC channel list length, which can be 1 ~ 16.
 */
void ADC_SetChList(u8 *ChanIdBuf, u8 ChanLen)
{
	ADC_TypeDef *adc = ADC;
	u32 value;
	u8 idx;
	u8 *pid = ChanIdBuf;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	assert_param(ChanLen >= 1 && ChanLen <= 16);

	/* Set channel switch list length */
	value = adc->ADC_CONF;
	value &= ~ADC_MASK_CVLIST_LEN;
	value |= ADC_CVLIST_LEN(ChanLen - 1);
	adc->ADC_CONF = value;

	for (idx = 0; idx < ChanLen; idx++) {
		if (idx < 8) {
			value = adc->ADC_CHSW_LIST_0;
			value &= ~(ADC_MASK_CHSW_0 << ADC_SHIFT_CHSW0(idx));
			value |= *pid++ << ADC_SHIFT_CHSW0(idx);
			adc->ADC_CHSW_LIST_0 = value;
		} else {
			value = adc->ADC_CHSW_LIST_1;
			value &= ~(ADC_MASK_CHSW_8 << ADC_SHIFT_CHSW1(idx));
			value |= *pid++ << ADC_SHIFT_CHSW1(idx);
			adc->ADC_CHSW_LIST_1 = value;
		}
	}
}

/**
 * @brief Get the number of valid entries in ADC receive FIFO.
 * @return The number of valid entries in receive FIFO.
 */
u32 ADC_GetRxCount(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	return ADC_GET_FLR(adc->ADC_FLR);
}

/**
 * @brief Get the last ADC used channel.
 * @return The last ADC used channel index.
 */
u32 ADC_GetLastChan(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	return ADC_GET_LAST_CH(adc->ADC_LAST_CH);
}

/**
 * @brief Get comparison result of ADC channel.
 * @param ADC_Channel ADC channel index.
 * @return The comparison result of specified ADC channel.
 */
u32 ADC_GetCompStatus(u8 ADC_Channel)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	u32 value = (adc->ADC_COMP_STS & ADC_MASK_COMP_STS_CH(ADC_Channel)) \
				>> ADC_SHIFT_COMP_STS_CH(ADC_Channel);

	return value;
}

/**
 * @brief Set ADC comparison detection mode.
 * @param det_mode This parameter can be one of the following values:
 * 		@arg ADC_COMP_LEVEL_DETECT: Level detection mode.
 * 		@arg ADC_COMP_EDGE_DETECT: Edge detection mode.
 */
void ADC_SetCompMode(u8 det_mode)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	if (ADC_COMP_LEVEL_DETECT == det_mode) {
		adc->ADC_INTR_CTRL &= ~ADC_BIT_IT_COMP_DET_MOD;
	} else {
		adc->ADC_INTR_CTRL |= ADC_BIT_IT_COMP_DET_MOD;
	}
}

/**
 * @brief Set ADC channel threshold and criteria for comparison.
 * @param ADC_channel This parameter can be a value of @ref ADC_Chn_Selection.
 * @param CompThresH Higher threshold of channel for ADC automatic comparison.
 * @param CompThresL Lower threshold of channel for ADC automatic comparison.
 * @param CompCtrl This parameter can be a value of @ref ADC_Compare_Control as following:
 * 		@arg ADC_COMP_SMALLER_THAN_THL: less than the lower threshold
 * 		@arg ADC_COMP_GREATER_THAN_THH: greater than the higher threshold
 * 		@arg ADC_COMP_WITHIN_THL_AND_THH: between the lower and higher threshold
 * 		@arg ADC_COMP_OUTSIDE_THL_AND_THH: out the range of the higher and lower threshold
 */
void ADC_SetComp(u8 ADC_channel, u16 CompThresH, u16 CompThresL, u8 CompCtrl)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	u32 value;

	assert_param(IS_ADC_CHN_SEL(ADC_channel));
	assert_param(IS_ADC_COMP_CRITERIA(CompCtrl));

	/* Set ADC channel threshold for comparison */
	adc->ADC_COMP_TH_CHx[ADC_channel] =
		(u32)(ADC_COMP_TH_H_CHx(CompThresH) | ADC_COMP_TH_L_CHx(CompThresL));

	/* Set ADC channel comparison criteria */
	value = adc->ADC_COMP_CTRL;
	value &= ~ADC_MASK_COMP_CTRL_CH(ADC_channel);
	value |= (CompCtrl << ADC_SHIFT_COMP_CTRL_CH(ADC_channel));
	adc->ADC_COMP_CTRL = value;

	/* Enable comparison interrupt */
	ADC_INTConfig(ADC_IT_COMP_CH_EN(ADC_channel), ENABLE);
}

/**
 * @brief Determine ADC FIFO is readable or not.
 * @return ADC FIFO is readable or not:
 * 		- 0: Not readable
 * 		- 1: Readable
 */
u32 ADC_Readable(void)
{
	u32 Status = ADC_GetStatus();
	u32 Readable = (((Status & ADC_BIT_FIFO_EMPTY) == 0) ? 1 : 0);

	return Readable;
}

/**
 * @brief Read data from ADC receive FIFO .
 * @return The conversion data with the channel index that the data belongs to.
 */
u32 ADC_Read(void)
{
	u32 value = ADC_ID_AND_DATA(ADC->ADC_DATA_GLOBAL);

	return value;
}

/**
 * @brief Read data in auto mode continuously.
 * @param pBuf Pointer to buffer to keep sample data.
 * @param len Number of sample data to be read.
 */
void ADC_ReceiveBuf(u32 *pBuf, u32 len)
{
	u32 i = 0;

	ADC_ClearFIFO();

	ADC_AutoCSwCmd(ENABLE);

	for (i = 0; i < len; i++) {
		while (ADC_Readable() == 0);
		pBuf[i] = ADC_Read();
	}
	ADC_AutoCSwCmd(DISABLE);
}

/**
 * @brief Clear ADC FIFO.
 */
void ADC_ClearFIFO(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	adc->ADC_CLR_FIFO = ADC_BIT_CLR_FIFO;
	while (adc->ADC_FLR != 0);
	adc->ADC_CLR_FIFO = 0;
}

/**
 * @brief Get ADC status.
 * @return Current status.
 */
u32 ADC_GetStatus(void)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	return adc->ADC_BUSY_STS;
}

/**
 * @brief Control the ADC module to do a conversion.
 * @param NewState This parameter can be one of the following values:
 * 		@arg ENABLE: Enable the analog module and analog mux, then start a new channel conversion.
 * 		@arg DISABLE: Disable the analog module and analog mux.
 * @note
 *         - Used in Software Trigger Mode.
 *         - Every time this bit is set to 1, ADC module would switch to a new channel and do one conversion.
 *         - Every time a conversion is done, software must clear this bit manually.
 * @internal
 * @note Sync time: (6+2*hcnt)*adc_clk, hcnt_max = 255
 * @endinternal
 */
void ADC_SWTrigCmd(u32 NewState)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	if (NewState != DISABLE) {
		adc->ADC_SW_TRIG = ADC_BIT_SW_TRIG;

		/* Wait to sync signal */
		/* power_on delay: 180us */
		DelayUs(309);
	} else {
		adc->ADC_SW_TRIG = 0;

		/* Wait to sync signal */
		/* power_off delay: 4us */
		DelayUs(129);
	}
}

/**
 * @brief Enable or disable the automatic channel switch.
 * @param NewState This parameter can be one of the following values:
 * 		@arg ENABLE: Enable the automatic channel switch.
 * 		@arg DISABLE: Disable the automatic channel switch.
 * @note
 *         - Used in Automatic Mode.
 *         - When setting this bit, an automatic channel switch starts from the first channel in the channel switch list.
 *         - If an automatic channel switch is in progress, writing 0 will terminate the automatic channel switch.
 * @internal
 * @note Sync time: (6+2*hcnt)*adc_clk, hcnt_max = 255
 * @endinternal
 */
void ADC_AutoCSwCmd(u32 NewState)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	if (NewState != DISABLE) {
		adc->ADC_AUTO_CSW_CTRL = ADC_BIT_AUTOSW_EN;

		/* Wait to sync signal */
		/* power_on delay: 180us */
		DelayUs(309);
	} else {
		adc->ADC_AUTO_CSW_CTRL = 0;

		/* Wait to sync signal */
		/* power_off delay: 4us */
		DelayUs(129);
	}
}

/**
 * @brief Initialize the trigger timer in ADC Timer-Trigger Mode.
 * @param Tim_Idx Index of a basic timer that would be used to trigger ADC conversion.
 *        This parameter should be 0-7.
 * @param PeriodMs Period of trigger timer in ms, which can be 1ms-131071ms.
 * @param NewState This parameter can be one of the following values:
 * 		@arg ENABLE: Enable the ADC timer trigger mode.
 * 		@arg DISABLE: Disable the ADC timer trigger mode.
 * @note Used in Timer-Trigger Mode.
 */
void ADC_TimerTrigCmd(u8 Tim_Idx, u32 PeriodMs, u32 NewState)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	RTIM_TimeBaseInitTypeDef TIM_InitStruct;

	assert_param(IS_ADC_VALID_TIM(Tim_Idx));
	adc->ADC_EXT_TRIG_TIMER_SEL = Tim_Idx;

	if (NewState != DISABLE) {
		/* avoid overflow */
		assert_param(PeriodMs > 0 && PeriodMs < 131072);

		RTIM_TimeBaseStructInit(&TIM_InitStruct);
		TIM_InitStruct.TIM_Idx = Tim_Idx;
		/* ms to tick */
		TIM_InitStruct.TIM_Period = (PeriodMs * 32768) / 1000;
		RTIM_TimeBaseInit(TIMx[Tim_Idx], &TIM_InitStruct, TIMx_irq[Tim_Idx], (IRQ_FUN)NULL, (u32)NULL);
		RTIM_Cmd(TIMx[Tim_Idx], ENABLE);
	} else {
		RTIM_Cmd(TIMx[Tim_Idx], DISABLE);
	}
}

/**
 * @brief Set ADC oversample parameters.
 * @param OS_Shift Oversample right shift bit. This parameter can be a value of @ref ADC_OS_Shift.
 * @param OS_Ratio Oversample ratio. This parameter can be a value of @ref ADC_OS_Ratio.
 * @param OS_Mode Oversample mode. This parameter can be a value of @ref ADC_OS_Mode.
 */
void ADC_SetOverSample(ADC_OS_Shift OS_Shift, ADC_OS_Ratio OS_Ratio, ADC_OS_Mode OS_Mode)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	u32 value;

	value = adc->ADC_OVERSAMPLE;
	value &= ~(ADC_MASK_OSF | ADC_MASK_OSR | ADC_BIT_OV_MODE);
	value |= ADC_OSF(OS_Shift) | ADC_OSR(OS_Ratio);

	if (ADC_OS_REGULAR == OS_Mode) {
		value |= ADC_BIT_OV_MODE;
	}

	adc->ADC_OVERSAMPLE = value;
}

/**
 * @brief Set threshold ADC sample waiting time.
 * @param TimeOutCnt Waiting count, waiting time = Waiting count * sample period.
 */
void ADC_SetBreakTO(u16 TimeOutCnt)
{
	ADC_TypeDef *adc = ADC;
	u32 value;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	value = adc->ADC_BRK_CNT;
	value &= ~ADC_MASK_BREAK_TIMEOUT;
	value |= ADC_BREAK_TIMEOUT(TimeOutCnt);
	adc->ADC_BRK_CNT = value;
}

/**
 * @brief Keep adc power on or not after shutdown.
 * @param NewState This parameter can be one of the following values:
 * 		@arg ENABLE: Keep ADC power on after shutdown.
 * 		@arg DISABLE: Do not keep ADC power on after shutdown.
 */
void ADC_KeepPowerCmd(u32 NewState)
{
	ADC_TypeDef *adc = ADC;

	if (TrustZone_IsSecure()) {
		adc = ADC_S;
	}

	if (ENABLE == NewState) {
		adc->ADC_PWR_CTRL |= ADC_BIT_PWR_KEEP;
	} else {
		adc->ADC_PWR_CTRL &= ~ADC_BIT_PWR_KEEP;
	}
}

/**
 * @brief Initialize ADC calibration parameters according to EFuse.
 * @param CalPara Pointer to ADC calibration parameter structure.
 */
void ADC_InitCalPara(ADC_CalParaTypeDef *CalPara)
{
	u8 index;
	u8 EfuseBuf[6];
	u32 AdcCalAddr = NORM_VOL_ADDR;
	u16 K_A, K_B, K_C;
	s32 ka, kb, kc;

	for (index = 0; index < 6; index++) {
		OTP_Read8(AdcCalAddr + index, EfuseBuf + index);
	}
	K_A = EfuseBuf[1] << 8 | EfuseBuf[0];
	K_B = EfuseBuf[3] << 8 | EfuseBuf[2];
	K_C = EfuseBuf[5] << 8 | EfuseBuf[4];

	if (K_A == 0xFFFF) {
		K_A = 0x0;
	}

	if (K_B == 0xFFFF) {
		K_B = 0x6968;
	}

	if (K_C == 0xFFFF) {
		K_C = 0XFFAC;
	}

	ka = (K_A & BIT15) ? -(0x10000 - K_A) : (K_A & 0x7FFF);
	kb = (K_B & 0xFFFF);
	kc = (K_C & BIT15) ? -(0x10000 - K_C) : (K_C & 0x7FFF);

	CalPara->cal_a = ka;
	CalPara->cal_b = kb;
	CalPara->cal_c = kc;
	CalPara->init_done = TRUE;
}

/**
 * @brief Get normal channel voltage value in mV.
 * @param chan_data ADC conversion data.
 * @return ADC voltage value in mV.
 */
s32 ADC_GetVoltage(u32 chan_data)
{
	s64 ka, kb;
	s32 kc;
	s32 ch_vol;

	if (!CalParaNorm.init_done) {
		ADC_InitCalPara(&CalParaNorm);
	}

	ka = CalParaNorm.cal_a;
	kb = CalParaNorm.cal_b;
	kc = CalParaNorm.cal_c;

	ch_vol = ((ka * chan_data * chan_data) >> 26) + ((kb * chan_data) >> 15) + (kc >> 6);

	return ch_vol;
}

/**
  * @brief Get normal channel sample value according to voltage in mV.
  * @param VolMV ADC Voltage in mV.
  * @return ADC conversion data.
  */
u32 ADC_GetSampleValue(s32 VolMV)
{
	s64 ka, kb;
	s32 kc;
	s64 discriminant;
	s64 result;

	if (!CalParaNorm.init_done) {
		ADC_InitCalPara(&CalParaNorm);
	}

	ka = CalParaNorm.cal_a;
	kb = CalParaNorm.cal_b;
	kc = CalParaNorm.cal_c;

	/* calibrated para A may be 0 */
	if (ka == 0) {
		return ((VolMV << 15) - (kc << 9)) / kb;
	}

	discriminant = kb * kb + 64 * ka * VolMV - ka * kc;
	if (discriminant >= 0) {
		result = (sqrtf((float)discriminant) - (float)kb) * 1024.0f / (float)ka;

		if (result < 0) {
			return 0;
		} else if (result > 0xFFF) {
			return 0xFFF;
		} else {
			return (u32)result;
		}
	} else {
		assert_param(0);
		return 0;
	}
}

/**
 * @}
 */

/**
 * @}
 */

/**
 * @}
 */
