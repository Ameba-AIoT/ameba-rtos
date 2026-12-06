/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_CDC_NCM_H
#define USBH_CDC_NCM_H

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"
#include "usb_cdc_ncm.h"
#include "usbh_cdc.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
        Example Hierarchy:
          LWIP (Network Stack)
            |
       NCM Class Driver
            |
       USB Core Driver
*/

/** @addtogroup USB_Host_API USB Host API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Host_Constants USB Host Constants
 * @{
 */
/** @addtogroup Host_CDC_NCM_Constants Host CDC NCM Constants
 * @{
 */

#define USBH_CDC_NCM_STATE_TRACE_ENABLE                    0        /**< Enable or disable NCM state trace logging. */

#define CDC_NCM_CTRL_REG_BUF_LEN                           4U             /**< Length of the NCM dongle control register buffer. */

/* TX datagram aggregation dimensions (used by CONFIG_USBH_CDC_NCM_TX_AGGREGATION).
 * These define the layout of the aggregation bookkeeping members below, so they
 * live here with the type. The matching DMA buffer SIZE stays tunable in the .c. */
#define USBH_CDC_NCM_TX_AGG_MAX_DATAGRAMS                  16U      /**< Max frames coalesced per NTB. */
#define USBH_CDC_NCM_TX_AGG_NUM_BUF                        2U       /**< Ping-pong buffer count (fixed at 2). */

/** @} End of Host_CDC_NCM_Constants group*/
/** @} End of USB_Host_Constants group*/

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 * @{
 */
/** @addtogroup Host_CDC_NCM_Types Host CDC NCM Types
 * @{
 */

/**
 * @brief Configuration for the CDC NCM host class.
 * @details Carries every CDC NCM host option. Host-global parameters (speed, FIFO depths,
 *          main task stack and priority, ISR priority) live in @ref usbh_config_t instead.
 * @note  The structure is stored by pointer, but the MAC is copied at init, so the buffer
 *        itself need not outlive the init call.
 */
typedef struct {
	const u8 *mac_value;     /**< MAC address to program, 6 bytes, NULL to keep the dongle default. */
} usbh_cdc_ncm_config_t;

/* NCM user callback interface */
typedef struct {
	/**
	 * @brief Callback invoked during NCM class driver initialization.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*init)(void);

	/**
	 * @brief Callback invoked during NCM class driver de-initialization.
	 */
	void (*deinit)(void);

	/**
	 * @brief Callback invoked when a device is attached.
	 */
	void (*attached)(void);

	/**
	 * @brief Callback invoked when a device is detached.
	 */
	void (*detached)(void);

	/**
	 * @brief Callback invoked when the device setup phase is complete.
	 */
	void (*setup)(void);

	/**
	 * @brief Callback invoked when a bulk IN data transfer (Receive) is complete.
	 * @note  Runs in the USB host task, once per datagram of the NTB. buf is valid only until the callback
	 *        returns: the class re-submits the NTB buffer right after, so copy the frame out before returning.
	 * @param[in] buf: Pointer to the buffer containing received data.
	 * @param[in] len: Length of the valid received data in bytes.
	 */
	void (*received)(u8 *buf, u32 len);
} usbh_cdc_ncm_cb_t;

typedef struct {
	usbh_pipe_t pipe;                                /**< USB Host pipe handle. */
	usbh_xfer_t xfer;                                /**< Transfer the core drives on pipe up to its completion. */
#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	u32 trigger_cnt;                                 /**< Debug trigger counter. */
#endif
	usbh_ep_desc_t ep_desc;                          /**< Endpoint descriptor (byte-packed). */
} usbh_cdc_ncm_pipe_info_t;

/** @} End of Host_CDC_NCM_Types group*/
/** @} End of USB_Host_Types group*/

/**
 * @brief Structure representing the CDC NCM host instance.
 */
typedef struct {
	const usbh_cdc_ncm_cb_t *cb;                     /**< User callback structure */
	usb_host_t *host;                                /**< USB Host core handle */
	u8 *dongle_ctrl_buf;                             /**< Buffer for control transfers (cache aligned) */

	/* Class state */
	u8 state;                                        /**< Transfer gate: IDLE, XFER or ERROR (clearing a halt) */
	__IO u8 eth_hw_connect;                          /**< Ethernet physical link status: 0=Disconnect, 1=Connect */
	u8 halt_retry_cnt;                               /**< Failed CLEAR_FEATURE(ENDPOINT_HALT) attempts of the halted endpoint */

	/* Device identity and interfaces */
	u16 vid;                                         /**< Vendor ID */
	u16 pid;                                         /**< Product ID */
	u8 ctrl_itf_id;                                  /**< Communication (control) Interface number */
	u8 data_itf_id;                                  /**< Data Interface number */
	u8 data_alt_set;                                 /**< Alternate Setting value for Data Interface */

	/* Pipes */
	usbh_cdc_ncm_pipe_info_t intr_rx;                /**< Intr IN Endpoint Info */
	usbh_cdc_ncm_pipe_info_t bulk_tx;                /**< Bulk OUT Endpoint Info */
	usbh_cdc_ncm_pipe_info_t bulk_rx;                /**< Bulk IN Endpoint Info */

	/* NTB parameters */
	u32 ntb_in_max_size;                             /**< Max NTB the device may send to the host (IN direction) */
	u32 ntb_out_max_size;                            /**< Max NTB the host may send to the device (OUT direction) */
	usb_cdc_ncm_ntb_parameters_t ntb_params;         /**< NTB parameters from device */
	u16 ntb_sequence;                                /**< NTB sequence counter */
	u16 tx_err_cnt;                                  /**< Consecutive non-STALL BULK OUT errors */
	u16 rx_err_cnt;                                  /**< Consecutive non-STALL BULK IN errors */

	/* BULK TX */
	usb_os_sema_t bulk_tx_sema;                      /**< Semaphore for BULK TX synchronization */
#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	u8 *tx_ntb_buf;                                  /**< DMA-safe TX NTB buffer (non-aggregation path), allocated in init */
#else
	u8 *tx_agg_buf[USBH_CDC_NCM_TX_AGG_NUM_BUF];     /**< DMA-safe TX aggregation ping-pong buffers, allocated in init */
#endif
	__IO u8 bulk_tx_block;                           /**< Flag indicating BULK TX is blocked/busy */
	__IO u8 bulk_tx_err;                             /**< Set when the BULK TX a blocked sender waits for failed */
	__IO u8 tx_open;                                 /**< Set by init once the TX resources exist, cleared first by deinit */
	__IO u8 tx_users;                                /**< Tasks inside the TX API; deinit waits for 0 before freeing TX resources */
#if !defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	__IO u8 tx_inflight;                             /**< Set while bulk_tx.xfer carries tx_ntb_buf, cleared by its completion */
#endif

#if defined(CONFIG_USBH_CDC_NCM_TX_AGGREGATION)
	/* ====================================================================
	 * TX datagram aggregation bookkeeping
	 * --------------------------------------------------------------------
	 * The DMA payload itself lives in tx_agg_buf[], per-instance cache-line-aligned
	 * heap buffers allocated by usbh_cdc_ncm_init() and freed by usbh_cdc_ncm_deinit().
	 * The members below are
	 * pure metadata: they record what is currently in each buffer, and which
	 * one is being filled vs. transmitted. All of them are guarded by
	 * tx_agg_lock (producer task vs. TX-complete callback).
	 *
	 * --- Per-buffer NTB layout (b = 0 or 1) ----------------------------
	 *
	 *   tx_agg_buf[b]:
	 *
	 *   off=0                                   tx_agg_write_off[b]
	 *    |                                            |
	 *    v                                            v
	 *   +-------+----+--------+----+--------+- ... --+--------+----------+
	 *   |NTH16  |gap|datagram|gap |datagram|        |datagram| NDP16    |
	 *   |(12 B) |   |  #0    |    |  #1    |        |  #N-1  | (header  |
	 *   |       |   |        |    |        |        |        |  + table)|
	 *   +-------+----+--------+----+--------+- ... --+--------+----------+
	 *               ^
	 *               |
	 *      tx_agg_data_pos_idx[b][0]  ...  tx_agg_data_pos_idx[b][N-1]
	 *      tx_agg_pkt_len[b][0]       ...  tx_agg_pkt_len[b][N-1]
	 *
	 *   tx_agg_pkt_cnt[b]   = N    (number of datagrams currently appended)
	 *   tx_agg_write_off[b] = high-water mark; the next datagram lands here
	 *                        (after divisor alignment), and on finalize it
	 *                        also marks where the closing NDP16 is placed.
	 *   NTH16 / NDP16 are written by agg_finalize() right before launch;
	 *   agg_append() only deposits payload + records data_pos_idx[]/pkt_len[].
	 *
	 * --- Ping-pong & TX flow -------------------------------------------
	 *
	 *           tx_agg_fill_idx ------------> A    [ fill side ]
	 *                                        ---
	 *                                         B    [ may be in flight ]
	 *
	 *           tx_agg_xfer_busy = 0  -> wire idle
	 *           tx_agg_xfer_busy = 1  -> a buffer is on USB right now
	 *
	 *   Lwip: agg_send(eth_frame)
	 *      lock
	 *      append into buf[fill_idx]               (low-latency path)
	 *      if (xfer_busy == 0)
	 *          finalize buf[fill_idx]
	 *          submit -> xfer_busy = 1
	 *          fill_idx ^= 1; reset_buf(fill_idx)  (swap to the empty one)
	 *      else
	 *          (keep coalescing into buf[fill_idx])
	 *      unlock
	 *
	 *   tx-done: cb_bulk_send(), from the BULK OUT completion
	 *      lock
	 *      xfer_busy = 0
	 *      if (buf[fill_idx] non-empty)
	 *          finalize + submit -> xfer_busy = 1; swap fill_idx
	 *      unlock
	 *
	 *   While a halt is being cleared nothing is submitted: the filled
	 *   buffer is held back and launched once the halt is cleared.
	 *
	 *   Result: idle link  -> 1 frame per NTB, single-frame latency.
	 *           busy link  -> as many frames as fit get coalesced into the
	 *                         buffer being filled while the other one is on
	 *                         the wire (true pipeline).
	 * ==================================================================== */
	usb_os_lock_t tx_agg_lock;                                                              /**< Producer vs. TX-complete lock. */
	u16 tx_agg_write_off[USBH_CDC_NCM_TX_AGG_NUM_BUF];                                      /**< High-water byte offset per buffer (next free slot / NDP placement). */
	u16 tx_agg_pkt_cnt[USBH_CDC_NCM_TX_AGG_NUM_BUF];                                        /**< Number of datagrams currently appended in each buffer. */
	u16 tx_agg_data_pos_idx[USBH_CDC_NCM_TX_AGG_NUM_BUF][USBH_CDC_NCM_TX_AGG_MAX_DATAGRAMS];/**< Byte offset of each datagram inside its buffer. */
	u16 tx_agg_pkt_len[USBH_CDC_NCM_TX_AGG_NUM_BUF][USBH_CDC_NCM_TX_AGG_MAX_DATAGRAMS];     /**< Byte length of each datagram. */
	u8 tx_agg_fill_idx;                              /**< TX aggregation: index (0/1) of the buffer currently being filled. */
	__IO u8 tx_agg_xfer_busy;                        /**< TX aggregation: 1 while a buffer is on the wire (USB OUT in progress). */
#endif

	/* MAC address and dongle registers */
	u8 mac[USB_CDC_MAC_LEN];                         /**< MAC address */
	u8 mac_valid;                                    /**< Flag indicating if MAC address is valid */
	u8 mac_src_type;                                 /**< NCM dongle MAC source type */
	u8 iMACAddressStringId;                          /**< Index of the MAC address string descriptor */
	u8 rcr[CDC_NCM_CTRL_REG_BUF_LEN];                /**< RCR (Receive Configuration Register) value */

#if USBH_CDC_NCM_STATE_TRACE_ENABLE
	rtos_task_t trace_task;                          /**< Debug state-trace task handle. */
	u8 trace_task_init_flag;                         /**< Debug state-trace task created flag. */
#endif
} usbh_cdc_ncm_host_t;

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 * @{
 */
/** @addtogroup Host_CDC_NCM_Functions Host CDC NCM Functions
 * @{
 */

/**
 * @brief  Initializes the CDC NCM host class driver.
 * @param[in] cb: Pointer to the user-defined callback structure.
 * @param[in] cfg: Pointer to the class configuration, NULL to take every default.
 *                 See @ref usbh_cdc_ncm_config_t.
 * @return 0 (RTK_SUCCESS) on success, non-zero on failure.
 */
int usbh_cdc_ncm_init(const usbh_cdc_ncm_cb_t *cb, const usbh_cdc_ncm_config_t *cfg);

/**
 * @brief  De-initializes the CDC NCM host class driver and releases resources.
 * @note   Blocking: task context only, not from a class or host callback. No upper bound, see below.
 *         Closes the TX gate first, then waits without an upper bound for every
 *         task inside usbh_cdc_ncm_transmit() to leave before its semaphore and buffers go away.
 */
void usbh_cdc_ncm_deinit(void);

/**
 * @brief  Selects the appropriate configuration index for the device.
 * @param[in] host: USB Host Handle.
 * @return 0 (RTK_SUCCESS) on success, non-zero on failure.
 */
int usbh_cdc_ncm_choose_config(usb_host_t *host);

/**
 * @brief  Validates the device configuration descriptor for CDC NCM support.
 * @note   Applies the same rules as attach: the NCM Communication Interface with one INTR IN endpoint
 *         and the NCM Data Interface (protocol 0x01) it names in its Union, with one BULK IN/OUT pair.
 * @param[in] host: USB Host Handle.
 * @return RTK_SUCCESS if both NCM interfaces are found, -RTK_ERR_BADARG otherwise.
 */
int usbh_cdc_ncm_check_config(usb_host_t *host);

/**
 * @brief  Checks if the CDC NCM device is enumerated and configured on the USB bus.
 * @return true if configured (ready for control/bulk transfer), false if not enumerated or not yet configured.
 */
bool usbh_cdc_ncm_is_ready(void);

/**
 * @brief  Transmits an Ethernet packet to the device via the Bulk OUT endpoint.
 * @param[in] buf: Pointer to the data buffer (Ethernet frame) to be transmitted.
 * @param[in] len: Length of the data in bytes.
 * @param[in] block: Blocking mode flag (e.g., 0 for non-blocking, else for blocking).
 * @note   Blocking: task context only, not from a class or host callback. A blocking send (block != 0) waits for
 *         the transfer completion or the device leaving, no timeout.
 * @note   One sender at a time. Safe against a concurrent deinit of the class:
 *         returns -RTK_ERR_IO while the class is not initialized or is being de-initialized.
 *         A blocking send waits until the transfer completes, so it shall not be called inside a critical
 *         section or the PMU suspend flow, where the task can not block.
 * @return 0 (RTK_SUCCESS) on success, non-zero on failure.
 */
int usbh_cdc_ncm_transmit(const u8 *buf, u32 len, u8 block);

/**
 * @brief  Checks if the Ethernet link is up (USB enumerated + link active).
 * @return true: Device enumerated and Ethernet link is up.
 *         false: Device not enumerated or Ethernet link is down.
 */
bool usbh_cdc_ncm_get_link_status(void);

/**
 * @brief  Gets the MAC address of the connected device.
 * @return Pointer to the 6-byte MAC address array on success, NULL on failure.
 */
const u8 *usbh_cdc_ncm_get_mac(void);

/** @} End of Host_CDC_NCM_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_CDC_NCM_H */
