/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"

/** Introduction
  *
  *          ===================================================================
  *                                 	How to use this driver
  *          ===================================================================
  *			1. Enable peripheral clock using the following functions
  *				RCC_PeriphClockCmd(APBPeriph_SPI0, APBPeriph_SPI0_CLOCK, ENABLE) for SPI0;
  *				RCC_PeriphClockCmd(APBPeriph_SPI1, APBPeriph_SPI1_CLOCK, ENABLE) for SPI1;
  *
  *			2. Configure the SPIx pinmux.
  *				PinCtrl(PERIPHERAL_SPI0, PinmuxSelect, ON) for SPI0;
  *				PinCtrl(PERIPHERAL_SPI1, PinmuxSelect, ON) for SPI1;
  *
  *			3. Disable the SPI using the SSI_Cmd() function
  *
  *			4. Program the Polarity,Phase,Transfer Mode,Baud Rate Prescaler,DataFrameSize,
  *				Interrupt TRx Threshold level,DMA TRx Threshold level and other parameters using
  *				the SSI_Init() function.
  *
  *			5. Enable the SPI using the SSI_Cmd() function
  *
  *			6. When using poll:
  *				-Using SSI_Writeable() function make sure that the transmit FIFO is not full,
  *				then using SSI_WriteData() function to send data
  *
  *				-Using SSI_Readable() function make sure that the receive FIFO is not empty,
  *				then using SSI_ReadData() function to receive data
  *
  *			7. Enable corresponding interrupt using the function  SSI_INTConfig() if you need to
  *				use interrupt mode.
  *
  *			8. When using the DMA mode
  *				- Configure & Initialize the DMA
  *				- Active the DMA Tx or Rx using SSI_SetDmaEnable() function
  *
  */

static const char *const TAG = "SPI";

const SPI_DevTable SPI_DEV_TABLE[2] = {
	{SPI0_DEV, GDMA_HANDSHAKE_INTERFACE_SPI0_TX, GDMA_HANDSHAKE_INTERFACE_SPI0_RX, SPI0_IRQ},
	{SPI1_DEV, GDMA_HANDSHAKE_INTERFACE_SPI1_TX, GDMA_HANDSHAKE_INTERFACE_SPI1_RX, SPI1_IRQ},
};

/** @addtogroup Ameba_Periph_Driver
  * @{
  */

/** @defgroup SPI SPI
* @brief SPI driver modules
* @{
*/


/* Exported functions --------------------------------------------------------*/
/** @defgroup SPI_Exported_Functions SPI Exported Functions
  * @{
  */


/**
  * @brief  Fill each SSI_InitStruct member with its default value.
  * @param  SSI_InitStruct Pointer to a @ref SSI_InitTypeDef structure which will be
  *         initialized.
  */
void
SSI_StructInit(SSI_InitTypeDef *SSI_InitStruct)
{
	SSI_InitStruct->SPI_RxThresholdLevel  = 0;  // if number of entries in th RX FIFO >= (RxThresholdLevel+1), RX interrupt asserted
	SSI_InitStruct->SPI_TxThresholdLevel  = 32;  // if number of entries in th TX FIFO <= TxThresholdLevel, TX interrupt asserted
	SSI_InitStruct->SPI_DmaRxDataLevel    = 3;
	SSI_InitStruct->SPI_DmaTxDataLevel    = 56;
	SSI_InitStruct->SPI_SlaveSelectEnable = 0;
	SSI_InitStruct->SPI_ClockDivider      = 6;
	SSI_InitStruct->SPI_DataFrameNumber   = 0;
	SSI_InitStruct->SPI_DataFrameFormat   = FRF_MOTOROLA_SPI;
	SSI_InitStruct->SPI_DataFrameSize     = DFS_8_BITS;
	SSI_InitStruct->SPI_InterruptMask     = 0x0;
	SSI_InitStruct->SPI_SclkPhase         = SCPH_TOGGLES_AT_START;
	SSI_InitStruct->SPI_SclkPolarity      = SCPOL_INACTIVE_IS_HIGH;
	SSI_InitStruct->SPI_TransferMode      = TMOD_TR;
}


/**
  * @brief    Initialize the SPI registers according to the specified parameters
  *         in SSI_InitStruct.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SSI_InitStruct Pointer to a @ref SSI_InitTypeDef structure that contains
  *         the configuration information for the SPI peripheral.
  */

void SSI_Init(SPI_TypeDef *spi_dev, SSI_InitTypeDef *SSI_InitStruct)
{
	u32 TempValue  = 0;

	SSI_Cmd(spi_dev, DISABLE);

	/* REG_DW_SSI_CTRLR0 */
	TempValue |= SSI_InitStruct->SPI_DataFrameSize;
	TempValue |= (SSI_InitStruct->SPI_DataFrameFormat << 4);
	TempValue |= (SSI_InitStruct->SPI_SclkPhase << 6);
	TempValue |= (SSI_InitStruct->SPI_SclkPolarity << 7);
	TempValue |= (SSI_InitStruct->SPI_TransferMode << 8);
	TempValue &= ~SPI_BIT_SLV_OE;//(SlaveOutputEnable);

	spi_dev->SPI_CTRLR0 = TempValue;

	/* REG_DW_SSI_TXFTLR */
	spi_dev->SPI_TXFTLR = SSI_InitStruct->SPI_TxThresholdLevel;

	/* REG_DW_SSI_RXFTLR */
	spi_dev->SPI_RXFTLR = SSI_InitStruct->SPI_RxThresholdLevel;

	/* Master Only:REG_DW_SSI_CTRLR1, REG_DW_SSI_SER, REG_DW_SSI_BAUDR*/
	if (SSI_InitStruct->SPI_Role & SSI_MASTER) {
		spi_dev->SPI_CTRLR1 = SSI_InitStruct->SPI_DataFrameNumber;
		SSI_SetSlaveEnable(spi_dev, SSI_InitStruct->SPI_SlaveSelectEnable);
		spi_dev->SPI_BAUDR = SSI_InitStruct->SPI_ClockDivider;
		/* Default RX sample delay to 1 cycle; improves timing margin at high speed with no impact at low speed */
		SSI_SetSampleDelay(spi_dev, 1);
	}

	/* REG_DW_SSI_IMR */
	spi_dev->SPI_IMR = SSI_InitStruct->SPI_InterruptMask;

	/* DMA TX level set; the RX level is set by SSI_RXGDMA_Init() to match its GDMA burst */
	SSI_SetDmaLevel(spi_dev, SSI_InitStruct->SPI_DmaTxDataLevel);

	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Enable or disable SPIx peripheral.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  NewStatus This parameter can be one of the following values:
  *            @arg ENABLE
  *            @arg DISABLE
  */

void SSI_Cmd(SPI_TypeDef *spi_dev, u32 NewStatus)
{
	if (NewStatus != DISABLE) {
		spi_dev->SPI_SSIENR |= SPI_BIT_SSI_EN;
	} else {
		spi_dev->SPI_SSIENR &= ~SPI_BIT_SSI_EN;
	}
}

/**
  * @brief  Mask or unmask SPIx interrupt.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SSI_IT This parameter can be one of the following values or mixed:
  *            @arg SPI_BIT_TXEIM
  *            @arg SPI_BIT_TXOIM
  *            @arg SPI_BIT_RXUIM
  *            @arg SPI_BIT_RXOIM
  *            @arg SPI_BIT_RXFIM
  *            @arg SPI_BIT_MSTIM_FAEIM
  *            @arg SPI_BIT_TXUIM
  *            @arg SPI_BIT_SSRIM
  * @param   newState This parameter can be one of the following values:
  *            @arg ENABLE
  *            @arg DISABLE
  * @note  BIT_IMR_TXUIM, BIT_IMR_SSRIM are for Slave only.
  */
void SSI_INTConfig(SPI_TypeDef *spi_dev, u32 SSI_IT, u32 newState)
{
	if (newState == ENABLE) {
		/* Enable the selected SSI interrupts */
		spi_dev->SPI_IMR |= SSI_IT;
	} else {
		/* Disable the selected SSI interrupts */
		spi_dev->SPI_IMR &= ~SSI_IT;
	}
}

/**
  * @brief  Set SPIx as Master or Slave.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  role This parameter can be one of the following values:
  *            @arg SSI_MASTER
  *            @arg SSI_SLAVE
  */
void SSI_SetRole(SPI_TypeDef *spi_dev, u32 role)
{
	u32 Temp;

	Temp = HAL_READ32(SYSTEM_CTRL_BASE, REG_LSYS_PLAT_CTRL);
	if (spi_dev == SPI0_DEV) {
		Temp &= ~LSYS_BIT_SPI0_MST;
		if (role == SSI_MASTER) {
			Temp |= LSYS_BIT_SPI0_MST;
		}
	} else {
		Temp &= ~LSYS_BIT_SPI1_MST;
		if (role == SSI_MASTER) {
			Temp |= LSYS_BIT_SPI1_MST;
		}
	}
	HAL_WRITE32(SYSTEM_CTRL_BASE, REG_LSYS_PLAT_CTRL, Temp);
}


/**
  * @brief  Set SPIx clock polarity.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SclkPolarity This parameter can be one of the following values:
  *            @arg SCPOL_INACTIVE_IS_HIGH
  *            @arg SCPOL_INACTIVE_IS_LOW
  */

void SSI_SetSclkPolarity(SPI_TypeDef *spi_dev, u32 SclkPolarity)
{
	u32 Ctrlr0Value;

	Ctrlr0Value = spi_dev->SPI_CTRLR0;
	Ctrlr0Value &= ~SPI_BIT_SCPOL;
	Ctrlr0Value |= (SclkPolarity << 7);

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR0 = Ctrlr0Value;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPIx clock phase.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SclkPhase This parameter can be one of the following values:
  *            @arg SCPH_TOGGLES_AT_START
  *            @arg SCPH_TOGGLES_IN_MIDDLE
  */

void SSI_SetSclkPhase(SPI_TypeDef *spi_dev, u32 SclkPhase)
{
	u32 Ctrlr0Value;

	Ctrlr0Value = spi_dev->SPI_CTRLR0;
	Ctrlr0Value &= ~SPI_BIT_SCPH;
	Ctrlr0Value |= (SclkPhase << 6);

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR0 = Ctrlr0Value;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set or reset SPIx CSF_EN bit.
  *         When set, it enables SPI to force CS signal keep low until the amount of data bits (DFS * NDF) had been sent/received.
  *         SPI master will force the CS signal low even when the TX FIFO is empty during transmission
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  newState This parameter can be one of the following values:
  *            @arg ENABLE
  *            @arg DISABLE
  * @note Only valid for master
  *       If enabled, the NDF in register CTRL1 must be set.
  */
void SSI_SetCSForce(SPI_TypeDef *spi_dev, u32 newState)
{
	u32 Ctrlr0Value = spi_dev->SPI_CTRLR0;

	if (newState == ENABLE) {
		Ctrlr0Value |= SPI_BIT_CSF_EN;
	} else {
		Ctrlr0Value &= ~SPI_BIT_CSF_EN;
	}

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR0 = Ctrlr0Value;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPIx data frame size.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  DataFrameSize This parameter can be one of the following values:
  *            @arg DFS_4_BITS
  *            @arg DFS_5_BITS
  *            @arg DFS_6_BITS
  *            @arg DFS_7_BITS
  *            @arg DFS_8_BITS
  *            @arg DFS_9_BITS
  *            @arg DFS_10_BITS
  *            @arg DFS_11_BITS
  *            @arg DFS_12_BITS
  *            @arg DFS_13_BITS
  *            @arg DFS_14_BITS
  *            @arg DFS_15_BITS
  *            @arg DFS_16_BITS
  */

void SSI_SetDataFrameSize(SPI_TypeDef *spi_dev, u32 DataFrameSize)
{
	u32 Ctrlr0Value;

	Ctrlr0Value = spi_dev->SPI_CTRLR0;
	Ctrlr0Value &= ~SPI_MASK_DFS;
	Ctrlr0Value |= DataFrameSize;

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR0 = Ctrlr0Value;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPIx the number of data frame to be transferred.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  DataFrameNumber The number of data frames that to be transferred.
  * @note Only valid for master
  *       When CSF_EN is disabled, it is valid only when the device is configured as a master in TMOD_RO mode
  *       When CSF_EN is enabled, it is valid in all TMODs of master
  */
void SSI_SetDataFrameNumber(SPI_TypeDef *spi_dev, u32 DataFrameNumber)
{
	u32 Ctrlr1Value;

	assert_param((DataFrameNumber >= 1) && (DataFrameNumber <= 0x10000));

	Ctrlr1Value = spi_dev->SPI_CTRLR1;
	Ctrlr1Value &= ~SPI_MASK_NDF;
	Ctrlr1Value |= SPI_NDF(DataFrameNumber - 1);

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR1 = Ctrlr1Value;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPI SS Toggle Phase.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  TogglePhase This parameter can be one of the following values:
  *            @arg SPI_SS_NOT_TOGGLE , means SPI support continuous transfer when spi_cph=0
  *            @arg SPI_SS_TOGGLE, means SPI does not support continuous transfer when spi_cph=0
  *              and SS(CS) needs break.
  * @note  SS Toggle function is valid only for master.
  */
void SSI_SetSSTogglePhase(SPI_TypeDef *spi_dev, u32 TogglePhase)
{
	u32 Ctrlr0Value;

	Ctrlr0Value = spi_dev->SPI_CTRLR0;
	Ctrlr0Value &= ~SPI_BIT_SS_T;
	Ctrlr0Value |= (TogglePhase << 31);

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR0 = Ctrlr0Value;
	SSI_Cmd(spi_dev, ENABLE);
}


/**
  * @brief  Set or reset SPIx data swap bit.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SwapStatus This parameter can be one of the following values or mixed:
  *            @arg SPI_BIT_TXBYTESWAP
  *            @arg SPI_BIT_TXBITSWAP
  *            @arg SPI_BIT_RXBYTESWAP
  *            @arg SPI_BIT_RXBITSWAP
  * @param   newState This parameter can be one of the following values:
  *            @arg ENABLE
  *            @arg DISABLE
  */
void SSI_SetDataSwap(SPI_TypeDef *spi_dev, u32 SwapStatus, u32 newState)
{
	u32 Ctrlr0Value = spi_dev->SPI_CTRLR0;

	if (newState == ENABLE) {
		Ctrlr0Value |= SwapStatus;
	} else {
		Ctrlr0Value &= ~SwapStatus;
	}

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR0 = Ctrlr0Value;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPIx Rx Sample Delay. support from AZ BCUT
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SampleDelay The number of ssi_clk cycles that to be delayed.
  * @note  The max clk delay cycle is 4.
  */

void SSI_SetSampleDelay(SPI_TypeDef *spi_dev, u32 SampleDelay)
{
	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_RX_SAMPLE_DLY = (SampleDelay & SPI_MASK_RSD);
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPIx the number of data frame to be received.
  * @note Valid only when the device is configured as a master in TMOD_RO mode
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  DataFrameNumber The number of data frames that to be received.
  */

void SSI_SetReadLen(SPI_TypeDef *spi_dev, u32 DataFrameNumber)
{
	assert_param((DataFrameNumber >= 1) && (DataFrameNumber <= 0x10000));

	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_CTRLR1 = DataFrameNumber - 1;
	SSI_Cmd(spi_dev, ENABLE);
}

/**
  * @brief  Set SPIx clock divider.
  * @note Valid only when the device is configured as a master.
  *    And The LSB is always set to 0,and is unaffected by a write operation.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  ClockDivider Even value between 2 and 65534.
  *		     And Fsclk_out=Fssi_clk/ClockDivider.
  */

void SSI_SetBaudDiv(SPI_TypeDef *spi_dev, u32 ClockDivider)
{
	SSI_Cmd(spi_dev, DISABLE);
	spi_dev->SPI_BAUDR = (ClockDivider & SPI_MASK_SCKDV);
	SSI_Cmd(spi_dev, ENABLE);
}



/**
  * @brief Enable or disable SPIx TDMA and RDMA .
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  newState  This parameter can be one of the following values:
  *              @arg ENABLE
  *              @arg DISABLE
  * @param  Mask  This parameter can be one of the following values or mixed:
  *              @arg SPI_BIT_TDMAE
  *              @arg SPI_BIT_RDMAE
  */

void SSI_SetDmaEnable(SPI_TypeDef *spi_dev, u32 newState, u32 Mask)
{
	if (newState == DISABLE) {
		spi_dev->SPI_DMACR &= ~Mask;
	} else {
		spi_dev->SPI_DMACR |= Mask;
	}
}

/**
  * @brief Set SPIx DMA TxLevel.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  TxLevel  Transmit FIFO Threshold level.Value range: 0 to 63.
  *		The dma_tx_req is generated when the number of valid data entries in
  *		the transmit FIFO is equal to or below this field value.
  * @note  The RX level is not set here: SSI_RXGDMA_Init() sets it to match its GDMA source burst.
  */

void SSI_SetDmaLevel(SPI_TypeDef *spi_dev, u32 TxLevel)
{
	/* Set TX FIFO water level to trigger Tx DMA transfer */
	spi_dev->SPI_DMATDLR = TxLevel;
}

/**
  * @brief    Init and Enable SPI TX GDMA.
  * @param  Index 0 or 1.
  * @param  GDMA_InitStruct Pointer to a GDMA_InitTypeDef structure that contains
  *         the configuration information for the GDMA peripheral.
  * @param  CallbackData GDMA callback data.
  * @param  CallbackFunc GDMA callback function.
  * @param  pTxData Tx Buffer.
  * @param  Length Tx Count.
  * @return The result of TX GDMA initialization:
  *         - TRUE: TX GDMA initialization successful
  *         - FALSE: TX GDMA initialization failed
  */

bool SSI_TXGDMA_Init(
	u32 Index,
	PGDMA_InitTypeDef GDMA_InitStruct,
	void *CallbackData,
	IRQ_FUN CallbackFunc,
	u8 *pTxData,
	u32 Length
)
{
	SPI_TypeDef *SPIx = SPI_DEV_TABLE[Index].SPIx;
	u32 DataFrameSize = SSI_GetDataFrameSize(SPIx);
	u8 GdmaChnl;

	assert_param(GDMA_InitStruct != NULL);

	DCache_CleanInvalidate((u32) pTxData, Length);

	GdmaChnl = GDMA_ChnlAlloc(0, CallbackFunc, (u32)CallbackData, INT_PRI_MIDDLE);
	if (GdmaChnl == 0xFF) {
		return FALSE;
	}

	GDMA_StructInit(GDMA_InitStruct);
	GDMA_InitStruct->GDMA_DIR     = TTFCMemToPeri;
	GDMA_InitStruct->GDMA_DstHandshakeInterface = SPI_DEV_TABLE[Index].Tx_HandshakeInterface;
	GDMA_InitStruct->GDMA_DstAddr = (u32)&SPI_DEV_TABLE[Index].SPIx->SPI_DRx;
	GDMA_InitStruct->GDMA_Index   = 0;
	GDMA_InitStruct->GDMA_ChNum   = GdmaChnl;
	GDMA_InitStruct->GDMA_IsrType = (BlockType | TransferType | ErrType);

	GDMA_InitStruct->GDMA_SrcMsize = MsizeOne;
	GDMA_InitStruct->GDMA_DstMsize = MsizeFour;
	GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthFourBytes;
	GDMA_InitStruct->GDMA_DstDataWidth = TrWidthOneByte;
	GDMA_InitStruct->GDMA_DstInc = NoChange;
	GDMA_InitStruct->GDMA_SrcInc = IncType;

	/*  Configure GDMA transfer */
	if (DataFrameSize > 8) {
		/*  16~9 bits mode */
		if (((Length & 0x03) == 0) && (((u32)(pTxData) & 0x03) == 0)) {
			/*  4-bytes aligned, move 4 bytes each transfer */
			GDMA_InitStruct->GDMA_SrcMsize = MsizeFour;
			GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthFourBytes;
			GDMA_InitStruct->GDMA_DstMsize = MsizeEight;
			GDMA_InitStruct->GDMA_DstDataWidth = TrWidthTwoBytes;
			GDMA_InitStruct->GDMA_BlockSize = Length >> 2;
		} else if (((Length & 0x01) == 0) && (((u32)(pTxData) & 0x01) == 0)) {
			/*  2-bytes aligned, move 2 bytes each transfer */
			GDMA_InitStruct->GDMA_SrcMsize = MsizeEight;
			GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthTwoBytes;
			GDMA_InitStruct->GDMA_DstMsize = MsizeEight;
			GDMA_InitStruct->GDMA_DstDataWidth = TrWidthTwoBytes;
			GDMA_InitStruct->GDMA_BlockSize = Length >> 1;
		} else {
			RTK_LOGE(TAG, "SSI_TXGDMA_Init: Aligment Err: pTxData=%p,  Length=%lu\n", pTxData, Length);
			GDMA_ChnlFree(0, GdmaChnl);
			return FALSE;
		}
	} else {
		/*  8~4 bits mode */
		if (((Length & 0x03) == 0) && (((u32)(pTxData) & 0x03) == 0)) {
			/*  4-bytes aligned, move 4 bytes each transfer */
			GDMA_InitStruct->GDMA_SrcMsize = MsizeOne;
			GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthFourBytes;
			GDMA_InitStruct->GDMA_BlockSize = Length >> 2;
		} else {
			GDMA_InitStruct->GDMA_SrcMsize = MsizeFour;
			GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthOneByte;
			GDMA_InitStruct->GDMA_BlockSize = Length;
		}
		GDMA_InitStruct->GDMA_DstMsize = MsizeFour;
		GDMA_InitStruct->GDMA_DstDataWidth = TrWidthOneByte;
	}
	/* DMA block transfer size up to 2097151 on AmebaGreen2 */
	assert_param(GDMA_InitStruct->GDMA_BlockSize <= 2097151);


	/* the DMA request comes when the valid TX FIFO data is not more than the level: keep 8 free entries, which is the dst burst (8 items,
	 * or 4 items for <= 8 bits frames). 56 is also the former default level set by SSI_Init */
	SPIx->SPI_DMATDLR = SSI_TX_FIFO_DEPTH - 8;

	GDMA_InitStruct->GDMA_SrcAddr = (u32)pTxData;

	/*  Enable GDMA for TX */
	GDMA_Init(GDMA_InitStruct->GDMA_Index, GDMA_InitStruct->GDMA_ChNum, GDMA_InitStruct);
	GDMA_Cmd(GDMA_InitStruct->GDMA_Index, GDMA_InitStruct->GDMA_ChNum, ENABLE);

	return TRUE;
}

/**
  * @brief    Init and Enable SPI RX GDMA.
  * @param  Index 0 or 1.
  * @param  GDMA_InitStruct Pointer to a GDMA_InitTypeDef structure that contains
  *         the configuration information for the GDMA peripheral.
  * @param  CallbackData GDMA callback data.
  * @param  CallbackFunc GDMA callback function.
  * @param  pRxData Rx Buffer.
  * @param  Length Rx Count.
  * @return The result of RX GDMA initialization:
  *         - TRUE: RX GDMA initialization successful
  *         - FALSE: RX GDMA initialization failed
  * @note  It sets the RX DMA level to 15 (DMARDLR), matching its GDMA source burst of 16 frames, so the RX level
  *		needs no setting by the caller.
  */

bool
SSI_RXGDMA_Init(
	u8 Index,
	GDMA_InitTypeDef *GDMA_InitStruct,
	void *CallbackData,
	IRQ_FUN CallbackFunc,
	u8  *pRxData,
	u32 Length
)
{
	SPI_TypeDef *SPIx = SPI_DEV_TABLE[Index].SPIx;
	u32 DataFrameSize = SSI_GetDataFrameSize(SPIx);
	u8 GdmaChnl;

	assert_param(GDMA_InitStruct != NULL);

	DCache_CleanInvalidate((u32) pRxData, Length);

	GdmaChnl = GDMA_ChnlAlloc(0, CallbackFunc, (u32)CallbackData, INT_PRI_MIDDLE);
	if (GdmaChnl == 0xFF) {
		// No Available DMA channel
		return FALSE;
	}

	GDMA_StructInit(GDMA_InitStruct);
	GDMA_InitStruct->GDMA_DIR       = TTFCPeriToMem;
	GDMA_InitStruct->GDMA_ReloadSrc = 0;
	GDMA_InitStruct->GDMA_SrcHandshakeInterface    = SPI_DEV_TABLE[Index].Rx_HandshakeInterface;
	GDMA_InitStruct->GDMA_SrcAddr   = (u32)&SPI_DEV_TABLE[Index].SPIx->SPI_DRx;
	GDMA_InitStruct->GDMA_Index     = 0;
	GDMA_InitStruct->GDMA_ChNum     = GdmaChnl;
	GDMA_InitStruct->GDMA_IsrType   = (BlockType | TransferType | ErrType);

	GDMA_InitStruct->GDMA_DstInc = IncType;
	GDMA_InitStruct->GDMA_SrcInc = NoChange;
	/* The SPI RX DMA level + 1 has to equal the GDMA source burst (16 frames, one frame per beat) */
	SPIx->SPI_DMARDLR = 15;
	GDMA_InitStruct->GDMA_SrcMsize = MsizeSixteen;

	/*  Configure GDMA transfer */
	if (DataFrameSize > 8) {
		/*  16~9 bits mode */
		GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthTwoBytes;
		GDMA_InitStruct->GDMA_BlockSize = Length >> 1;

		if (((Length & 0x03) == 0) && (((u32)(pRxData) & 0x03) == 0)) {
			/*  4-bytes aligned, move 4 bytes each transfer */
			GDMA_InitStruct->GDMA_DstMsize = MsizeFour;
			GDMA_InitStruct->GDMA_DstDataWidth = TrWidthFourBytes;
		} else if (((Length & 0x01) == 0) && (((u32)(pRxData) & 0x01) == 0)) {
			/*  2-bytes aligned, move 2 bytes each transfer */
			GDMA_InitStruct->GDMA_DstMsize = MsizeEight;
			GDMA_InitStruct->GDMA_DstDataWidth = TrWidthTwoBytes;
		} else {
			RTK_LOGE(TAG, "SSI_RXGDMA_Init: Aligment Err: pRxData=%p,  Length=%lu\n", pRxData, Length);
			GDMA_ChnlFree(0, GdmaChnl);
			return FALSE;
		}
	} else {
		/*  8~4 bits mode */
		GDMA_InitStruct->GDMA_SrcDataWidth = TrWidthOneByte;
		GDMA_InitStruct->GDMA_BlockSize = Length;
		if (((Length & 0x03) == 0) && (((u32)(pRxData) & 0x03) == 0)) {
			/*  4-bytes aligned, move 4 bytes each transfer */
			GDMA_InitStruct->GDMA_DstMsize = MsizeOne;
			GDMA_InitStruct->GDMA_DstDataWidth = TrWidthFourBytes;
		} else {
			GDMA_InitStruct->GDMA_DstMsize = MsizeFour;
			GDMA_InitStruct->GDMA_DstDataWidth = TrWidthOneByte;
		}
	}

	/* DMA block transfer size up to 2097151 on AmebaGreen2 */
	assert_param(GDMA_InitStruct->GDMA_BlockSize <= 2097151);

	GDMA_InitStruct->GDMA_DstAddr = (u32)pRxData;

	/*  Enable GDMA for RX */
	GDMA_Init(GDMA_InitStruct->GDMA_Index, GDMA_InitStruct->GDMA_ChNum, GDMA_InitStruct);
	GDMA_Cmd(GDMA_InitStruct->GDMA_Index, GDMA_InitStruct->GDMA_ChNum, ENABLE);

	return TRUE;
}

/**
  * @brief Clear SPIx interrupt status.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  InterruptStatus  The value of current interrupt status .
  */

void SSI_SetIsrClean(SPI_TypeDef *spi_dev, u32 InterruptStatus)
{
	if (InterruptStatus & SPI_BIT_TXOIS) {
		(void)spi_dev->SPI_TXOICR;
	}

	if (InterruptStatus & SPI_BIT_RXUIS) {
		(void)spi_dev->SPI_RXUICR;
	}

	if (InterruptStatus & SPI_BIT_RXOIS) {
		(void)spi_dev->SPI_RXOICR;
	}

	if (InterruptStatus & SPI_BIT_MSTIS_FAEIS) {
		/* Another master is actively transferring data */
		/* TODO: Do reading data... */
		(void)spi_dev->SPI_MSTICR_FAEICR;
	}

	if (InterruptStatus & SPI_BIT_TXUIS) {
		/* For slave only. This register is used as TXUICR in slave mode*/
		(void)spi_dev->SPI_TXUICR;
	}

	if (InterruptStatus & SPI_BIT_SSRIS) {
		/* For slave only. This register is used as SSRICR in slave mode*/
		(void)spi_dev->SPI_SSRICR;
	}

}

/**
  * @brief Write data to SPIx transmit FIFO.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  value  The data value that is to be transmitted .
  */

void SSI_WriteData(SPI_TypeDef *spi_dev, u32 value)
{
	spi_dev->SPI_DRx[0] = (value & SPI_MASK_DRx);
}

/**
  * @brief Set SPIx Rx FIFO threshold level
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  RxThresholdLevel  Rx FIFO Threshold Level.Value range: 0 to 63.
  *		When the number of receive FIFO entries is greater than or equal to
  *		this value + 1, the receive FIFO full interrupt is triggered.
  */

void SSI_SetRxFifoLevel(SPI_TypeDef *spi_dev, u32 RxThresholdLevel)
{
	spi_dev->SPI_RXFTLR = RxThresholdLevel;
}

/**
  * @brief Set SPIx Tx FIFO threshold level.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  TxThresholdLevel  Tx FIFO Threshold Level.Value range: 0 to 63.
  *		When the number of transmit FIFO entries is less than or equal to this
  *		value, the transmit FIFO empty interrupt is triggered.
  */

void SSI_SetTxFifoLevel(SPI_TypeDef *spi_dev, u32 TxThresholdLevel)
{
	spi_dev->SPI_TXFTLR = TxThresholdLevel;
}

/**
  * @brief  Enable slave select.
  * @note  Valid only when the device is configured as a master.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  SlaveIndex The index of slave to be selected.
  */

void SSI_SetSlaveEnable(SPI_TypeDef *spi_dev, u32 SlaveIndex)
{
	if (SSI_Busy(spi_dev)) {
		RTK_LOGW(TAG, "SSI%lu is busy\n", SlaveIndex);
		return;
	}

	spi_dev->SPI_SER = (1 << SlaveIndex);
}

/**
  * @brief  Determine whether SPIx transmit FIFO is full or not
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Transmit FIFO is full or not:
  *         - 1: Not Full
  *         - 0: Full
  */

u32 SSI_Writeable(SPI_TypeDef *spi_dev)
{
	u8 status = 0;
	u32 value = 0;

	value = SSI_GetStatus(spi_dev);
	status = (((value & SPI_BIT_TFNF) != 0) ? 1 : 0);

	return status;
}

/**
  * @brief  Determine SPIx Receive FIFO is empty or not.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Receive FIFO is empty or not:
  *         - 1: Not Empty
  *         - 0: Empty
  */

u32 SSI_Readable(SPI_TypeDef *spi_dev)
{
	u32 Status = SSI_GetStatus(spi_dev);
	u32 Readable = (((Status & SPI_BIT_RFNE) != 0) ? 1 : 0);

	return Readable;
}

/**
  * @brief Read data from SPIx receive FIFO .
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Data received from SPI receive FIFO.
  */

u32 SSI_ReadData(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_DRx[0];
}

/**
  * @brief  Receive data from rx FIFO
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  RxData Buffer to save data read from SPI FIFO.
  * @param  Length Number of data to be read.
  * @return Transfer len
  */

u32 SSI_ReceiveData(SPI_TypeDef *spi_dev,
					void *RxData,
					u32 Length
				   )
{
	u32 ReceiveLevel;
	u32 DataFrameSize = SSI_GetDataFrameSize(spi_dev);
	volatile u32 Readable = SSI_Readable(spi_dev);
	u32 RxLength = Length;

	while (Readable) {
		ReceiveLevel = SSI_GetRxCount(spi_dev);

		while (ReceiveLevel--) {
			if (RxData != NULL) {
				if (DataFrameSize > 8) {
					/*  16~9 bits mode */
					*((u16 *)(RxData)) = (u16)SSI_ReadData(spi_dev);
					RxData = (void *)(((u16 *)RxData) + 1);
				} else {
					/*  8~4 bits mode */
					*((u8 *)(RxData)) = (u8)SSI_ReadData(spi_dev);
					RxData = (void *)(((u8 *)RxData) + 1);
				}
			} else {
				/*  for Master mode, doing TX also will got RX data, so drop the dummy data */
				(void) SSI_ReadData(spi_dev);
			}

			if (RxLength > 0) {
				RxLength--;
			}
			if (RxLength == 0) {
				break;
			}
		}

		if (RxLength == 0) {
			break;
		}

		Readable = SSI_Readable(spi_dev);
	}

	return (Length - RxLength);
}

/**
  * @brief  Send data to tx FIFO
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  TxData Buffer to be written to Tx FIFO.
  * @param  Length Number of data to be written.
  * @param  Role SSI_MASTER or SSI_SLAVE.
  * @return Transfer len
  */

u32 SSI_SendData(SPI_TypeDef *spi_dev,
				 void *TxData,
				 u32 Length,
				 u32 Role
				)
{
	u32 Writeable     = SSI_Writeable(spi_dev);
	u32 TxWriteMax    = SSI_TX_FIFO_DEPTH - SSI_GetTxCount(spi_dev);
	u32 DataFrameSize = SSI_GetDataFrameSize(spi_dev);
	u32 TxLength = Length;

	if (Writeable) {
		/* Disable Tx FIFO Empty IRQ */
		SSI_INTConfig(spi_dev, SPI_BIT_TXEIM, DISABLE);

		while (TxWriteMax--) {
			if (DataFrameSize > 8) {
				// 16~9 bits mode
				if (TxData != NULL) {
					SSI_WriteData(spi_dev, *((u16 *)(TxData)));
					TxData = (void *)(((u16 *)TxData) + 1);
				} else {
					// For master mode: Push a dummy to TX FIFO for Read
					if (Role == SSI_MASTER) {
						SSI_WriteData(spi_dev, (u16)0);// Dummy byte
					}
				}
			} else {
				// 8~4 bits mode
				if (TxData != NULL) {
					SSI_WriteData(spi_dev, *((u8 *)(TxData)));
					TxData = (void *)(((u8 *)TxData) + 1);
				} else {
					// For master mode: Push a dummy to TX FIFO for Read
					if (Role == SSI_MASTER) {
						SSI_WriteData(spi_dev, (u8)0);// Dummy byte
					}
				}
			}

			TxLength--;

			if (TxLength == 0) {
				break;
			}
		}

		/* Enable Tx FIFO Empty IRQ */
		SSI_INTConfig(spi_dev, SPI_BIT_TXEIM, ENABLE);
	}

	return (Length - TxLength);
}

/**
  * @brief  Get SPIx interrupt mask configuration.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return  The current interrupt mask register value, which can be a combination of:
  *            - SPI_BIT_TXEIM
  *            - SPI_BIT_TXOIM
  *            - SPI_BIT_RXUIM
  *            - SPI_BIT_RXOIM
  *            - SPI_BIT_RXFIM
  *            - SPI_BIT_MSTIM_FAEIM
  *            - SPI_BIT_TXUIM
  *            - SPI_BIT_SSRIM
  * @note  When a bit is 1, the corresponding interrupt is enabled; otherwise, it is disabled.
  */
u32 SPI_GetINTConfig(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_IMR;
}

/**
  * @brief Get SPIx the number of valid entries in receive FIFO.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return  The number of valid entries in receive FIFO.Value range:0-64.
  */
u32 SSI_GetRxCount(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_RXFLR & SPI_MASK_RXTFL;
}

/**
  * @brief Get SPIx the number of valid entries in transmit FIFO.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return  The number of valid entries in transmit FIFO.Value range:0-64.
  */
u32 SSI_GetTxCount(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_TXFLR & SPI_MASK_TXTFL;
}

/**
  * @brief Get SPIx transfer status.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Current transfer status, each bit of this value represents one transfer status:
  *
  *   bit 5 : TXE	Transmission Error.(valid when device is slave)
  *       - 0 : No Error
  *       - 1 : Transmission error
  *
  *   bit 4 : RFF	Receive FIFO Full.
  *       - 0 : Receive FIFO is not full
  *       - 1 : Receive FIFO is full
  *
  *   bit 3 : RFNE	Receive FIFO Not Empty.
  *       - 0 : Receive FIFO is empty
  *       - 1 : Receive FIFO is not empty
  *
  *   bit 2 : TFE	Transmit FIFO Empty.
  *       - 0 : Transmit FIFO is not empty
  *       - 1 : Transmit FIFO is empty
  *
  *   bit 1 : TFNF	Transmit FIFO Not Full.
  *       - 0 : Transmit FIFO is full
  *       - 1 : Transmit FIFO is not full
  *
  *   bit 0 : BUSY	SSI Busy Flag.
  *       - 0 : idle or disable
  *       - 1 : active transferring data
  *
  */

u32 SSI_GetStatus(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_SR;
}

/**
  * @brief  Get SPIx data frame size.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return  Data frame size in bits (value range: 4-16).
  */

u32 SSI_GetDataFrameSize(SPI_TypeDef *spi_dev)
{
	u32 size = ((spi_dev->SPI_CTRLR0) & SPI_MASK_DFS) + 1;
	return size;
}

/**
  * @brief Get SPIx data frame number.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return  Data frame number
  */
u32 SSI_GetDataFrameNumber(SPI_TypeDef *spi_dev)
{
	u32 ndf = ((spi_dev->SPI_CTRLR1) & SPI_MASK_NDF) + 1;
	return ndf;
}

/**
  * @brief  Check if SPIx is busy.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return SPIx busy status value:
  *         - 1: Busy
  *         - 0: Not Busy
  */

u32 SSI_Busy(SPI_TypeDef *spi_dev)
{
	u32 Status = SSI_GetStatus(spi_dev);
	u32 Busy = (((Status & SPI_BIT_BUSY) != 0) ? 1 : 0);

	return Busy;
}

/**
  * @brief Get SPIx Interrupt Status.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Current interrupt status, each bit of this value represents one interrupt status:
  *
  *   bit 7 : SSRIS  SS_N Rising Edge Detect Interrupt Status. (valid when device is slave)
  *       - 0 : ssi_ssr_intr interrupt not active after masking
  *       - 1 : ssi_ssr_intr interrupt is active after masking
  *
  *   bit 6 : TXUIS  Transmit FIFO Under Flow Interrupt Status. (valid when device is slave)
  *       - 0 : ssi_txu_intr interrupt is not active after masking
  *       - 1 : ssi_txu_intr interrupt is active after masking
  *
  *   bit 5 : FAEIS  Frame Alignment Interrupt Status. (valid when device is slave)
  *       - 0 : ssi_fae_intr interrupt not active after masking
  *       - 1 : ssi_fae_intr interrupt is active after masking
  *
  *   bit 5 : MSTIS  Multi-Master Contention Interrupt Status. (valid when device is master)
  *       - 0 : ssi_mst_intr interrupt not active after masking
  *       - 1 : ssi_mst_intr interrupt is active after masking
  *
  *   bit 4 : RXFIS	Receive FIFO Full Interrupt Status.
  *       - 0 : ssi_rxf_intr interrupt is not active after masking
  *       - 1 : ssi_rxf_intr interrupt is full after masking
  *
  *   bit 3 : RXOIS	Receive FIFO Overflow Interrupt Status.
  *       - 0 : ssi_rxo_intr interrupt is not active after masking
  *       - 1 : ssi_rxo_intr interrupt is active after masking
  *
  *   bit 2 : RXUIS	Receive FIFO Underflow Interrupt Status.
  *       - 0 : ssi_rxu_intr interrupt is not active after masking
  *       - 1 : ssi_rxu_intr interrupt is active after masking
  *
  *   bit 1 : TXOIS	Transmit FIFO Overflow Interrupt Status.
  *       - 0 : ssi_txo_intr interrupt is not active after masking
  *       - 1 : ssi_txo_intr interrupt is active after masking
  *
  *   bit 0 : TXEIS	Transmit FIFO Empty Interrupt Status.
  *       - 0 : ssi_txe_intr interrupt is not active after masking
  *       - 1 : ssi_txe_intr interrupt is active after masking
  *
  */

u32 SSI_GetIsr(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_ISR;
}

/**
  * @brief Get SPIx Raw Interrupt Status.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Current raw interrupt status, each bit of this value represents one raw interrupt status:
  *
  *   bit 7 : SSRIR  SS_N Rising Edge Detect Interrupt Status. (valid when device is slave)
  *       - 0 : ssi_ssr_intr interrupt not active after masking
  *       - 1 : ssi_ssr_intr interrupt is active after masking
  *
  *   bit 6 : TXUIR  Transmit FIFO Under Flow Interrupt Status. (valid when device is slave)
  *       - 0 : ssi_txu_intr interrupt is not active after masking
  *       - 1 : ssi_txu_intr interrupt is active after masking
  *
  *   bit 5 : FAEIR  Frame Alignment Interrupt Status. (valid when device is slave)
  *       - 0 : ssi_fae_intr interrupt not active after masking
  *       - 1 : ssi_fae_intr interrupt is active after masking
  *
  *   bit 5 : MSTIR	Multi-Master Contention Raw Interrupt Status.(valid when device is master)
  *       - 0 : ssi_mst_intr interrupt not active prior to masking
  *       - 1 : ssi_mst_intr interrupt is active prior to masking
  *
  *   bit 4 : RXFIR	Receive FIFO Full Raw Interrupt Status.
  *       - 0 : ssi_rxf_intr interrupt is not active prior to masking
  *       - 1 : ssi_rxf_intr interrupt is full prior to masking
  *
  *   bit 3 : RXOIR	Receive FIFO Overflow Raw Interrupt Status.
  *       - 0 : ssi_rxo_intr interrupt is not active prior to masking
  *       - 1 : ssi_rxo_intr interrupt is active prior to masking
  *
  *   bit 2 : RXUIR	Receive FIFO Underflow Raw Interrupt Status.
  *       - 0 : ssi_rxu_intr interrupt is not active prior to masking
  *       - 1 : ssi_rxu_intr interrupt is active prior to masking
  *
  *   bit 1 : TXOIR	 Transmit FIFO Overflow Raw Interrupt Status.
  *       - 0 : ssi_txo_intr interrupt is not active prior to masking
  *       - 1 : ssi_txo_intr interrupt is active prior to masking
  *
  *   bit 0 : TXEIR	Transmit FIFO Empty Raw Interrupt Status.
  *       - 0 : ssi_txe_intr interrupt is not active prior to masking
  *       - 1 : ssi_txe_intr interrupt is active prior to masking
  *
  */

u32 SSI_GetRawIsr(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_RISR;
}

/**
  * @brief Get which slave is selected.
  * @note  Valid only when the device is configured as a master.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return  Each bit of this value which is set to 1 corresponds to the slave being selected.
  */
u32 SSI_GetSlaveEnable(SPI_TypeDef *spi_dev)
{
	return spi_dev->SPI_SER;
}

/**
  * @brief Set slave output enable.
  * @note  Valid only when the device is configured as a slave.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @param  Status Where Status can be ENABLE or DISABLE.
  */
void SSI_SlaveOutputEnable(SPI_TypeDef *spi_dev, u32 Status)
{
	if (Status) {
		spi_dev->SPI_CTRLR0 &= ~SPI_BIT_SLV_OE;
	} else {
		spi_dev->SPI_CTRLR0 |= SPI_BIT_SLV_OE;
	}
}

/**
  * @brief  Perform FAE (Frame Alignment Error) recovery for SPI.
  * @note   When a FAE error is detected, SSI_EN is reset to recover the peripheral.
  * @param  spi_dev Where spi_dev can be SPI0_DEV or SPI1_DEV.
  * @return Recovery result:
  *         - TRUE: FAE error was detected and recovery performed.
  *         - FALSE: No FAE error detected.
  */
u32 SSI_SlaveErrRecovery(SPI_TypeDef *spi_dev)
{
	/* By spec, SPI_BIT_MSTIR_FAEIR is not visible to master under normal conditions,
	 * so this API can be safely called regardless of the current role configuration (by dd).
	 */

	/* Check if FAE error occurred */
	if (SSI_GetRawIsr(spi_dev) & SPI_BIT_MSTIR_FAEIR) {
		RTK_LOGW(TAG, "fae err occurs, reset SSI_EN\r\n");
		SSI_Cmd(spi_dev, DISABLE);
		SSI_Cmd(spi_dev, ENABLE);
		return TRUE;
	}

	return FALSE;
}
/**
  * @}
  */


/** @} */

/** @} */
