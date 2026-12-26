/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ameba_soc.h"

static const char *const TAG = "SDH";
SRAM_NOCACHE_DATA_SECTION
static SD_CardInfo card_info;
int (*sd_sema_take_fn)(u32);
int (*sd_sema_give_isr_fn)(u32);
static void (*cd_cb)(SD_RESULT);

/** @addtogroup Ameba_Periph_Driver
  * @{
  */

/** @defgroup SDHOST SDHOST
  * @brief SDHOST driver modules
  * @{
  */

/* Exported functions --------------------------------------------------------*/
/** @defgroup SDHOST_Exported_Functions SDHOST Exported Functions
  * @{
  */
/**
  * @brief  Handle the card detect GPIO interrupt.
  * @param  id GPIO pin ID (unused).
  * @param  event GPIO interrupt event indicating signal edge.
  */
static void SD_CardDetectHdl(u32 id, u32 event)
{
	(void)id;
	u32 level = event & 0x3;

	if (level == HAL_IRQ_FALL) { // high->low
		RTK_LOGI(TAG, "Card Detected!\n");
		if (card_info.sd_status == SD_NODISK) {
			if (sd_sema_give_isr_fn != NULL) {
				sd_sema_give_isr_fn(SD_SEMA_MAX_DELAY);
			}
		}
		card_info.sd_status = SD_INSERT;
	} else if (level == HAL_IRQ_RISE) { // low->high
		RTK_LOGI(TAG, "Card Removed!\n");
		card_info.sd_status = SD_NODISK;
	}

	if (cd_cb != NULL) {
		cd_cb(card_info.sd_status);
	}
}

/**
  * @brief  Configure the pinmux and GPIO settings for the SD host controller.
  */
static void SDIOH_Pinmux(void)
{
	GPIO_InitTypeDef GPIO_InitStruct_CD;
	u8 idx;
	u8 port_num;
	u8 pinmux_func = (SDH_Pin_Grp == 1) ? PINMUX_FUNCTION_SDIO_EXTRA : PINMUX_FUNCTION_SDIOH;

	/* Be consistent with order of SDIO_PAD[][]. */
	char *sdh_pin[] = {"CLK", "CMD", "D0", "D1", "D2", "D3"};
	GPIO_TypeDef *GPIO_PORTx[3] = {
		GPIOA_BASE,
		GPIOB_BASE,
		GPIOC_BASE
	};

	IRQn_Type GPIO_IRQ[3] = {
		GPIOA_IRQ,
		GPIOB_IRQ,
		GPIOC_IRQ
	};

	if (SDH_Pin_Grp >= 2) {
		RTK_LOGE(TAG, "Invalid SDH_Pin_Grp %d\n", SDH_Pin_Grp);
		return;
	}

	/* CLK & CMD & D0 & D1 */
	for (idx = 0; idx < 4; idx++) {
		Pinmux_Config(SDIO_PAD[SDH_Pin_Grp][idx], pinmux_func);
		PAD_PullCtrl(SDIO_PAD[SDH_Pin_Grp][idx], GPIO_PuPd_UP);
		RTK_LOGI(TAG, "SDH_%s --> P%c%d\n", sdh_pin[idx], 'A' + PORT_NUM(SDIO_PAD[SDH_Pin_Grp][idx]), PIN_NUM(SDIO_PAD[SDH_Pin_Grp][idx]));
	}

	/* D2 & D3 */
	if (sdioh_config.sdioh_bus_width == SDIOH_BUS_WIDTH_4BIT) {
		for (idx = 4; idx < 6; idx++) {
			Pinmux_Config(SDIO_PAD[SDH_Pin_Grp][idx], pinmux_func);
			PAD_PullCtrl(SDIO_PAD[SDH_Pin_Grp][idx], GPIO_PuPd_UP);
			RTK_LOGI(TAG, "SDH_%s --> P%c%d\n", sdh_pin[idx], 'A' + PORT_NUM(SDIO_PAD[SDH_Pin_Grp][idx]), PIN_NUM(SDIO_PAD[SDH_Pin_Grp][idx]));
		}
	}

	if (sdioh_config.sdioh_cd_pin != _PNC) {			/* CD */
		port_num = PORT_NUM(sdioh_config.sdioh_cd_pin);
		GPIO_INTConfig(sdioh_config.sdioh_cd_pin, DISABLE);

		GPIO_InitStruct_CD.GPIO_Pin =  sdioh_config.sdioh_cd_pin;
		GPIO_InitStruct_CD.GPIO_Mode = GPIO_Mode_INT;
		GPIO_InitStruct_CD.GPIO_PuPd = GPIO_PuPd_UP;
		GPIO_InitStruct_CD.GPIO_ITTrigger = GPIO_INT_Trigger_BOTHEDGE;
		GPIO_InitStruct_CD.GPIO_ITDebounce = GPIO_INT_DEBOUNCE_ENABLE;
		GPIO_Init(&GPIO_InitStruct_CD);

		InterruptRegister((IRQ_FUN)GPIO_INTHandler, GPIO_IRQ[port_num], (u32)GPIO_PORTx[port_num], INT_PRI_MIDDLE);
		InterruptEn(GPIO_IRQ[port_num], INT_PRI_MIDDLE);

		GPIO_UserRegIrq(sdioh_config.sdioh_cd_pin, (void *)SD_CardDetectHdl, (void *)NULL);
		GPIO_INTConfig(sdioh_config.sdioh_cd_pin, ENABLE);
		RTK_LOGI(TAG, "SDH_CD --> P%c%d\n", 'A' + port_num, PIN_NUM(sdioh_config.sdioh_cd_pin));
	}

	if (sdioh_config.sdioh_wp_pin != _PNC) {			/* WP */
		Pinmux_Config((u8)sdioh_config.sdioh_wp_pin, PINMUX_FUNCTION_SDIOH);
		PAD_PullCtrl((u8)sdioh_config.sdioh_wp_pin, GPIO_PuPd_UP);
	}
}

/**
  * @brief  Check whether the SD host response is valid.
  * @param  resp_type Response type, which can be a value of @ref SDHOST_Card_Response_Type.
  * @param  cmd Command index whose response is to be checked.
  * @return Operation result:
  *           - 0: Response is valid.
  *           - Others: Response is invalid.
  */
static u32 CmdRespError(u8 resp_type, u8 cmd)
{
	u32 ret = HAL_OK;
	u16 err_status;
	u8 resp_byte0, resp_byte1, resp_byte3, resp_byte4, t_cmd = cmd;

	ret = SDIOH_CheckTxError(&err_status);
	if (ret != HAL_OK) {
		if (err_status & SDIOH_SD_CMD_RSP_TO_ERR) {
			return HAL_TIMEOUT;
		} else if (err_status & SDIOH_SD_TUNNING_PAT_COMP_ERR) {
			return HAL_ERR_HW;
		} else {
			return ret;
		}
	}

	/* For R1, R6, R7 */
	if ((resp_type == SDIOH_RESP_R1) || (resp_type == SDIOH_RESP_R6) || (resp_type == SDIOH_RESP_R7)) {
		if ((cmd == SD_CMD_WrMulBlk) || (cmd == SD_CMD_RdMulBlk)) {
			t_cmd = SD_CMD_StopXsmission;
		}

		resp_byte0 = SDIOH_GetResponse(SDIO_RESP0);
		resp_byte1 = SDIOH_GetResponse(SDIO_RESP1);
		resp_byte3 = SDIOH_GetResponse(SDIO_RESP3);
		resp_byte4 = SDIOH_GetResponse(SDIO_RESP4);

		if ((resp_byte0 & SDIOH_CMD_IDX_MASK) != t_cmd) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Command index error !!\r\n");
			return HAL_ERR_UNKNOWN;
		}

		if (cmd == SD_CMD_AppCmd) {
			if (!(resp_byte4 & SDIOH_R1_APP_CMD)) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "ACMD isn't expected !!\r\n");
				return HAL_ERR_UNKNOWN;
			}
		} else if ((cmd == SD_CMD_RdSingleBlk) || (cmd == SD_CMD_RdMulBlk)) {
			if ((resp_byte1 & SD_ADDRESS_ERROR) || (resp_byte1 & SD_BLOCK_LEN_ERROR)) {
				return HAL_ERR_UNKNOWN;
			}
		} else if ((cmd == SD_CMD_WrBlk) || (cmd == SD_CMD_WrMulBlk)) {
			if ((resp_byte1 & SD_ADDRESS_ERROR) || (resp_byte1 & SD_BLOCK_LEN_ERROR) || (resp_byte1 & SD_WP_VIOLATION)) {
				return HAL_ERR_UNKNOWN;
			}
		}
	}

	/* For R7 */
	if (resp_type == SDIOH_RESP_R7) {
		// check the echo-back of check pattern
		if (resp_byte4 != SDIOH_CMD8_CHK_PATN) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Check pattern error !!\r\n");
			return HAL_ERR_UNKNOWN;
		}
		// check the VHS
		if ((resp_byte3 & 0xF) != SDIOH_CMD8_VHS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Voltage accepted error !!\r\n");
			return HAL_ERR_UNKNOWN;
		}
	}

	return HAL_OK;
}

/**
  * @brief  Reset SD card.
  * @return Operation result:
  *           - 0: Reset SD card successfully.
  *           - Others: Fail to reset SD card.
  */
static u32 SD_ResetCard(void)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;

	/***** CMD0 *****/
	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_GoIdleSte;
	cmd_attr.rsp_type = SDIOH_NO_RESP;
	cmd_attr.rsp_crc_chk = DISABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	// check if any errors
	ret = CmdRespError(SDIOH_RESP_NONE, SD_CMD_GoIdleSte);
	if (ret != HAL_OK) {
		return ret;
	}

	return HAL_OK;
}

#if defined(SDIO) && (SDIO == SD)
/**
  * @brief  Check SD card voltage compatibility by sending CMD8 (SEND_IF_COND).
  * @param  voltage_mismatch Pointer to a variable indicating whether the SD card responded to CMD8.
  * @return HAL operation result:
  *           - HAL_OK: SD card responds to CMD8 successfully.
  *           - HAL_TIMEOUT: SD card does not respond to CMD8.
  */
static u32 SD_VoltageCheck(u8 *voltage_mismatch)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;

	/***** CMD8 *****/
	cmd_attr.arg = (SDIOH_CMD8_VHS << 8) | SDIOH_CMD8_CHK_PATN;
	cmd_attr.idx = SD_CMD_SendIfCond;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R7, SD_CMD_SendIfCond);
	if (ret == HAL_TIMEOUT) {
		*voltage_mismatch = 1;  /* for Ver1.x SD card*/
		RTK_LOGS(TAG, RTK_LOG_INFO, "Voltage mismatch. Please check if SD card is inserted correctly\n");
		ret = HAL_OK;

	} else if (ret == HAL_OK) {
		*voltage_mismatch = 0;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Voltage match\n");
	}

	return ret;
}
#endif

/**
  * @}
  */

/**
  * @brief  Force the card to stop transmission.
  * @return HAL operation result:
  *           - HAL_OK: Transmission is stopped successfully.
  *           - Others: Fail to stop transmission.
  */
u32 SD_StopTransfer(void)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;
	SDIOH_TypeDef *psdioh = SDIOH_BASE;

	/***** CMD12 *****/
	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_StopXsmission;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_StopXsmission);
	if (ret != HAL_OK) {
		return ret;
	}

	// stop the transfer & the transfer state machine returns to idle state
	psdioh->CARD_STOP = SDIOH_TARGET_MODULE_SD;

	return HAL_OK;
}

/** @addtogroup SDHOST_Exported_Functions
  * @{
  */

/**
  * @brief  Get the Operating Condition Register (OCR) value from the ACMD41 response.
  * @param  voltage_mismatch Indicates whether a voltage mismatch was detected during voltage checking.
  * @return HAL operation result:
  *           - HAL_OK: Get OCR successfully.
  *           - Others: Fail to get OCR.
  */
#if defined(SDIO) && (SDIO == SD)

static u32 SD_GetOCR(u8 voltage_mismatch)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;
	u32 retry = 100;

	while (retry--) {
		// Normal ACMD41 (CMD55)
		cmd_attr.arg = 0;
		cmd_attr.idx = SD_CMD_AppCmd;
		cmd_attr.rsp_type = SDIOH_RSP_6B;
		cmd_attr.rsp_crc_chk = ENABLE;
		cmd_attr.data_present = SDIOH_NO_DATA;
		ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
		if (ret != HAL_OK) {
			return ret;
		}

		ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_AppCmd);
		if (ret != HAL_OK) {
			break;
		}

		// Normal ACMD41 (CMD41)
#ifdef SDIOH_SUPPORT_SD30
		if (voltage_mismatch)
			cmd_attr.arg = (SD_SUPPORT_SDSC_ONLY << 30) | (SD_MAX_PERFORM << 28) | (SD_USE_CUR_VOL << 24) |
						   SDIOH_OCR_VDD_WIN;  // 3.3V
		else
			cmd_attr.arg = (SD_SUPPORT_SDHC_SDXC << 30) | (SD_MAX_PERFORM << 28) | (SD_SWITCH_18V << 24) |
						   SDIOH_OCR_VDD_WIN;  // 1.8V
#else
		if (voltage_mismatch) {
			cmd_attr.arg = (SD_SUPPORT_SDSC_ONLY << 30) | SDIOH_OCR_VDD_WIN;
		} else {
			cmd_attr.arg = (SD_SUPPORT_SDHC_SDXC << 30) | SDIOH_OCR_VDD_WIN;
		}
#endif

		cmd_attr.idx = SD_CMD_SdSendOpCond;
		cmd_attr.rsp_type = SDIOH_RSP_6B;
		cmd_attr.rsp_crc_chk = DISABLE;
		cmd_attr.data_present = SDIOH_NO_DATA;
		ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
		if (ret != HAL_OK) {
			return ret;
		}

		ret = CmdRespError(SDIOH_RESP_R3, SD_CMD_SdSendOpCond);
		if (ret != HAL_OK) {
			return ret;
		}

		// check if initialization is complete, Card power up status bit, OCR bit31
		if (SDIOH_GetResponse(SDIO_RESP1) & BIT7) {
			break;
		}

		DelayUs(10000);
	}

	if (ret != HAL_OK) {
		return ret;
	}
	if (!retry) {
		return HAL_TIMEOUT;
	}

	// check CCS(Card Capacity Status) bit, OCR bit30
	if (SDIOH_GetResponse(SDIO_RESP1) & BIT6) {
		card_info.is_sdhc_sdxc = 1;
		RTK_LOGS(TAG, RTK_LOG_INFO, "This is a SDHC/SDXC card...\r\n");

#ifdef SDIOH_SUPPORT_SD30
		// check S18A(Switching to 1.8V Accepted) bit, OCR bit24
		if (SDIOH_GetResponse(SDIO_RESP1) & BIT0) {
			ret = SD_VoltageSwitch();
			if (ret != HAL_OK) {
				return ret;
			}
		} else {
			card_info.sig_level = SDIOH_SIG_VOL_33;
			card_info.bus_spd = SD_SPEED_DS;
			RTK_LOGS(TAG, RTK_LOG_INFO, "Keep 3.3V...\r\n");
		}
#else
		card_info.sig_level = SDIOH_SIG_VOL_33;
		card_info.bus_spd = SD_SPEED_DS;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Keep 3.3V...\r\n");
#endif
	} else {
		card_info.is_sdhc_sdxc = 0;
		card_info.sig_level = SDIOH_SIG_VOL_33;
		card_info.bus_spd = SD_SPEED_DS;
		RTK_LOGS(TAG, RTK_LOG_INFO, "This is a SDSC card...\r\n");
	}

	return HAL_OK;
}

#else

static u32 SD_GetOCR(u8 voltage_mismatch)
{
	(void)voltage_mismatch;

	u32 ret, cnt = 1000;
	SDIOH_CmdTypeDef cmd_attr;
	u8 resp_byte1;

	card_info.is_sdhc_sdxc = 1;

	resp_byte1 = SDIOH_GetResponse(SDIO_RESP1);

	do {
		cmd_attr.arg = 0x40FF8080;
		cmd_attr.idx = EMMC_CMD_SendOpCond;
		cmd_attr.rsp_type = SDIOH_RSP_6B;
		cmd_attr.rsp_crc_chk = DISABLE;
		cmd_attr.data_present = SDIOH_DATA_EXIST;
		ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);

		if (ret != HAL_OK) {
			return ret;
		}

		ret = CmdRespError(SDIOH_RESP_R3, EMMC_CMD_SendOpCond);
		if (ret != HAL_OK) {
			return ret;
		}

		resp_byte1 = SDIOH_GetResponse(SDIO_RESP1);

		DelayMs(1);

		if (resp_byte1 & BIT7) {
			return HAL_OK;
		}
	} while (cnt--);

	return HAL_ERR_UNKNOWN;

}

#endif
/**
  * @brief  Send CMD2 to request all connected cards to transmit their Card Identification (CID) register on the CMD line.
  * @return HAL operation result:
  *           - HAL_OK: Get CID successfully.
  *           - Others: Fail to get CID.
  */
static u32 SD_GetCID(void)
{
	u32 ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;
	u8 *pbuf = card_info.dma_buf;

	/***** CMD2 *****/
	_memset((void *)(pbuf), 0, SDIOH_C6R2_BUF_LEN);
	DCache_CleanInvalidate((u32)pbuf, SDIOH_C6R2_BUF_LEN);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)(pbuf)) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_R2;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_AllSendCid;
	cmd_attr.rsp_type = SDIOH_RSP_17B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_XFER_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		return ret;
	}

	DCache_Invalidate((u32)pbuf, SDIOH_C6R2_BUF_LEN);

	ret = CmdRespError(SDIOH_RESP_R2, SD_CMD_AllSendCid);
	if (ret != HAL_OK) {
		return ret;
	}
#if defined(SDIO) && (SDIO == EMMC)
	RTK_LOGS(TAG, RTK_LOG_INFO, "Manufacturer ID:%d\r\n", pbuf[1]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "OEM/Application ID:%x\r\n", pbuf[3]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Product name:%x%x%x%x%x%x\r\n", pbuf[4], pbuf[5], pbuf[6], pbuf[7], pbuf[8],
			 pbuf[9]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Product serial number:%02x%02x%02x%02x\r\n", pbuf[11], pbuf[12], pbuf[13],
			 pbuf[14]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Manufacturing date:%u/%u\r\n", 2013 + (pbuf[15] & 0xf), pbuf[15] >> 4);
#else
	RTK_LOGS(TAG, RTK_LOG_INFO, "Manufacturer ID:%u\r\n", pbuf[1]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "OEM/Application ID:%c%c\r\n", pbuf[2], pbuf[3]);
	//RTK_LOGS(TAG, RTK_LOG_INFO, "Product name:%c%c%c%c%c\r\n", pbuf[4], pbuf[5], pbuf[6], pbuf[7], pbuf[8]);
	//RTK_LOGS(TAG, RTK_LOG_INFO, "Product serial number:%02X%02X%02X%02X\r\n", pbuf[10], pbuf[11], pbuf[12], pbuf[13]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Manufacturing date:%u/%u\r\n", 2000 + (((pbuf[14] & 0xF) << 4) | (pbuf[15] >> 4)),
			 pbuf[15] & 0xF);
#endif
	return HAL_OK;
}

/**
  * @brief  Ask the card to publish a new Relative Card Address (RCA).
  * @return HAL operation result:
  *           - HAL_OK: Get RCA successfully.
  *           - Others: Fail to get RCA.
  */
static u32 SD_GetRCA(void)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;

	/***** CMD3 *****/
	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_SendRelAddr;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R6, SD_CMD_SendRelAddr);
	if (ret != HAL_OK) {
		return ret;
	}

	// get RCA
	card_info.rca = (SDIOH_GetResponse(SDIO_RESP1) << 8) | (SDIOH_GetResponse(SDIO_RESP2));
	RTK_LOGS(TAG, RTK_LOG_INFO, "RCA = %04x\r\n", card_info.rca);

	return HAL_OK;
}

/**
  * @brief  Ask the addressed card to send its Card-Specific Data (CSD) register on the CMD line.
  * @return HAL operation result:
  *           - HAL_OK: Get CSD successfully.
  *           - Others: Fail to get CSD.
  */
static u32 SD_GetCSD(void)
{
	u32 ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;
	u8 *pbuf = card_info.dma_buf;
#if defined(SDIO) && (SDIO == SD)
	u32 c_size, n;
#endif

	/***** CMD9 *****/
	_memset((void *)(pbuf), 0, SDIOH_C6R2_BUF_LEN);
	DCache_CleanInvalidate((u32)pbuf, SDIOH_C6R2_BUF_LEN);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)(pbuf)) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_R2;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = (card_info.rca) << 16;
	cmd_attr.idx = SD_CMD_SendCsd;
	cmd_attr.rsp_type = SDIOH_RSP_17B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_XFER_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		return ret;
	}

	DCache_Invalidate((u32)pbuf, SDIOH_C6R2_BUF_LEN);

	ret = CmdRespError(SDIOH_RESP_R2, SD_CMD_SendCsd);
	if (ret != HAL_OK) {
		return ret;
	}

	_memcpy(card_info.csd, pbuf + 1, SDIOH_CSD_LEN);

#if defined(SDIO) && (SDIO == SD)
	if (card_info.csd[0] >> 6) {
		c_size = (((card_info.csd[7] & 0x3F) << 16) | (card_info.csd[8] << 8) | (card_info.csd[9])) + 1;
		card_info.capaticy = c_size << 9;  //KB

		RTK_LOGS(TAG, RTK_LOG_INFO, "CSD Version:2.0\r\n");
		RTK_LOGS(TAG, RTK_LOG_INFO, "User data area capacity: %u GB\r\n", card_info.capaticy / 1024 / 1024);

	} else {
		c_size = (((card_info.csd[6] & 0x3) << 10) | (card_info.csd[7] << 2) | (card_info.csd[8] >> 6)) + 1;
		n = ((((card_info.csd[9] & 0x3) << 1) | (card_info.csd[10] >> 7)) + 2) + (card_info.csd[5] & 0xF);

		card_info.capaticy = (u32)(c_size << (n - 10));  //KB

		RTK_LOGS(TAG, RTK_LOG_INFO, "CSD Version:1.0\r\n");
		RTK_LOGS(TAG, RTK_LOG_INFO, "User data area capacity: %u MB\r\n", card_info.capaticy / 1024);
	}
#endif

	card_info.read_bl_len = 1 << (card_info.csd[5] & 0xF);
	card_info.write_bl_len = 1 << (((card_info.csd[12] & 0x3) << 2) | (card_info.csd[13] >> 6));

	RTK_LOGS(TAG, RTK_LOG_INFO, "Max. read data block length: %u Bytes\r\n", card_info.read_bl_len);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Max. write data block length: %u Bytes\r\n", card_info.write_bl_len);

	return HAL_OK;
}

/**
  * @brief  Select or deselect the SD card.
  * @param  select Set to TRUE to select the card, FALSE to deselect it.
  * @return HAL operation result:
  *           - HAL_OK: Select or deselect the SD card successfully.
  *           - Others: Failed to select or deselect the card.
  */
static u32 SD_SelectDeselect(u8 select)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;

	/***** CMD7 *****/
	if (select == TRUE) {
		cmd_attr.arg = (card_info.rca) << 16;
		cmd_attr.idx = SD_CMD_SelDeselCard;
		cmd_attr.rsp_type = SDIOH_RSP_6B;
		cmd_attr.rsp_crc_chk = ENABLE;
		cmd_attr.data_present = SDIOH_NO_DATA;
		ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
		if (ret != HAL_OK) {
			return ret;
		}

		ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SelDeselCard);
		if (ret != HAL_OK) {
			return ret;
		}
	} else {
		// address 0 deselects all
		cmd_attr.arg = 0;
		cmd_attr.idx = SD_CMD_SelDeselCard;
		cmd_attr.rsp_type = SDIOH_NO_RESP;
		cmd_attr.rsp_crc_chk = DISABLE;
		cmd_attr.data_present = SDIOH_NO_DATA;
		ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
		if (ret != HAL_OK) {
			return ret;
		}

		// check if any errors
		ret = CmdRespError(SDIOH_RESP_NONE, SD_CMD_SelDeselCard);
		if (ret != HAL_OK) {
			return ret;
		}
	}

	return HAL_OK;
}

/**
  * @brief  Set the bus width of the SD card.
  * @param  bus_width Bus width to set, which can be one of the values of @ref SDHOST_Bus_Width.
  * @return HAL operation result:
  *           - HAL_OK: Set bus width successfully.
  *           - Others: Fail to set bus width.
  */
static u32 SD_SetBusWidth(u8 bus_width)
{
	u32 ret, wid_arg_4bit, wid_arg_1bit;
	SDIOH_CmdTypeDef cmd_attr;

	if (bus_width > SDIOH_BUS_WIDTH_4BIT) {
		return HAL_ERR_PARA;
	}

	if (SDIOH_GetBusWidth() == bus_width) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Current SD bus width is already the specified setting...\r\n");
		return HAL_OK;
	}

#if defined(SDIO) && (SDIO == SD)
	/***** ACMD6 (CMD55) *****/
	cmd_attr.arg = (card_info.rca) << 16;
	cmd_attr.idx = SD_CMD_AppCmd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_AppCmd);
	if (ret != HAL_OK) {
		return ret;
	}
	wid_arg_4bit = 0x2;
	wid_arg_1bit = 0x0;
#else
	wid_arg_4bit = 0x03B70100;   //EXT_CSD register B7 byte: 01, 4bit mode; 00, 1bit mode
	wid_arg_1bit = 0x03B70000;
#endif
	/***** ACMD6 (CMD6) *****/
	if (bus_width == SDIOH_BUS_WIDTH_4BIT) {
		cmd_attr.arg = wid_arg_4bit;  // 4-bit bus
	} else {
		cmd_attr.arg = wid_arg_1bit;  // 1-bit bus
	}
	cmd_attr.idx = SD_CMD_SetBusWidth;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SetBusWidth);
	if (ret != HAL_OK) {
		return ret;
	}

	// Host also selects the specified mode
	SDIOH_SetBusWidth(bus_width);

	return HAL_OK;
}

#if defined(SDIO) && (SDIO == SD)
/**
  * @brief  Get the SD Configuration Register (SCR).
  * @return HAL operation result:
  *           - HAL_OK: Get SCR successfully.
  *           - Others: Fail to get SCR.
  */
static u32 SD_GetSCR(void)
{
	u32 ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;
	u8 *pbuf = card_info.dma_buf;

	/***** ACMD51 (CMD55) *****/
	cmd_attr.arg = (card_info.rca) << 16;
	cmd_attr.idx = SD_CMD_AppCmd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_AppCmd);
	if (ret != HAL_OK) {
		return ret;
	}

	/***** ACMD51 (CMD51) *****/
	_memset((void *)(pbuf), 0, SDIOH_C6R2_BUF_LEN);
	DCache_CleanInvalidate((u32)pbuf, SDIOH_C6R2_BUF_LEN);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)(pbuf)) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_64B;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_SendScr;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_XFER_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		ret = SD_StopTransfer();
		if (ret != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s Stop transmission error !!\r\n", __FUNCTION__);
		}

		return HAL_ERR_UNKNOWN;
	}

	DCache_Invalidate((u32)pbuf, SDIOH_C6R2_BUF_LEN);

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SendScr);
	if (ret != HAL_OK) {
		return ret;
	}

	switch (pbuf[0] & 0xF) {
	case 2:
		if (pbuf[2] >> 7) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "SD specification version: 3.0X\r\n");
			card_info.sd_spec_ver = SD_SPEC_V300;
		} else {
			RTK_LOGS(TAG, RTK_LOG_INFO, "SD specification version: 2.00\r\n");
			card_info.sd_spec_ver = SD_SPEC_V200;
		}
		break;
	case 1:
		RTK_LOGS(TAG, RTK_LOG_INFO, "SD specification version: 1.10\r\n");
		card_info.sd_spec_ver = SD_SPEC_V110;
		break;
	case 0:
		RTK_LOGS(TAG, RTK_LOG_INFO, "SD specification version: 1.01\r\n");
		card_info.sd_spec_ver = SD_SPEC_V101;
		break;
	default:
		RTK_LOGS(TAG, RTK_LOG_WARN, "SD specification version: Unknown\r\n");
		card_info.sd_spec_ver = 0xFF;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Data status after erase: %d\r\n", pbuf[1] >> 7);

	return HAL_OK;
}

/**
  * @brief  Check (Mode 0) or switch (Mode 1) a card function using CMD6.
  * @param  mode Operation mode, which can be a value of @ref SD_CMD6_OpMode.
  * @param  speed Access mode speed, which can be a value of @ref SD_Access_Mode.
  * @param  buf_32align Pointer to a buffer to store the switch function status, which should be 32-byte aligned.
  * @return HAL operation result:
  *           - HAL_OK: Check/Set function successfully.
  *           - Others: Failed to check or switch the function.
  */
static u32 SD_SwitchFunction(u8 mode, u8 speed, u8 *buf_32align)
{
	u32 ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;

	assert_param((buf_32align != NULL) && IS_CACHE_LINE_ALIGNED_ADDR((u32)buf_32align));

	/***** CMD6 *****/
	_memset((void *)buf_32align, 0, SDIOH_C6R2_BUF_LEN);
	DCache_CleanInvalidate((u32)buf_32align, SDIOH_C6R2_BUF_LEN);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)buf_32align) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_64B;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = (mode << 31) | (0xF << 20) | (0xF << 16) | (0xF << 12) | (0xF << 8) | (0xF << 4) | speed;
	cmd_attr.idx = SD_CMD_SwitchFunc;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_XFER_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		ret = SD_StopTransfer();
		if (ret != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s Stop transmission error !!\r\n", __FUNCTION__);
		}

		return HAL_ERR_UNKNOWN;
	}

	DCache_Invalidate((u32)buf_32align, SDIOH_C6R2_BUF_LEN);

	// check if any errors
	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SwitchFunc);
	if (ret != HAL_OK) {
		return ret;
	}

	return HAL_OK;
}
#endif

/**
  * @brief  SD Host interrupt handler.
  * @param  param Interrupt callback parameter, this parameter is not used.
  * @return 0.
  */
static u32 SD_IRQHandler(void *param)
{
	u32 tmp;
	u8 give_sema = FALSE;
	UNUSED(param);

	__DSB();

	tmp = SDIOH_GetISR();
	if (tmp) {
		SDIOH_INTClearPendingBit(tmp);
		if (tmp & SDIOH_DMA_CTL_INT_EN) {
			give_sema = TRUE;
		}
	}

	if (TRUE == give_sema) {
		if (sd_sema_give_isr_fn != NULL) {
			sd_sema_give_isr_fn(SD_SEMA_MAX_DELAY);
		}
	}

	return 0;
}

/**
  * @brief  Read the extended CSD register from the eMMC card.
  * @param  pbuf Pointer to a buffer to store the EXT_CSD data (must be cache-line aligned).
  * @return SD operation result:
  *           - SD_OK: Success.
  *           - Others: Failure.
  */
SD_RESULT SD_GetEXTCSD(u8 *pbuf)
{
	u32 ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;
	assert_param((pbuf != NULL) && IS_CACHE_LINE_ALIGNED_ADDR((u32)pbuf));

	/***** CMD8 *****/
	DCache_CleanInvalidate((u32)pbuf, SD_BLOCK_SIZE);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)(pbuf)) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_NORMAL;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = 0;
	cmd_attr.idx = EMMC_CMD_SendExtCsd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Send CMD8 error !!\r\n");
		return (SD_RESULT)ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_READ_TIMEOUT);

	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		ret = SD_StopTransfer();
		if (ret != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s Stop transmission error !!\r\n", __FUNCTION__);
		}

		return (SD_RESULT)HAL_ERR_UNKNOWN;
	}

	DCache_Invalidate((u32)pbuf, SD_BLOCK_SIZE);

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SendIfCond);

	return (SD_RESULT)ret;
}

/**
  * @brief  Read one block from the SD card.
  * @param  readbuff Buffer to store the read data (must be 32-byte aligned).
  * @param  BlockIdx Index of the starting block to read.
  * @return HAL operation result:
  *             - HAL_OK: Read data successfully.
  *             - Others: Fail to read data.
  */
u32 SD_ReadBlock(uint8_t *readbuff, uint32_t BlockIdx)
{
	u32 ret, start;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;

	assert_param((readbuff != NULL) && IS_CACHE_LINE_ALIGNED_ADDR((u32)readbuff));

	if (card_info.is_sdhc_sdxc) {
		start = (u32)BlockIdx;
	} else {
		start = (u32)(BlockIdx * SD_BLOCK_SIZE);
	}

	/***** CMD17 *****/
	DCache_CleanInvalidate((u32)readbuff, SD_BLOCK_SIZE);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)readbuff) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_NORMAL;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = start;
	cmd_attr.idx = SD_CMD_RdSingleBlk;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Send CMD17 error !!\r\n");
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_READ_TIMEOUT);

	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		ret = SD_StopTransfer();
		if (ret != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s Stop transmission error !!\r\n", __FUNCTION__);
		}

		return HAL_ERR_UNKNOWN;
	}

	DCache_Invalidate((u32)readbuff, SD_BLOCK_SIZE);

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_RdSingleBlk);

	return ret;
}

/**
  * @brief  Read multiple blocks from the SD card.
  * @param  readbuff The buffer to read data blocks (must be 32-byte aligned).
  * @param  BlockIdx The index of the starting block to read.
  * @param  NumberOfBlocks The number of blocks to be read.
  * @return HAL operation result:
  *             - HAL_OK: Read data successfully.
  *             - Others: Fail to read data.
  */
u32 SD_ReadMultiBlocks(uint8_t *readbuff, uint32_t BlockIdx, uint32_t NumberOfBlocks)
{
	u32 ret, start;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;

	assert_param(NumberOfBlocks > 1);
	assert_param((readbuff != NULL) && IS_CACHE_LINE_ALIGNED_ADDR((u32)readbuff));

	if (card_info.is_sdhc_sdxc) {
		start = (u32)BlockIdx;
	} else {
		start = (u32)(BlockIdx * SD_BLOCK_SIZE);
	}

	/***** CMD18 *****/
	DCache_CleanInvalidate((u32)readbuff, NumberOfBlocks * SD_BLOCK_SIZE);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)readbuff) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = NumberOfBlocks;
	dma_cfg.type = SDIOH_DMA_NORMAL;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = start;
	cmd_attr.idx = SD_CMD_RdMulBlk;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_READ_TIMEOUT * NumberOfBlocks);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		return ret;
	}

	DCache_Invalidate((u32)readbuff, NumberOfBlocks * SD_BLOCK_SIZE);

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_RdMulBlk);

	return ret;

}

/**
  * @brief  Write one block to the SD card.
  * @param  writebuff Buffer containing the data to write (must be 32-byte aligned).
  * @param  BlockIdx The index of the starting block to write.
  * @return HAL operation result:
  *             - HAL_OK: Write data successfully.
  *             - Others: Fail to write data.
  */
u32 SD_WriteBlock(uint8_t *writebuff, uint32_t BlockIdx)
{
	u32 ret, start;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;
	assert_param((writebuff != NULL) && ((u32)writebuff % SDIOH_DMA_ALIGN_SZ == 0));

	if (card_info.is_sdhc_sdxc) {
		start = (u32)BlockIdx;
	} else {
		start = (u32)(BlockIdx * SD_BLOCK_SIZE);
	}

	/***** CMD24 *****/
	DCache_CleanInvalidate((u32)writebuff, SD_BLOCK_SIZE);

	dma_cfg.op = SDIOH_DMA_WRITE;
	dma_cfg.start_addr = ((u32)writebuff) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_NORMAL;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = start;
	cmd_attr.idx = SD_CMD_WrBlk;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_WRITE_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		ret = SD_StopTransfer();
		if (ret != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s Stop transmission error !!\r\n", __FUNCTION__);
		}

		return HAL_ERR_UNKNOWN;
	}

	// check if any errors
	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_WrBlk);

	return ret;

}

/**
  * @brief  Write multiple blocks to the SD card.
  * @param  writebuff The buffer to write data blocks (must be 32-byte aligned).
  * @param  BlockIdx The index of the starting block to write.
  * @param  NumberOfBlocks The number of blocks to write.
  * @return HAL operation result:
  *             - HAL_OK: Write data successfully.
  *             - Others: Fail to write data.
  */
u32 SD_WriteMultiBlocks(uint8_t *writebuff, uint32_t BlockIdx, uint32_t NumberOfBlocks)
{
	u32 start, ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;

	assert_param(NumberOfBlocks > 1);
	assert_param((writebuff != NULL) && ((u32)writebuff % SDIOH_DMA_ALIGN_SZ == 0));

	if (card_info.is_sdhc_sdxc) {
		start = (u32)BlockIdx;
	} else {
		start = (u32)(BlockIdx * SD_BLOCK_SIZE);
	}

#if defined(SDIO) && (SDIO == SD)
	/***** ACMD23 (CMD55) *****/
	cmd_attr.arg = (card_info.rca) << 16;
	cmd_attr.idx = SD_CMD_AppCmd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_AppCmd);
	if (ret != HAL_OK) {
		return ret;
	}

	/***** ACMD23 (CMD23) *****/
	cmd_attr.arg = NumberOfBlocks;
	cmd_attr.idx = SD_CMD_SetWrBlkEraseCnt;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SetWrBlkEraseCnt);
	if (ret != HAL_OK) {
		return ret;
	}
#endif
	DCache_CleanInvalidate((u32)writebuff, NumberOfBlocks * SD_BLOCK_SIZE);

	/***** CMD25 *****/
	dma_cfg.op = SDIOH_DMA_WRITE;
	dma_cfg.start_addr = ((u32)writebuff) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = NumberOfBlocks;
	dma_cfg.type = SDIOH_DMA_NORMAL;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = start;
	cmd_attr.idx = SD_CMD_WrMulBlk;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_WRITE_TIMEOUT * NumberOfBlocks);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_WrMulBlk);

	return ret;

}

/**
  * @brief  Erase data in the SD card.
  * @param  StartBlock The start block to erase.
  * @param  EndBlock The end block to erase.
  * @return HAL operation result:
  *             - HAL_OK: Erase data successfully.
  *             - Others: Failed to erase data.
  */
u32 SD_Erase(uint32_t StartBlock, uint32_t EndBlock)
{
	SDIOH_CmdTypeDef cmd_attr;
	u32 start, end, ret, blk_cnt, start_cmd, end_cmd;

#if defined(SDIO) && (SDIO == EMMC)
	start_cmd = EMMC_CMD_EraseAddrSt;
	end_cmd = EMMC_CMD_EraseAddrEd;
#else
	start_cmd = SD_CMD_EraseBlkSt;
	end_cmd = SD_CMD_EraseBlkEd;
#endif

	assert_param(StartBlock <= EndBlock);

	if (card_info.is_sdhc_sdxc) {
		start = (u32)StartBlock;
		end = (u32)EndBlock;
	} else {
		start = (u32)(StartBlock * SD_BLOCK_SIZE);
		end = (u32)(EndBlock * SD_BLOCK_SIZE);
	}

	blk_cnt = EndBlock - StartBlock + 1;

	/***** CMD32 *****/
	cmd_attr.arg = start;
	cmd_attr.idx = start_cmd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Send CMD32 error !!\r\n");
	}

	ret = CmdRespError(SDIOH_RESP_R1, start_cmd);
	if (ret != HAL_OK) {
		return ret;
	}

	/***** CMD33 *****/
	cmd_attr.arg = end;
	cmd_attr.idx = end_cmd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Send CMD33 error !!\r\n");
	}

	ret = CmdRespError(SDIOH_RESP_R1, end_cmd);
	if (ret != HAL_OK) {
		return ret;
	}

	/***** CMD38 *****/
	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_Erase;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_ERASE_TIMEOUT * blk_cnt);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Send CMD38 error !!\r\n");
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_Erase);
	return ret;
}

/**
  * @}
  */

/**
  * @brief  Get the current state of the SD card.
  * @return Current state of the SD card, which is one of the @ref SD_Card_State_Types.
  */
u8 SD_GetCardStatus(void)
{
	u32 ret;
	u8 state;
	SDIOH_CmdTypeDef cmd_attr;

	/***** CMD13 *****/
	cmd_attr.arg = (card_info.rca) << 16;
	cmd_attr.idx = SD_CMD_SendSts;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return SD_CARD_ERROR;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SendSts);
	if (ret != HAL_OK) {
		return SD_CARD_ERROR;
	}

	// get card's current state
	state = (SDIOH_GetResponse(SDIO_RESP3) >> 1) & 0xF;
	RTK_LOGS(TAG, RTK_LOG_INFO, "card_curr_ste = %d\r\n", state);

	return state;
}

/** @addtogroup SDHOST_Exported_Functions
  * @{
  */

/**
  * @brief  Get the SD Status register (512-bit) from the card via ACMD13.
  * @param  buf_32align Buffer to store the SD Status data (must be 32-byte aligned).
  * @return HAL operation result:
  *             - HAL_OK: Get SD status successfully.
  *             - Others: Fail to get SD status.
  */
u32 SD_GetSDStatus(u8 *buf_32align)
{
	u32 ret;
	SDIOH_DmaCtl dma_cfg;
	SDIOH_CmdTypeDef cmd_attr;

	assert_param((buf_32align != NULL) && IS_CACHE_LINE_ALIGNED_ADDR((u32)buf_32align));

	/***** ACMD13 (CMD55) *****/
	cmd_attr.arg = (card_info.rca) << 16;
	cmd_attr.idx = SD_CMD_AppCmd;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_AppCmd);
	if (ret != HAL_OK) {
		return ret;
	}

	/***** ACMD13 (CMD13) *****/
	_memset((void *)buf_32align, 0, SDIOH_C6R2_BUF_LEN);
	DCache_CleanInvalidate((u32)buf_32align, SDIOH_C6R2_BUF_LEN);

	dma_cfg.op = SDIOH_DMA_READ;
	dma_cfg.start_addr = ((u32)buf_32align) / SDIOH_DMA_ALIGN_SZ;
	dma_cfg.blk_cnt = 1;
	dma_cfg.type = SDIOH_DMA_64B;
	SDIOH_DMAConfig(&dma_cfg);

	SDIOH_PreDMATrans();

	cmd_attr.arg = 0;
	cmd_attr.idx = SD_CMD_SendSts;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_DATA_EXIST;
	ret = SDIOH_SendCommand(&cmd_attr, 0);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = SDIOH_WaitDMADone(SDIOH_XFER_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s WaitDMADone error !!\r\n", __FUNCTION__);
		ret = SD_StopTransfer();
		if (ret != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s Stop transmission error !!\r\n", __FUNCTION__);
		}

		return HAL_ERR_UNKNOWN;
	}

	DCache_Invalidate((u32)buf_32align, SDIOH_C6R2_BUF_LEN);

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SendSts);

	return ret;
}

/**
  * @brief Switch the SD bus speed.
  * @param  speed Bus speed mode: SD_SPEED_DS or SD_SPEED_HS.
  * @return HAL operation result:
  *             - HAL_OK: Switch speed successfully.
  *             - Others: Fail to switch speed.
  */
#if defined(SDIO) && (SDIO == SD)

u32 SD_SwitchBusSpeed(u8 speed)
{
	u32 ret;
	u8 support_spd;
	u8 *pbuf = card_info.dma_buf;

	assert_param(speed <= SD_SPEED_HS);

	if ((card_info.bus_spd) == speed) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Current SD bus speed is already the specified setting.\r\n");
		return HAL_OK;
	}

	/* Get spec version to check if card supports CMD6 which was added in version 1.10 */
	ret = SD_GetSCR();
	if (ret != HAL_OK) {
		return ret;
	}

	if ((card_info.sd_spec_ver) >= SD_SPEC_V110) {
		/* CMD6 (1): CHECK Group1 = target speed, query supported speed modes */
		ret = SD_SwitchFunction(SD_CMD6_CHECK_MODE, speed, pbuf);
		if (ret != HAL_OK) {
			return ret;
		}

		/* pbuf[13] reports all supported speed modes regardless of the Group1 arg above */
		support_spd = pbuf[13];
		if (support_spd & (1 << speed)) {
			/* CMD6 (2): SET Group1 = target speed, verify from response */
			ret = SD_SwitchFunction(SD_CMD6_SWITCH_MODE, speed, pbuf);

			if (ret != HAL_OK) {
				return ret;
			}

			if ((pbuf[16] & 0xF) == speed) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "SD card has been changed to target speed mode(%d).\n", speed);
				if (speed == SD_SPEED_DS) {
					SDIOH_SwitchSpeed(SDIOH_CLK_DIV4, SDIOH_SD20_MODE); // 25 MHz
					card_info.bus_spd = SD_SPEED_DS;
				} else if (speed == SD_SPEED_HS) {
					SDIOH_SwitchSpeed(SDIOH_CLK_DIV2, SDIOH_SD20_MODE); // 50 MHz
					card_info.bus_spd = SD_SPEED_HS;
				}
			} else {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "The switch request is canceled!!\n");
				return HAL_ERR_UNKNOWN;
			}
		} else {
			RTK_LOGS(TAG, RTK_LOG_WARN, "This card doesn't support the specified speed mode !!\r\n");
			return HAL_ERR_HW;
		}
	} else {
		RTK_LOGS(TAG, RTK_LOG_WARN, "This card doesn't support CMD6 and can't switch the bus speed !!\r\n");
		return HAL_ERR_HW;
	}
	return HAL_OK;
}

#else
u32 SD_SwitchBusSpeed(u8 speed)
{
	u32 ret;
	SDIOH_CmdTypeDef cmd_attr;

	if ((card_info.bus_spd) == speed) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Current SD bus speed is already the specified setting.\r\n");
		return HAL_OK;
	}

	/***** CMD6 (CMD6) *****/
	if (speed == SD_SPEED_HS) {
		cmd_attr.arg = 0x03B90100;    //EXT_CSD register B9 byte: 01, high speed mode;
	} else {
		cmd_attr.arg = 0x03B90000;
	}
	cmd_attr.idx = SD_CMD_SetBusWidth;
	cmd_attr.rsp_type = SDIOH_RSP_6B;
	cmd_attr.rsp_crc_chk = ENABLE;
	cmd_attr.data_present = SDIOH_NO_DATA;
	ret = SDIOH_SendCommand(&cmd_attr, SDIOH_CMD_CPLT_TIMEOUT);
	if (ret != HAL_OK) {
		return ret;
	}

	ret = CmdRespError(SDIOH_RESP_R1, SD_CMD_SetBusWidth);
	if (ret != HAL_OK) {
		return ret;
	}

	// Host also selects the specified mode
	if (speed == SD_SPEED_DS) {
		SDIOH_SwitchSpeed(SDIOH_CLK_DIV4, SDIOH_SD20_MODE); // 25 MHz
		card_info.bus_spd = SD_SPEED_DS;
	} else if (speed == SD_SPEED_HS) {
		SDIOH_SwitchSpeed(SDIOH_CLK_DIV2, SDIOH_SD20_MODE); // 50 MHz
		card_info.bus_spd = SD_SPEED_HS;
	}
	return HAL_OK;
}

#endif

/****************************** The following functions are for FATFS call **************************************/
/**
  * @brief  Get the current status of the SD card.
  * @return SD card status:
  *             - SD_OK: SD card is initialized.
  *             - SD_NODISK: SD card is removed.
  *             - SD_INSERT: SD card is inserted.
  *             - SD_INITERR: SD card initialization failed.
  *             - SD_PROTECTED: SD card is write-protected.
  *             - SD_ERROR: Some errors occur.
  */
SD_RESULT SD_Status(void)
{
	return card_info.sd_status;
}

/**
  * @brief Write blocks of data to the SD card.
  * @param  sector The start index of blocks to write to.
  * @param  data Pointer to data buffer. If the address of data buffer is 32-byte aligned,
  *        the write performance would be higher.
  * @param  count Number of blocks to write.
  * @return SD operation result:
  *             - SD_OK: Wrote blocks successfully.
  *             - SD_ERROR: Failed to write blocks.
  */
SD_RESULT SD_WriteBlocks(u32 sector, const u8 *data, u32 count)
{
	u8 res;
	u8 *ptr;
	u32 current_sector = sector;
	const u8 *current_data = data;
	u32 blk_remaining = count;
	u32 blk_to_write;

	if ((card_info.sd_status == SD_INITERR) || (card_info.sd_status == SD_ERROR) || (card_info.sd_status == SD_NODISK)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "SD card is removed !!\r\n");
		return card_info.sd_status;
	}

	if ((u32)data % SDIOH_DMA_ALIGN_SZ) { /* Not SDIOH_DMA_ALIGN_SZ aligned */
		ptr = rtos_mem_malloc(SD_MALLOC_BLK_CNT * SD_BLOCK_SIZE); // 4KByte
		if (ptr == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Allocate buffer error !!\r\n");
			return SD_ERROR;
		}

		while (blk_remaining > 0) {
			blk_to_write = blk_remaining > SD_MALLOC_BLK_CNT ? SD_MALLOC_BLK_CNT : blk_remaining;

			_memcpy(ptr, current_data, blk_to_write * SD_BLOCK_SIZE);
			if (blk_to_write > 1) {
				res = SD_WriteMultiBlocks(ptr, current_sector, blk_to_write);
			} else {
				res = SD_WriteBlock(ptr, current_sector);
			}
			if (res != HAL_OK) {
				break;
			}
			current_sector += blk_to_write;
			current_data += blk_to_write * SD_BLOCK_SIZE;
			blk_remaining -= blk_to_write;
		}

		rtos_mem_free(ptr);

	} else { /* SDIOH_DMA_ALIGN_SZ-byte aligned */

		if (count == 1) {
			res = SD_WriteBlock((uint8_t *)data, sector);
		} else {
			res = SD_WriteMultiBlocks((uint8_t *)data, sector, count);
		}
	}

	if (res == HAL_OK) {
		return SD_OK;
	}

	return SD_ERROR;
}

/**
  * @brief Read blocks of data from the SD card.
  * @param  sector The start index of blocks to read from.
  * @param  data Pointer to data buffer. If the address of data buffer is 32-byte aligned,
  *        the read performance would be higher.
  * @param  count Number of blocks to read.
  * @return SD operation result:
  *             - SD_OK: Read blocks successfully.
  *             - SD_ERROR: Failed to read blocks.
  */
SD_RESULT SD_ReadBlocks(u32 sector, u8 *data, u32 count)
{
	u8 res, i = 0;
	u8 *ptr;

	if ((card_info.sd_status == SD_INITERR) || (card_info.sd_status == SD_ERROR) || (card_info.sd_status == SD_NODISK)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "SD card is removed !!\r\n");
		return card_info.sd_status;
	}

	if ((u32)data % CACHE_LINE_SIZE) { /* Not CACHE_LINE_SIZE aligned */
		ptr = rtos_mem_malloc(SD_BLOCK_SIZE);
		if (ptr == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Allocate buffer error !!\r\n");
			return SD_ERROR;
		}

		do {
			if ((card_info.sd_status == SD_INITERR) || (card_info.sd_status == SD_ERROR) || (card_info.sd_status == SD_NODISK)) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "SD card is removed !!\r\n");
				rtos_mem_free(ptr);
				return card_info.sd_status;
			}

			res = SD_ReadBlock(ptr, sector + i);
			if (res != HAL_OK) {
				break;
			}

			_memcpy(data + i * SD_BLOCK_SIZE, ptr, SD_BLOCK_SIZE);

		} while (++i < count);

		rtos_mem_free(ptr);

	} else { /*32-byte aligned */

		if (count == 1) {
			res = SD_ReadBlock(data, sector);
		} else {
			res = SD_ReadMultiBlocks(data, sector, count);
		}
	}

	if (res == HAL_OK) {
		return SD_OK;
	}

	return SD_ERROR;
}

/**
  * @brief Get the capacity of the SD card.
  * @param  sector_count Pointer to a variable that will receive the card capacity in sectors (512-byte blocks).
  * @return SD operation result:
  *             - SD_OK: Capacity retrieved successfully.
  *             - SD_ERROR: Failed to get capacity.
  */
SD_RESULT SD_GetCapacity(u32 *sector_count)
{
	if ((card_info.sd_status == SD_INITERR) || (card_info.sd_status == SD_ERROR) || (card_info.sd_status == SD_NODISK)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "SD card is removed !!\r\n");
		return card_info.sd_status;
	}

	if (card_info.capaticy == 0) {
#if defined(SDIO) && (SDIO == EMMC)
		u8 *EXT_CSD = rtos_mem_malloc(512);
		SD_GetEXTCSD(EXT_CSD);
		card_info.capaticy = (EXT_CSD[215] << 24 | EXT_CSD[214] << 16 | EXT_CSD[213] << 8 | EXT_CSD[212]) / 2;

		rtos_mem_free(EXT_CSD);
#else
		SD_GetCSD();
#endif
	}

	*sector_count = card_info.capaticy * (1024 / SD_BLOCK_SIZE); //capacity in block counts

	if (*sector_count) {
		return SD_OK;
	}
	return SD_ERROR;
}

/**
  * @brief Initialize the connected device.
  */
void SD_CardInit(void)
{
	u32 ret;
	u8 voltage_mismatch = 0;

	do {
		/* Card Identification */
		ret = SD_ResetCard();
		if (ret != HAL_OK) {
			break;
		}

#if defined(SDIO) && (SDIO == SD)
		ret = SD_VoltageCheck(&voltage_mismatch);
		if (ret != HAL_OK) {
			break;
		}
#endif
		ret = SD_GetOCR(voltage_mismatch);
		if (ret != HAL_OK) {
			break;
		}

		ret = SD_GetCID();
		if (ret != HAL_OK) {
			break;
		}

		ret = SD_GetRCA();
		if (ret != HAL_OK) {
			break;
		}

		/* switch to non-initial mode */
		ret = SDIOH_InitialModeCmd(DISABLE, card_info.sig_level);
		if (ret != HAL_OK) {
			break;
		} else {
			if (card_info.sig_level == SDIOH_SIG_VOL_18) {
				card_info.bus_spd = SD_SPEED_SDR12;
			} else {
				card_info.bus_spd = SD_SPEED_DS;
			}
		}

		ret = SD_GetCSD();
		if (ret != HAL_OK) {
			break;
		}

		ret = SD_SelectDeselect(TRUE);
		if (ret != HAL_OK) {
			break;
		}

		if (sdioh_config.sdioh_bus_width == SDIOH_BUS_WIDTH_4BIT) {
			ret = SD_SetBusWidth(SDIOH_BUS_WIDTH_4BIT);
			if (ret != HAL_OK) {
				break;
			}
		}

		if (sdioh_config.sdioh_bus_speed == SD_SPEED_HS) {
			ret = SD_SwitchBusSpeed(SD_SPEED_HS);
			if (ret != HAL_OK) {
				break;
			}
		}
	} while (0);

	if (ret == HAL_OK) {
		card_info.sd_status = SD_OK;
		RTK_LOGS(TAG, RTK_LOG_INFO, "SD card is initialized\r\n");
	} else {
		card_info.sd_status = SD_INITERR;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Init FAIL, ret: %u\n", ret);
	}
}

/**
  * @brief  Initialize the SD host controller and connected device.
  * @return SD operation result:
  *           - SD_OK: Success.
  *           - Others: Failure.
  */
SD_RESULT SD_Init(void)
{
	SDIOH_TypeDef *psdioh = SDIOH_BASE;
	u8 retries = 3;
	u32 busy = HAL_BUSY;

	_memset(&card_info, 0, sizeof(SD_CardInfo));
	card_info.sd_status = SD_NODISK;

	/* Configure pinmux */
	SDIOH_Pinmux();

	/* Initialize SD host */
	SDIOH_Init(sdioh_config.sdioh_bus_width);

	if (SDIOH_Busy() != HAL_OK) {
		/* state machines still busy: reset and retry up to 3 times */
		while (retries-- != 0) {
			psdioh->CARD_STOP = SDIOH_TARGET_MODULE_SD;
			busy = SDIOH_Busy();
			if (busy == HAL_OK) {
				break;
			}
		}
		if (busy != HAL_OK) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "SD host init: inhibit not cleared\r\n");
			return SD_INITERR;
		}
	}

	InterruptRegister((IRQ_FUN)SD_IRQHandler, SDIO_HOST_IRQ, (u32)NULL, INT_PRI_HIGH);
	InterruptEn(SDIO_HOST_IRQ, INT_PRI_HIGH);

	if ((sdioh_config.sdioh_cd_pin == _PNC) || (GPIO_ReadDataBit(sdioh_config.sdioh_cd_pin) == 0)) {
		/* case1: card is connected by default */
		/* case2: cd signal is low and card is inserted */
		card_info.sd_status = SD_INSERT;
	} else {
		/* cd signal is high: card is not inserted */
		RTK_LOGS(TAG, RTK_LOG_INFO, "No card! Please insert the card into the slot...\n");
		if ((rtos_critical_is_in_interrupt() == 0) && (rtos_sched_get_state() == RTOS_SCHED_RUNNING) && (sd_sema_take_fn != NULL)) {
			if (sd_sema_take_fn(SD_SEMA_MAX_DELAY) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "No card is inserted in %dms!\n", SD_SEMA_MAX_DELAY);
			}
		} else {
			/*
			* if No OS, wait ISR to change card_info.sd_status
			* if in interrupt context, Need to add check SDIOH_BASE->CARD_EXIST
			*/
			DelayMs(SD_SEMA_MAX_DELAY);
		}
	}

	/* Initialize SD card */
	if (card_info.sd_status == SD_INSERT) {
		SD_CardInit();
		if (psdioh->CARD_EXIST & SDIOH_SD_WP) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Card is write protected!\r\n");
			card_info.sd_status = SD_PROTECTED;
		}
	} else if (card_info.sd_status == SD_NODISK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Card is removed or not inserted!\r\n");
		card_info.sd_status = SD_INITERR;
	}

	return card_info.sd_status;
}

/**
  * @brief  De-initialize the SD host controller and connected device.
  * @return SD operation result:
  *           - SD_OK: Success.
  *           - Others: Failure.
  */
SD_RESULT SD_DeInit(void)
{
	SDIOH_DeInit();
	RCC_PeriphClockCmd(APBPeriph_SDH, APBPeriph_SDH_CLOCK, DISABLE);
	InterruptUnRegister(SDIO_HOST_IRQ);
	InterruptDis(SDIO_HOST_IRQ);

	return SD_OK;
}

/**
  * @brief  Register the card-detect IRQ callback.
  * @param  cd_callback Pointer to the callback function called on card insertion or removal, receiving the detection result as @ref SD_RESULT.
  */
void SD_SetCdCallback(void (*cd_callback)(SD_RESULT))
{
	cd_cb = cd_callback;
}

/**
  * @brief  Register semaphore functions for SD DMA transfer synchronization. If not called, polling mode is used
  *         while waiting for DMA transfer completion.
  * @param  sema_take_fn Pointer to the semaphore take function provided by the caller.
  * @param  sema_give_isr_fn Pointer to the semaphore give function provided by the caller, invoked from ISR context.
  */
void SD_SetSema(int (*sema_take_fn)(u32), int (*sema_give_isr_fn)(u32))
{
	sd_sema_take_fn = sema_take_fn;
	sd_sema_give_isr_fn = sema_give_isr_fn;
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
