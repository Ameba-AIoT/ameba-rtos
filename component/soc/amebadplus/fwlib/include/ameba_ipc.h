/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _AMEBA_IPC_H_
#define _AMEBA_IPC_H_

/// @cond
/* AUTO_GEN_START */

/** @addtogroup Ameba_Periph_Driver
  * @{
  */

/** @defgroup IPC
* @brief IPC driver modules
* @{
*/

/* Registers Definitions --------------------------------------------------------*/

/** @defgroup IPC_Register_Definitions IPC Register Definitions
 * @{
 *****************************************************************************/

/** @defgroup IPC_DATA
 * @brief Tx_Rx Register
 * @{
 **/
#define IPC_MASK_TX0_DATA                ((u32)0x0000FFFF << 16)          /*!<R/WH/ES 0x0  After preparing descriptor, data and corresponding memory. 1: Writing 1 to the Tx data register (tx0_data) channel x bit, and the data will be mapped to the CPU0's RX data register (rx0_data) channel x bit. And the corresponding Rx full status bit in REG_ISR_CPU0 will be set. 0: Writing 0 has no effect. If the corresponding Rx full status bit in REG_ISR_CPU0 (e.g. isr_rx0_full_status6) is cleared, the corresponding bit in tx0_data will be cleaned automatically. */
#define IPC_TX0_DATA(x)                  (((u32)((x) & 0x0000FFFF) << 16))
#define IPC_GET_TX0_DATA(x)              ((u32)(((x >> 16) & 0x0000FFFF)))
#define IPC_MASK_RX0_DATA                ((u32)0x0000FFFF << 0)          /*!<R 0x0  Rx data automatically maps data from tx0_data of CPU0 */
#define IPC_RX0_DATA(x)                  (((u32)((x) & 0x0000FFFF) << 0))
#define IPC_GET_RX0_DATA(x)              ((u32)(((x >> 0) & 0x0000FFFF)))
/** @} */

/** @defgroup IPC_ISR
 * @brief Interrupt Empty Full Status Register
 * @{
 **/
#define IPC_BIT_ISR_TX0_EMPTY_STATUS15   ((u32)0x00000001 << 31)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS14   ((u32)0x00000001 << 30)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS13   ((u32)0x00000001 << 29)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS12   ((u32)0x00000001 << 28)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS11   ((u32)0x00000001 << 27)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS10   ((u32)0x00000001 << 26)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS9    ((u32)0x00000001 << 25)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS8    ((u32)0x00000001 << 24)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS7    ((u32)0x00000001 << 23)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS6    ((u32)0x00000001 << 22)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS5    ((u32)0x00000001 << 21)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS4    ((u32)0x00000001 << 20)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS3    ((u32)0x00000001 << 19)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS2    ((u32)0x00000001 << 18)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS1    ((u32)0x00000001 << 17)          /*!<RW1CB 0x0  Refer to the description of isr_tx0_empty_status0 */
#define IPC_BIT_ISR_TX0_EMPTY_STATUS0    ((u32)0x00000001 << 16)          /*!<RW1CB 0x0  Tx channel 0 empty interrupt status of CPU1 transmit to CPU0. If the corresponding Rx full status bit in REG_ISR_CPU0 (e.g. isr_rx0_full_status0) is cleared, the corresponding Tx empty status bit will be set automatically. It will be cleared by software writing 1. */
#define IPC_BIT_ISR_RX0_FULL_STATUS15    ((u32)0x00000001 << 15)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS14    ((u32)0x00000001 << 14)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS13    ((u32)0x00000001 << 13)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS12    ((u32)0x00000001 << 12)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS11    ((u32)0x00000001 << 11)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS10    ((u32)0x00000001 << 10)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS9     ((u32)0x00000001 << 9)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS8     ((u32)0x00000001 << 8)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS7     ((u32)0x00000001 << 7)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS6     ((u32)0x00000001 << 6)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS5     ((u32)0x00000001 << 5)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS4     ((u32)0x00000001 << 4)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS3     ((u32)0x00000001 << 3)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS2     ((u32)0x00000001 << 2)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS1     ((u32)0x00000001 << 1)          /*!<RW1CB 0x0  Refer to the description of isr_rx0_full_status0 */
#define IPC_BIT_ISR_RX0_FULL_STATUS0     ((u32)0x00000001 << 0)          /*!<RW1CB 0x0  Rx channel 0 full interrupt status of CPU1. The corresponding Rx full status bit will be set by CPU0's Tx data register (tx0_data) channel 0. It will be cleared by software writing 1. */
/** @} */

/** @defgroup IPC_IMR
 * @brief Interrupt Empty Full Mask Register
 * @{
 **/
#define IPC_MASK_IMR_TX0_EMPTY_MASK      ((u32)0x0000FFFF << 16)          /*!<R/W 0x0  0: Mask Tx Channel x empty interrupt of CPU1 transmit to CPU0 1: Unmask Tx Channel x empty interrupt of CPU1 transmit to CPU0 */
#define IPC_IMR_TX0_EMPTY_MASK(x)        (((u32)((x) & 0x0000FFFF) << 16))
#define IPC_GET_IMR_TX0_EMPTY_MASK(x)    ((u32)(((x >> 16) & 0x0000FFFF)))
#define IPC_MASK_IMR_RX0_FULL_MASK       ((u32)0x0000FFFF << 0)          /*!<R/W 0x0  0: Mask Rx Channel x full interrupt of CPU1 received from CPU0 1: Unmask Rx Channel x full interrupt of CPU1 received from CPU0 */
#define IPC_IMR_RX0_FULL_MASK(x)         (((u32)((x) & 0x0000FFFF) << 0))
#define IPC_GET_IMR_RX0_FULL_MASK(x)     ((u32)(((x >> 0) & 0x0000FFFF)))
/** @} */

/** @defgroup IPC_ICR
 * @brief Clear Tx Register
 * @{
 **/
#define IPC_BIT_ICR_TX0_DATA_CLEAR15     ((u32)0x00000001 << 31)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR14     ((u32)0x00000001 << 30)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR13     ((u32)0x00000001 << 29)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR12     ((u32)0x00000001 << 28)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR11     ((u32)0x00000001 << 27)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR10     ((u32)0x00000001 << 26)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR9      ((u32)0x00000001 << 25)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR8      ((u32)0x00000001 << 24)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR7      ((u32)0x00000001 << 23)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR6      ((u32)0x00000001 << 22)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR5      ((u32)0x00000001 << 21)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR4      ((u32)0x00000001 << 20)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR3      ((u32)0x00000001 << 19)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR2      ((u32)0x00000001 << 18)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR1      ((u32)0x00000001 << 17)          /*!<RW1CB 0x0  Refer to the description of icr_tx0_data_clear0 */
#define IPC_BIT_ICR_TX0_DATA_CLEAR0      ((u32)0x00000001 << 16)          /*!<RW1CB 0x0  0: Writing 0 has no effect. 1: Clear the Tx data register (tx0_data) channel 0 bit. */
#define IPC_MASK_RSVD0                   ((u32)0x0000FFFF << 0)          /*!<R/W 0x0   */
#define IPC_RSVD0(x)                     (((u32)((x) & 0x0000FFFF) << 0))
#define IPC_GET_RSVD0(x)                 ((u32)(((x >> 0) & 0x0000FFFF)))
/** @} */

/** @defgroup IPC_SEMx
 * @brief Semaphore Register
 * @{
 **/
#define IPC_MASK_SEMx_DATA               ((u32)0xFFFFFFFF << 0)          /*!<R 0x0  It is used to indicate whether this semaphore is occupied. 0: Not occupied; 1: Occupied. */
#define IPC_SEMx_DATA(x)                 (((u32)((x) & 0xFFFFFFFF) << 0))
#define IPC_GET_SEMx_DATA(x)             ((u32)(((x >> 0) & 0xFFFFFFFF)))
/** @} */
/** @} */



/* Exported types --------------------------------------------------------*/

/** @defgroup IPC_Exported_Types IPC Exported Types
  * @{
*****************************************************************************/


/**
 * @brief IPC Register Declaration
 *****************************************************************************/
typedef struct {
	__IO uint32_t IPC_DATA;                               /*!< TX_RX REGISTER,  Address offset: 0x0000 */
	__IO uint32_t IPC_ISR;                                /*!< INTERRUPT EMPTY FULL STATUS REGISTER,  Address offset: 0x0004 */
	__IO uint32_t IPC_IMR;                                /*!< INTERRUPT EMPTY FULL MASK REGISTER,  Address offset: 0x0008 */
	__IO uint32_t IPC_ICR;                                /*!< CLEAR TX REGISTER,  Address offset: 0x000C */
	__I  uint32_t IPC_SEMx[2];                            /*!< SEMAPHORE REGISTER,  Address offset: 0x0010-0x0014 */
	__IO uint32_t IPC_DUMMY;                              /*!< DUMMY REGISTER,  Address offset: 0x0018 */
} IPC_TypeDef;
/** @} */
/* AUTO_GEN_END */
/// @endcond

/* MANUAL_GEN_START */
#ifdef __cplusplus
extern "C" {
#endif

//Please add your defination here

/* Exported types --------------------------------------------------------*/
/** @addtogroup IPC_Exported_Types IPC Exported Types
  * @{
  */

/**
  * @brief IPC IRQ Function Definition
  */
typedef void (*IPC_IRQ_FUN)(void *Data, u32 IrqStatus, u32 ChanNum);

/**
  * @brief IPC User Message Type Definition
  */
typedef enum {
	IPC_USER_POINT = 0, /*!< Message payload is a pointer. */
	IPC_USER_DATA	= 1 /*!< Message payload is inline data. */
} USER_MSG_TYP_DEF;

/**
  * @brief IPC direction mode definition.
  */
typedef enum {
	IPC_KM0_TO_KM4 = 0, /*!< KM0 send request to KM4 */
	IPC_KM4_TO_KM0 = 1, /*!< KM4 send request to KM0 */
	IPC_DIR_MODE_MAX = 0xFFFFFFFF, /*!< Maximum sentinel value for direction mode. */
} IPC_Direction_Mode;

/**
  * @brief IPC Init Table Definition
  */
typedef struct _IPC_INIT_TABLE_ {
	u32 USER_MSG_TYPE;					/*!< User-defined message type. */
	void (*Rxfunc)(void *Data, u32 IrqStatus, u32 ChanNum);	/*!< Pointer to the RX interrupt callback function. */
	void *RxIrqData;					/*!< Data passed to the RX callback. */
	void (*Txfunc)(void *Data, u32 IrqStatus, u32 ChanNum);	/*!< Pointer to the TX interrupt callback function. */
	void *TxIrqData;					/*!< Data passed to the TX callback. */
	IPC_Direction_Mode IPC_Direction;	/*!< IPC transfer direction, this parameter can be a value of @ref IPC_Direction_Mode. */
	u32 IPC_Channel;	/*!< IPC TX channel, this parameter can be a value of @ref IPC_Tx_Channel. */
} IPC_INIT_TABLE, *PIPC_INIT_TABLE;

/**
  * @}
  */

/* Exported constants --------------------------------------------------------*/
/** @defgroup IPC_Exported_Constants IPC Exported Constants
  * @{
  */

/** @defgroup IPC_Peripheral_Definition IPC Peripheral Definition
  * @{
  */
/** @brief Check if IPC peripheral pointer is valid. */
#define IS_IPC_ALL_PERIPH(PERIPH) (((PERIPH) == IPCKM0_DEV) || \
										((PERIPH) == IPCKM4_DEV))
/**
  * @}
  */


/** @defgroup IPC_INTR_Mode IPC Interrupt Mode
  * @{
  */
#define IPC_TX_EMPTY			((u32)0x00000001)  /*!< IPC TX channel empty interrupt mode. */
#define IPC_RX_FULL 			((u32)0x00000002)  /*!< IPC RX channel full interrupt mode. */
/** @brief Check if IPC interrupt mode value is valid. */
#define IS_IPC_INTR_MODE(MODE) (((MODE) == IPC_TX_EMPTY) || \
                                   ((MODE) == IPC_RX_FULL))
/**
  * @}
  */

/** @defgroup IPC_Valid_CHNUM IPC Valid Channel Number
  * @{
  */
#define IS_IPC_VALID_CHNUM(NUM) ((NUM) < 16)  /*!< Check if IPC channel number is valid. */
/**
  * @}
  */


/** @defgroup IPC_Valid_RX_CHANNEL IPC Valid RX Channel
  * @{
  */
#define IS_IPC_RX_CHNUM(NUM) ((NUM) < 16)  /*!< Check if IPC RX channel number is valid. */
/**
  * @}
  */

/** @defgroup IPC_Valid_SEMID IPC Valid Semaphore ID
  * @{
  */
#define IS_IPC_VALID_SEMID(SEM_ID) ((SEM_ID) < 64)  /*!< Check if IPC semaphore ID is valid. */
/**
  * @}
  */

/** @defgroup IPC_TX_CHANNEL_SHIFT IPC TX Channel Shift
  * @{
  */
#define IPC_TX_CHANNEL_SHIFT 16  /*!< Bit shift for IPC TX channel index. */
/**
  * @}
  */

/** @defgroup IPC_TX_CHANNEL_NUM IPC TX Channel Number
  * @{
  */
#define IPC_TX_CHANNEL_NUM 16  /*!< Total number of IPC TX channels. */
/**
  * @}
  */


/** @defgroup IPC_TX_CHANNEL_SWITCH IPC TX Channel Switch

  * @{
  */
#define IPC_CHANNEL_NUM 32  /*!< Total number of IPC channels (TX + RX). */
/**
  * @}
  */

/** @defgroup IPC_TX_CHANNEL_SWITCH IPC TX Channel Switch
  * @{
  */
#define IPC_TX_CHANNEL_SWITCH(x)				((u32)((x) & 0x0000000F))  /*!< Extract TX channel index from channel value. */
/**
  * @}
  */

/**
  * @}
  */

/* Non Exproted Functions */
IPC_TypeDef *IPC_GetDev(IPC_Direction_Mode IPC_Dir, u32 Is_Rx);
IPC_TypeDef *IPC_GetDevById(u32 cpu_id);

/** @addtogroup IPC_Exported_Functions IPC Exported Functions
  * @{
  */
void IPC_INTConfig(IPC_TypeDef *IPCx, u8 IPC_Shiftbit, u32 NewState);
void IPC_IERSet(IPC_TypeDef *IPCx, u32 IPC_Chs);
u32 IPC_IERGet(IPC_TypeDef *IPCx);
u32 IPC_INTRequest(IPC_TypeDef *IPCx, u8 IPC_ChNum);
u32 IPC_INTGet(IPC_TypeDef *IPCx);
void IPC_INTClear(IPC_TypeDef *IPCx, u8 IPC_Shiftbit);
u32 IPC_INTHandler(void *Data);
void IPC_INTUserHandler(IPC_TypeDef *IPCx, u8 IPC_Shiftbit, void *IrqHandler, void *IrqData);
/** @} */

/// @cond
/** @} */

/** @} */
/// @endcond

/* Other definitions --------------------------------------------------------*/

extern const IPC_INIT_TABLE  ipc_init_config[];

#ifdef __cplusplus
}
#endif

/* MANUAL_GEN_END */

#endif
