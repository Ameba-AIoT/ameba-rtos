/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "platform_stdlib.h"
#include "basic_types.h"
#include "os_wrapper.h"
#include "usbh_cdc_acm.h"
#include "usb_app.h"
#include "example_usbh_cdc_acm.h"

/* Private defines -----------------------------------------------------------*/

#define USBH_CDC_ACM_HOT_PLUG_TEST        1      /* Hot plug / memory leak test */
#define USBH_CDC_ACM_CHECK_DATA           1      /* Check TRX data */

/* Throughput test: each cycle runs its transfers on a TX and an RX thread at once, without a data
   check, and prints the rate of each direction instead of a checked loopback */
#define USBH_CDC_ACM_TP_TEST              0

/**
* @brief Test the CDC ACM Notify(INTR IN transfer)
* @note set CONFIG_USBH_CDC_ACM_NOTIFY=y in the application prj.conf to enable the host notify
*       set notify_en in the device side usbd_cdc_acm_config_t to enable the device report the notify
*/
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
#define USBH_CDC_ACM_NOTIFY_BUF_SIZE      256    /* Buffer size for notify test*/
#endif
#define USBH_CDC_ACM_LOOPBACK_BUF_SIZE    1024   /* Buffer size for loopback test, which should match with device loopback buffer size */
#define USBH_CDC_ACM_LOOPBACK_CNT         100    /* Transfers per loopback round */

/* Long run: open the port, run the loopback rounds, close it, and again, until the device is gone */
#define USBH_CDC_ACM_ROUNDS_PER_OPEN      10U    /* Loopback rounds between a port open and its close */
#define USBH_CDC_ACM_REOPEN_DELAY_MS      100U   /* Idle time between a port close and the next open */
#define USBH_CDC_ACM_REBUILD_FAIL_CYCLES  3U     /* Cycles in a row without a good transfer before the stack is rebuilt */
#define USBH_CDC_ACM_LINE_STATE_OPEN      0x03U  /* DTR | RTS, as a PC terminal sets when it opens the port */
/* Failed transfers in a row after which the rest of a cycle is given up, so a device that stopped
   echoing ends its cycle in a few transfer budgets rather than in a thousand */
#define USBH_CDC_ACM_MISS_MAX             3U

/* Poll interval of the per-test readiness gate. The gate only waits for the
   stack to finish coming up around an already set-up device; it never waits for
   a new device. The delay keeps the wait off the CPU, which matters under SMP: a
   tight spin here can starve the core the USB main task runs on. */
#define USBH_CDC_ACM_READY_POLL_MS        10U

/* Budget for one BULK/INTR transfer completion callback. Bounded rather than
   RTOS_SEMA_MAX_COUNT so a device that is unplugged mid-transfer, and therefore
   never completes it, does not park the caller forever holding up the test. */
#define USBH_CDC_ACM_XFER_TIMEOUT_MS      2000U

// Thread Priorities
#define USBH_CDC_ACM_INIT_THREAD_PRIORITY                    1U
#define USBH_CDC_ACM_TEST_THREAD_PRIORITY                    1U
#define USBH_CDC_ACM_MAIN_TASK_PRIORITY                      5U
#define USBH_CDC_ACM_HOTPLUG_THREAD_PRIORITY                 6U
#define USBH_CDC_ACM_BULK_XFER_THREAD_PRIORITY               3U

// Thread Stack Sizes
#define USBH_CDC_ACM_INIT_THREAD_STACK_SIZE                    1024U
#define USBH_CDC_ACM_TEST_THREAD_STACK_SIZE                    1024U
#define USBH_CDC_ACM_MAIN_TASK_STACK_SIZE                      1024U
#define USBH_CDC_ACM_HOTPLUG_THREAD_STACK_SIZE                 1024U
#define USBH_CDC_ACM_BULK_XFER_THREAD_STACK_SIZE               (1024U * 2)

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int cdc_acm_cb_init(void);
static void cdc_acm_cb_deinit(void);
static void cdc_acm_cb_attached(void);
static void cdc_acm_cb_detached(void);
static void cdc_acm_cb_setup(void);
static void cdc_acm_cb_transmitted(int status);
static void cdc_acm_cb_received(u8 *buf, u32 len, int status);
static void cdc_acm_cb_line_coding_changed(usb_cdc_acm_line_coding_t *line_coding);
static void cdc_acm_cb_process(usb_host_t *host, u8 msg);
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
static void cdc_acm_cb_notify(u8 *buf, u32 len, int status);
#endif
#if USBH_CDC_ACM_TP_TEST
static u32 cdc_acm_loopback_tx_idx = 0;
#endif
static int cdc_acm_lock_stack(void);
static void cdc_acm_unlock_stack(void);
static void cdc_acm_drain_sema(rtos_sema_t sema);
static int cdc_acm_wait_ready(void);
static u8 cdc_acm_round_gone(void);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "ACM";

static u8 cdc_acm_loopback_tx_buf[USBH_CDC_ACM_LOOPBACK_BUF_SIZE] USB_DMA_ALIGNED;
static u8 cdc_acm_loopback_rx_buf[USBH_CDC_ACM_LOOPBACK_BUF_SIZE] USB_DMA_ALIGNED;
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
static u8 cdc_acm_notify_rx_buf[USBH_CDC_ACM_NOTIFY_BUF_SIZE] USB_DMA_ALIGNED;
static rtos_sema_t cdc_acm_notify_sema;
/* Written by the class callback, read by the notify thread, possibly on another core */
static volatile int cdc_acm_notify_status;
#endif
static rtos_sema_t cdc_acm_detach_sema;
/* Given once per completed class setup, i.e. once per enumerated device: each
   count starts exactly one test round. */
static rtos_sema_t cdc_acm_ready_sema;
#if USBH_CDC_ACM_TP_TEST
/* Given by each speed-test worker on exit, so a round is joined before the next
   one can start and two rounds never drive the same pipes. */
static rtos_sema_t cdc_acm_worker_exit_sema;
#endif
static rtos_sema_t cdc_acm_receive_sema;
static rtos_sema_t cdc_acm_send_sema;

static __IO int cdc_acm_total_rx_len = 0;
static __IO int cdc_acm_is_ready = 0;
/* Result of the last BULK transfer, written by the class callback before it gives the completion sema */
static volatile int cdc_acm_rx_status;
static volatile int cdc_acm_tx_status;
/* Bytes of the last good BULK IN transfer */
static volatile u32 cdc_acm_rx_len;
/* 1: a transfer that timed out is still armed on its pipe, BULK has no timeout. Only the test thread
   touches them: the next transfer waits for that one instead of arming a new one. */
static u8 cdc_acm_rx_pending;
static u8 cdc_acm_tx_pending;
#if !USBH_CDC_ACM_TP_TEST
/* Sequence number of the next loopback pattern */
static u32 cdc_acm_tx_seq;
#endif
/* Long run totals, kept across hotplug */
static u32 cdc_acm_total_cycle;
static u32 cdc_acm_total_pass;
static u32 cdc_acm_total_fail;
/* Bumped by every class setup, so a test round can tell its own device from a
   later one that enumerated while the round was still running. */
static volatile u32 cdc_acm_session = 0U;
/* Session the running test round belongs to; only the test thread touches it. */
static u32 cdc_acm_round_session = 0U;

/* Serializes every class API call of the worker threads against the hotplug
   thread's deinit/reinit. usbh_cdc_acm_deinit() frees the line-coding buffers
   and drops cdc->host, and usbh_deinit() memset()s the whole host handle; the
   class API only checks host != NULL on entry, so under SMP a worker on core 1
   can be past that check and inside usbh_ctrl_xfer() while core 0 is freeing the
   very tables it walks. The workers must therefore be excluded by lock, not by
   core.
   Created by start before the stack comes up, deleted by the teardown owner only
   after every worker is joined. */
static rtos_mutex_t cdc_acm_state_mutex = NULL;

/* 1: usbh_init() and usbh_cdc_acm_init() are both done and the class API may be
   called. Cleared before any teardown, so a non-zero value also implies
   cdc_acm_state_mutex is valid. */
static volatile u8 cdc_acm_stack_ready = 0;

/* Set by the hotplug thread BEFORE it takes the lock, so a worker already inside
   a transfer loop sees it, gives up its round and stops contending. Without that
   ordering a worker would keep re-taking the lock between its own retries and
   the hotplug thread could be starved out of a teardown it must perform. */
static volatile u8 cdc_acm_teardown = 0;

/* Start/stop state. quit is set by the teardown owner: a stop, or the hotplug thread
   when the stack can not be rebuilt. Every worker gives up its round and leaves. */
static usb_app_ctx_t cdc_acm_app;

static const usbh_cdc_acm_config_t cdc_acm_class_cfg = {
	/* 115200 8N1 with DTR asserted, sent by the class before the setup callback; char_format/parity_type
	 * are left 0, which is the valid encoding for 1 stop bit / no parity. */
	.dte_rate        = 115200U,
	.data_bits       = 8U,
	.ctrl_line_state = 0x01U,
};

static const usbh_config_t usbh_cfg = {
	.speed = USB_SPEED_HIGH,
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	.ext_intr_enable = USBH_SOF_INTR,
#endif
	.isr_priority = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_CDC_ACM_MAIN_TASK_STACK_SIZE,
	.main_task_priority = USBH_CDC_ACM_MAIN_TASK_PRIORITY,
	.tick_source = USBH_SOF_TICK,
#if defined(CONFIG_AMEBAGREEN2)
	/*FIFO total 1024 DWORD, resv 12 DWORD for DMA*/
	.rx_fifo_depth = 500,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth = 256,
#elif defined(CONFIG_RLE1509)
	/*FIFO total 1024 DWORD, resv 48 DWORD */
	.rx_fifo_depth = 464,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth = 256,
#elif defined (CONFIG_AMEBAL2)
	/*FIFO total depth is 1024 DWORD, reserve 11 DWORD for DMA addr*/
	.rx_fifo_depth = 501,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth = 256,
#elif defined (CONFIG_AMEBAPRO3)
	/*FIFO total depth is 2232 DWORD, resv 8 DWORD for DMA addr */
	.rx_fifo_depth = 1712,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth = 256,
#endif
};

static const usbh_cdc_acm_cb_t cdc_acm_usr_cb = {
	.init   = cdc_acm_cb_init,
	.deinit = cdc_acm_cb_deinit,
	.attached = cdc_acm_cb_attached,
	.detached = cdc_acm_cb_detached,
	.setup  = cdc_acm_cb_setup,
	.transmitted = cdc_acm_cb_transmitted,
	.received  = cdc_acm_cb_received,
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	.notify   = cdc_acm_cb_notify,
#endif
	.line_coding_changed = cdc_acm_cb_line_coding_changed
};

static const usbh_cb_t usbh_usr_cb = {
	.event = cdc_acm_cb_process
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Take the stack lock if the class API may be called right now
  * @note   Gates on cdc_acm_stack_ready BEFORE touching the mutex: the handle is
  *         still NULL if the example never started, and the flag is already
  *         cleared if a teardown is pending or the stack is gone for good. A
  *         hotplug right after this check is harmless - the mutex stays valid and
  *         the re-check under it catches the loss.
  * @retval RTK_SUCCESS when the lock is held and the stack is usable, -RTK_ERR_IO when
  *         the caller must give up without unlocking
  */
static int cdc_acm_lock_stack(void)
{
	if ((cdc_acm_stack_ready == 0U) || (cdc_acm_teardown != 0U) || (cdc_acm_app.quit != 0U)) {
		return -RTK_ERR_IO;
	}

	rtos_mutex_take(cdc_acm_state_mutex, RTOS_MAX_TIMEOUT);

	if ((cdc_acm_stack_ready == 0U) || (cdc_acm_teardown != 0U) || (cdc_acm_app.quit != 0U)) {
		/* Lost the race against a teardown */
		rtos_mutex_give(cdc_acm_state_mutex);
		return -RTK_ERR_IO;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Drop any completion left over from an abandoned transfer
  * @note   A bounded wait can time out and still have its callback fire later,
  *         leaving a count on the sema. The next transfer would then take that
  *         stale count instead of its own completion and run one round out of
  *         step with the device. Draining right before arming keeps the sema
  *         meaning "the transfer I just started has finished".
  * @param  sema: Completion sema to drain
  * @retval None
  */
static void cdc_acm_drain_sema(rtos_sema_t sema)
{
	while (rtos_sema_take(sema, 0) == RTK_SUCCESS) {
	}
}

/**
  * @brief  Release the stack lock taken by cdc_acm_lock_stack()
  * @note   The lock deliberately does NOT cover the wait for the completion
  *         callback that follows a transmit/receive: the callback never arrives
  *         for a device that was just unplugged, so holding the lock across it
  *         would block the hotplug thread for the whole transfer budget.
  * @retval None
  */
static void cdc_acm_unlock_stack(void)
{
	rtos_mutex_give(cdc_acm_state_mutex);
}

/**
  * @brief  Tell whether the device the current test round started on is gone
  * @note   The session check catches a fast re-plug: is_ready is already 1 again
  *         for the new device, which must get a round of its own instead of
  *         being driven by the remainder of this one.
  * @retval 1 when the round must stop, 0 otherwise
  */
static u8 cdc_acm_round_gone(void)
{
	return ((cdc_acm_is_ready == 0) || (cdc_acm_session != cdc_acm_round_session) || (cdc_acm_teardown != 0U) ||
			(cdc_acm_app.quit != 0U)) ? 1U : 0U;
}

/**
  * @brief  Gate a test on the device that started the current round
  * @note   Waits, without a bound, only while the device is set up but the
  *         stack is still being published; it gives up as soon as that device
  *         is gone. It must never wait for the NEXT device: that device's setup
  *         starts a round of its own, and running this round against it would
  *         run the tests twice for one enumeration.
  * @retval RTK_SUCCESS when the class API may be used, -RTK_ERR_IO otherwise
  */
static int cdc_acm_wait_ready(void)
{
	while ((cdc_acm_is_ready != 0) && (cdc_acm_session == cdc_acm_round_session) && (cdc_acm_app.quit == 0U)) {
		if ((cdc_acm_stack_ready != 0U) && (cdc_acm_teardown == 0U)) {
			return RTK_SUCCESS;
		}
		rtos_time_delay_ms(USBH_CDC_ACM_READY_POLL_MS);
	}

	RTK_LOGS(TAG, RTK_LOG_ERROR, "Device not ready\n");
	return -RTK_ERR_IO;
}

/**
  * @brief  Wake every worker parked on a sema, so that it sees quit and leaves
  * @note   A stale count left on a completion sema is drained before the next transfer.
  * @retval None
  */
static void cdc_acm_wake_workers(void)
{
	rtos_sema_give(cdc_acm_detach_sema);
	rtos_sema_give(cdc_acm_ready_sema);
	rtos_sema_give(cdc_acm_send_sema);
	rtos_sema_give(cdc_acm_receive_sema);
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	rtos_sema_give(cdc_acm_notify_sema);
#endif
}

/**
  * @brief  Deinit the USB stack if it is up
  * @note   Only called by the teardown owner after every worker is joined. The stack is
  *         already down if the hotplug thread left between its teardown and re-init.
  * @retval None
  */
static void cdc_acm_stack_deinit(void)
{
	if (cdc_acm_stack_ready != 0U) {
		cdc_acm_stack_ready = 0U;
		usbh_stop();
		usbh_cdc_acm_deinit();
		usbh_deinit();
	}
}

/**
  * @brief  Free the objects shared by the example threads
  * @note   Only called by the teardown owner, after every worker is joined and the
  *         USB stack is fully deinited, so that nothing can touch these objects any more.
  * @retval None
  */
static void cdc_acm_free_resource(void)
{
	rtos_mutex_delete(cdc_acm_state_mutex);
	cdc_acm_state_mutex = NULL;
	rtos_sema_delete(cdc_acm_detach_sema);
	cdc_acm_detach_sema = NULL;
	rtos_sema_delete(cdc_acm_ready_sema);
	cdc_acm_ready_sema = NULL;
#if USBH_CDC_ACM_TP_TEST
	rtos_sema_delete(cdc_acm_worker_exit_sema);
	cdc_acm_worker_exit_sema = NULL;
#endif
	rtos_sema_delete(cdc_acm_receive_sema);
	cdc_acm_receive_sema = NULL;
	rtos_sema_delete(cdc_acm_send_sema);
	cdc_acm_send_sema = NULL;
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	rtos_sema_delete(cdc_acm_notify_sema);
	cdc_acm_notify_sema = NULL;
#endif
}

static int cdc_acm_cb_init(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "INIT\n");
	return RTK_SUCCESS;
}

static void cdc_acm_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DEINIT\n");
}

static void cdc_acm_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACH\n");
}

static void cdc_acm_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DETACH\n");
#if USBH_CDC_ACM_HOT_PLUG_TEST
	rtos_sema_give(cdc_acm_detach_sema);
#endif
}

static void cdc_acm_cb_setup(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "SETUP\n");
	/* Publish ready before waking the test thread; the sema give is the barrier
	   that makes it visible to a test thread on the other core. */
	cdc_acm_session++;
	cdc_acm_is_ready = 1;
	rtos_sema_give(cdc_acm_ready_sema);
}

#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
static void cdc_acm_cb_notify(u8 *buf, u32 len, int status)
{
	UNUSED(buf);
	UNUSED(len);

	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Notify fail: %d\n", status);
	}
	cdc_acm_notify_status = status;
	rtos_sema_give(cdc_acm_notify_sema);
}
#endif

static void cdc_acm_cb_received(u8 *buf, u32 len, int status)
{
	UNUSED(buf);
	if (status == RTK_SUCCESS) {
		u16 cdc_acm_bulk_in_mps = usbh_cdc_acm_get_bulk_ep_mps();
		if ((len > 0) && ((cdc_acm_total_rx_len + len) <= USBH_CDC_ACM_LOOPBACK_BUF_SIZE)) {
			//memcpy(cdc_acm_loopback_rx_buf + cdc_acm_total_rx_len, buf, len);
		}
		cdc_acm_total_rx_len += len;
		//ZLP or short packet
		if ((len == 0) || (len % cdc_acm_bulk_in_mps)
			|| ((len % cdc_acm_bulk_in_mps == 0) && (len < USBH_CDC_ACM_LOOPBACK_BUF_SIZE))
			|| (cdc_acm_total_rx_len > USBH_CDC_ACM_LOOPBACK_BUF_SIZE)) {
			cdc_acm_rx_len = (u32)cdc_acm_total_rx_len;
			cdc_acm_total_rx_len = 0;
			cdc_acm_rx_status = RTK_SUCCESS;
			rtos_sema_give(cdc_acm_receive_sema);
		}
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "RX fail: %d\n", status);
		/* The pipe is released: wake the waiter at once rather than let it time out */
		cdc_acm_total_rx_len = 0;
		cdc_acm_rx_status = status;
		rtos_sema_give(cdc_acm_receive_sema);
	}
}

static void cdc_acm_cb_transmitted(int status)
{
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "TX fail: %d\n", status);
	}
	cdc_acm_tx_status = status;
	rtos_sema_give(cdc_acm_send_sema);
}

static void cdc_acm_cb_line_coding_changed(usb_cdc_acm_line_coding_t *line_coding)
{
	UNUSED(line_coding);
}

static void cdc_acm_cb_process(usb_host_t *host, u8 msg)
{
	UNUSED(host);

	switch (msg) {
	case USBH_EVENT_DISCONNECTED:
		cdc_acm_is_ready = 0;
		break;

	case USBH_EVENT_CONNECTED:
		break;

	default:
		break;
	}
}

#if USBH_CDC_ACM_TP_TEST
/* Good transfers of the running cycle and the time of the last one, per direction, written by its worker */
static volatile u32 cdc_acm_tp_tx_ok;
static volatile u32 cdc_acm_tp_rx_ok;
static volatile u32 cdc_acm_tp_tx_end_ms;
static volatile u32 cdc_acm_tp_rx_end_ms;
/* 1 once the tx worker left: the rx worker then stops at its first timeout, the echoes still due are lost */
static volatile u8 cdc_acm_tp_tx_done;

static void example_usbh_bulk_tx_thread(void *param)
{
	u32 i;
	u32 miss = 0U;
	int ret;
	UNUSED(param);

	for (i = 0U; i < (USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT);) {
		memset((void *)cdc_acm_loopback_tx_buf, (u8)(cdc_acm_loopback_tx_idx & 0xFF), USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		*((u32 *)cdc_acm_loopback_tx_buf) = cdc_acm_loopback_tx_idx;
		if (cdc_acm_round_gone() != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Device disconnect\n");
			break;
		}

		/* Submit under the lock, then release it before waiting for the
		   completion callback: the callback never comes for a device
		   that was just unplugged, and the hotplug thread must not be
		   blocked for the whole transfer budget. */
		if (cdc_acm_lock_stack() != RTK_SUCCESS) {
			break;
		}
		cdc_acm_drain_sema(cdc_acm_send_sema);
		ret = usbh_cdc_acm_transmit(cdc_acm_loopback_tx_buf, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		cdc_acm_unlock_stack();

		if (ret == RTK_SUCCESS) {
			if (rtos_sema_take(cdc_acm_send_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
				/* No completion: the device is gone or wedged */
				miss++;
				if (miss >= USBH_CDC_ACM_MISS_MAX) {
					break;
				}
				continue;
			}
			miss = 0U;
			if (cdc_acm_tx_status == RTK_SUCCESS) {
				i++;
				cdc_acm_loopback_tx_idx++;
				cdc_acm_tp_tx_ok = i;
				cdc_acm_tp_tx_end_ms = rtos_time_get_current_system_time_ms();
			}
		} else if (rtos_sema_take(cdc_acm_send_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
			/* Not armed: the pipe is still busy with a transfer that timed out, wait for it */
			miss++;
			if (miss >= USBH_CDC_ACM_MISS_MAX) {
				break;
			}
		} else {
			/* That transfer completed, arm the next one */
		}
	}

	cdc_acm_tp_tx_done = 1U;
	rtos_sema_give(cdc_acm_worker_exit_sema);
	rtos_task_delete(NULL);
}

static void example_usbh_bulk_rx_thread(void *param)
{
	u32 i;
	u32 miss = 0U;
	int ret;
	UNUSED(param);

	for (i = 0U; i < (USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT);) {
		memset((void *)cdc_acm_loopback_rx_buf, 0, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		if (cdc_acm_round_gone() != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Device disconnect\n");
			break;
		}

		/* Lock covers the submit only, see the tx thread for why. */
		if (cdc_acm_lock_stack() != RTK_SUCCESS) {
			break;
		}
		cdc_acm_drain_sema(cdc_acm_receive_sema);
		ret = usbh_cdc_acm_receive(cdc_acm_loopback_rx_buf, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		cdc_acm_unlock_stack();

		if (ret == RTK_SUCCESS) {
			if (rtos_sema_take(cdc_acm_receive_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
				miss++;
				if ((miss >= USBH_CDC_ACM_MISS_MAX) || (cdc_acm_tp_tx_done != 0U)) {
					break;
				}
				continue;
			}
			miss = 0U;
			if (cdc_acm_rx_status == RTK_SUCCESS) {
				i++;
				cdc_acm_tp_rx_ok = i;
				cdc_acm_tp_rx_end_ms = rtos_time_get_current_system_time_ms();
			}
		} else if (rtos_sema_take(cdc_acm_receive_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
			/* Not armed, see the tx thread */
			miss++;
			if (miss >= USBH_CDC_ACM_MISS_MAX) {
				break;
			}
		} else {
			/* That transfer completed, arm the next one */
		}
	}

	rtos_sema_give(cdc_acm_worker_exit_sema);
	rtos_task_delete(NULL);
}

/**
  * @brief  Rate of one direction in KB/s
  * @param  cnt: Good transfers
  * @param  start_ms: Start of the cycle
  * @param  end_ms: Completion of the last good transfer
  * @retval KB/s
  */
static u32 cdc_acm_tp_rate(u32 cnt, u32 start_ms, u32 end_ms)
{
	u32 elapse = end_ms - start_ms;

	/* Shorter than the 1 ms tick counts as 1 ms, so no division by 0 */
	if (elapse == 0U) {
		elapse = 1U;
	}

	return (u32)((u64)cnt * USBH_CDC_ACM_LOOPBACK_BUF_SIZE * 1000U / 1024U / elapse);
}

/**
  * @brief  Throughput test of one port open: TX and RX run on two workers at once
  * @note   Each direction is timed up to its own last good transfer, so the timeouts that end a
  *         worker do not lower its rate. RX counts what the peer echoed back, which may be less
  *         than TX: the usbd_cdc_acm peer drops an OUT packet while its IN is still busy.
  * @param  fail: Incremented for every TX transfer that did not complete; an RX shortfall is reported, not failed
  * @retval Good TX transfers
  */
static u32 cdc_acm_tp_test(u32 *fail)
{
	int ret;
	rtos_task_t tx_task;
	rtos_task_t rx_task;
	u32 start;

	cdc_acm_tp_tx_ok = 0U;
	cdc_acm_tp_rx_ok = 0U;
	cdc_acm_tp_tx_done = 0U;
	cdc_acm_drain_sema(cdc_acm_worker_exit_sema);
	start = rtos_time_get_current_system_time_ms();
	cdc_acm_tp_tx_end_ms = start;
	cdc_acm_tp_rx_end_ms = start;

	ret = rtos_task_create(&rx_task, "usbh_acm_rx_thread", example_usbh_bulk_rx_thread, NULL,
						   USBH_CDC_ACM_BULK_XFER_THREAD_STACK_SIZE, USBH_CDC_ACM_BULK_XFER_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create rx_task fail\n");
		*fail += USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT;
		return 0U;
	}
	//start two task, one for tx, one for rx
	ret = rtos_task_create(&tx_task, "usbh_acm_tx_thread", example_usbh_bulk_tx_thread, NULL,
						   USBH_CDC_ACM_BULK_XFER_THREAD_STACK_SIZE, USBH_CDC_ACM_BULK_XFER_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create tx_task fail\n");
		/* End the round so the rx worker leaves on its own, then join it: it may hold the stack lock */
		cdc_acm_round_session--;
		rtos_sema_take(cdc_acm_worker_exit_sema, RTOS_SEMA_MAX_COUNT);
		*fail += USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT;
		return 0U;
	}

	/* Join both workers. Each one leaves on its own once the device is gone
	   (every wait in its loop is bounded), so this returns at the latest one
	   transfer budget after an unplug. */
	rtos_sema_take(cdc_acm_worker_exit_sema, RTOS_SEMA_MAX_COUNT);
	rtos_sema_take(cdc_acm_worker_exit_sema, RTOS_SEMA_MAX_COUNT);

	*fail += (USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT) - cdc_acm_tp_tx_ok;
	RTK_LOGS(TAG, RTK_LOG_INFO, "TP TX %u KB/s (%u), RX %u KB/s (%u)\n", cdc_acm_tp_rate(cdc_acm_tp_tx_ok, start, cdc_acm_tp_tx_end_ms),
			 cdc_acm_tp_tx_ok, cdc_acm_tp_rate(cdc_acm_tp_rx_ok, start, cdc_acm_tp_rx_end_ms), cdc_acm_tp_rx_ok);

	return cdc_acm_tp_tx_ok;
}
#else
/**
  * @brief  One loopback transfer: send a numbered pattern, read the echo back and check it
  * @note   BULK has no timeout: a transfer that timed out here stays armed on its pipe, so the
  *         next call waits for that one instead of arming another, and resyncs on its result.
  *         No new pattern is sent while an echo is still awaited, or the echoes would run one
  *         behind for good. The sequence number only advances on a good transfer.
  * @retval RTK_SUCCESS, -RTK_ERR_IO if the stack is going away, or the failure
  */
static int cdc_acm_loopback_xfer(void)
{
	int ret = RTK_SUCCESS;

	if (cdc_acm_rx_pending != 0U) {
		/* The echo of the last pattern is still awaited */
	} else if (cdc_acm_tx_pending == 0U) {
		memset((void *)cdc_acm_loopback_tx_buf, (u8)cdc_acm_tx_seq, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		memcpy((void *)cdc_acm_loopback_tx_buf, (const void *)&cdc_acm_tx_seq, sizeof(cdc_acm_tx_seq));
		/* Submit under the lock, wait outside it: a device unplugged mid
		   transfer never completes it, and the hotplug thread must not be
		   held off for the whole transfer budget. */
		if (cdc_acm_lock_stack() != RTK_SUCCESS) {
			return -RTK_ERR_IO;
		}
		cdc_acm_drain_sema(cdc_acm_send_sema);
		ret = usbh_cdc_acm_transmit(cdc_acm_loopback_tx_buf, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		cdc_acm_unlock_stack();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "TX fail: %d\n", ret);
			return ret;
		}
	}
	if (cdc_acm_rx_pending == 0U) {
		if (rtos_sema_take(cdc_acm_send_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
			cdc_acm_tx_pending = 1U;
			RTK_LOGS(TAG, RTK_LOG_ERROR, "TX timeout\n");
			return -RTK_ERR_TIMEOUT;
		}
		cdc_acm_tx_pending = 0U;
		if (cdc_acm_tx_status != RTK_SUCCESS) {
			return cdc_acm_tx_status;
		}
	}

	if (cdc_acm_rx_pending == 0U) {
		memset((void *)cdc_acm_loopback_rx_buf, 0, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		if (cdc_acm_lock_stack() != RTK_SUCCESS) {
			return -RTK_ERR_IO;
		}
		cdc_acm_drain_sema(cdc_acm_receive_sema);
		ret = usbh_cdc_acm_receive(cdc_acm_loopback_rx_buf, USBH_CDC_ACM_LOOPBACK_BUF_SIZE);
		cdc_acm_unlock_stack();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "RX fail: %d\n", ret);
			return ret;
		}
	}
	if (rtos_sema_take(cdc_acm_receive_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
		cdc_acm_rx_pending = 1U;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "RX timeout\n");
		return -RTK_ERR_TIMEOUT;
	}
	cdc_acm_rx_pending = 0U;
	if (cdc_acm_rx_status != RTK_SUCCESS) {
		return cdc_acm_rx_status;
	}

#if USBH_CDC_ACM_CHECK_DATA
	if ((cdc_acm_rx_len != USBH_CDC_ACM_LOOPBACK_BUF_SIZE) ||
		(memcmp(cdc_acm_loopback_rx_buf, cdc_acm_loopback_tx_buf, USBH_CDC_ACM_LOOPBACK_BUF_SIZE) != 0)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Data err: seq %u len %u TX %d RX %d\n", cdc_acm_tx_seq, cdc_acm_rx_len,
				 cdc_acm_loopback_tx_buf[0], cdc_acm_loopback_rx_buf[0]);
		return RTK_FAIL;
	}
#endif
	cdc_acm_tx_seq++;

	return ret;
}
#endif

#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
/**
  * @brief  Wait for the SERIAL_STATE the device sends when the port is opened
  * @note   The class bounds every INTR IN request, so it is re-armed until a notification
  *         arrives or the transfer budget is spent.
  * @retval RTK_SUCCESS, -RTK_ERR_IO if the stack is going away, or the failure
  */
static int cdc_acm_notify_wait(void)
{
	u32 start = rtos_time_get_current_system_time_ms();
	int ret;

	do {
		/* Lock covers the submit only, see cdc_acm_unlock_stack(). */
		if (cdc_acm_lock_stack() != RTK_SUCCESS) {
			return -RTK_ERR_IO;
		}
		cdc_acm_drain_sema(cdc_acm_notify_sema);
		ret = usbh_cdc_acm_receive_notification(cdc_acm_notify_rx_buf, USBH_CDC_ACM_NOTIFY_BUF_SIZE);
		cdc_acm_unlock_stack();
		if (ret != RTK_SUCCESS) {
			/* Nothing was armed, so no notification can come */
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Notify rx fail: %d\n", ret);
			return ret;
		}
		if (rtos_sema_take(cdc_acm_notify_sema, USBH_CDC_ACM_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
			return -RTK_ERR_TIMEOUT;
		}
		if (cdc_acm_notify_status == RTK_SUCCESS) {
			/*Notify data received, for example, Serial State notification*/
			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Intr rx success(0x%02x 0x%02x)\n", cdc_acm_notify_rx_buf[USB_CDC_NOTIFY_HDR_LEN + 1],
					 cdc_acm_notify_rx_buf[USB_CDC_NOTIFY_HDR_LEN]);
			return RTK_SUCCESS;
		}
	} while ((RTOS_TIME_GET_PASSING_TIME_MS(start) < USBH_CDC_ACM_XFER_TIMEOUT_MS) && (cdc_acm_round_gone() == 0U));

	return -RTK_ERR_TIMEOUT;
}
#endif

/**
  * @brief  Open the port as a PC terminal does: set the line coding, check it, then raise DTR and RTS
  * @param  rate: Baud rate to set
  * @retval RTK_SUCCESS, -RTK_ERR_IO if the stack is going away, or the failure
  */
static int cdc_acm_port_open(u32 rate)
{
	usb_cdc_acm_line_coding_t line_coding;
	usb_cdc_acm_line_coding_t new_line_coding;
	int ret;

	line_coding.b.dwDteRate = rate;
	line_coding.b.bCharFormat = LINE_CODING_CHAR_FORMAT_1_STOP_BITS;
	line_coding.b.bParityType = LINE_CODING_PARITY_NO;
	line_coding.b.bDataBits = 8;

	if (cdc_acm_lock_stack() != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	ret = usbh_cdc_acm_set_line_coding(&line_coding);
	if (ret == RTK_SUCCESS) {
		/* The line coding the device reported back after the SET */
		ret = usbh_cdc_acm_get_line_coding(&new_line_coding);
		if ((ret == RTK_SUCCESS) && (memcmp(new_line_coding.d8, line_coding.d8, USB_CDC_ACM_LINE_CODING_SIZE) != 0)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Line coding %u, want %u\n", new_line_coding.b.dwDteRate, rate);
			ret = RTK_FAIL;
		}
	}
	if (ret == RTK_SUCCESS) {
		ret = usbh_cdc_acm_set_control_line_state(USBH_CDC_ACM_LINE_STATE_OPEN);
	}
	cdc_acm_unlock_stack();

	return ret;
}

/**
  * @brief  Close the port as a PC terminal does: drop DTR and RTS
  * @retval RTK_SUCCESS, -RTK_ERR_IO if the stack is going away, or the failure
  */
static int cdc_acm_port_close(void)
{
	int ret;

	if (cdc_acm_lock_stack() != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	ret = usbh_cdc_acm_set_control_line_state(0U);
	cdc_acm_unlock_stack();

	return ret;
}

/**
  * @brief  One long run cycle: open the port, run the loopback rounds, close the port
  * @param  cycle: Cycle index, selects the baud rate
  * @param  fail: Incremented for every failed step or transfer
  * @retval Good loopback transfers of the cycle
  */
static u32 cdc_acm_cycle(u32 cycle, u32 *fail)
{
	static const u32 cdc_acm_test_rate[] = {115200U, 9600U, 38400U, 57600U, 230400U, 460800U, 921600U};
	u32 pass = 0U;
	int ret;
#if !USBH_CDC_ACM_TP_TEST
	u32 i;
	u32 miss = 0U;
#endif

	ret = cdc_acm_port_open(cdc_acm_test_rate[cycle % (sizeof(cdc_acm_test_rate) / sizeof(cdc_acm_test_rate[0]))]);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Open fail: %d\n", ret);
		(*fail)++;
	} else {
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
		ret = cdc_acm_notify_wait();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Notify fail: %d\n", ret);
			(*fail)++;
		}
#endif
#if USBH_CDC_ACM_TP_TEST
		pass = cdc_acm_tp_test(fail);
#else
		for (i = 0U; (i < (USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT)) && (cdc_acm_round_gone() == 0U); i++) {
			if (cdc_acm_loopback_xfer() == RTK_SUCCESS) {
				pass++;
				miss = 0U;
			} else {
				miss++;
				if (miss >= USBH_CDC_ACM_MISS_MAX) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "%u fails in a row, end cycle\n", miss);
					break;
				}
			}
		}
		/* Failed transfers, and those a cycle given up never ran */
		*fail += (USBH_CDC_ACM_ROUNDS_PER_OPEN * USBH_CDC_ACM_LOOPBACK_CNT) - pass;
#endif
	}

	ret = cdc_acm_port_close();
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Close fail: %d\n", ret);
		(*fail)++;
	}

	return pass;
}

#if USBH_CDC_ACM_HOT_PLUG_TEST
static void example_usbh_cdc_acm_hotplug_thread(void *param)
{
	int ret = 0;
	u8 fatal = 0U;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* The USB OTG ISR is delivered on CPU0: the GIC pins every SPI to core 0
	   (ITARGETSR is written to 0x01010101 in arm_gic.c gic_dist_init). Pinning
	   the hotplug/deinit thread to CPU0 puts it on the same core as the ISR, so
	   the local interrupt disables inside the teardown are meaningful again. The
	   worker threads stay unaffined: a pending teardown is excluded from them by
	   cdc_acm_state_mutex, not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		if (rtos_sema_take(cdc_acm_detach_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (cdc_acm_app.quit != 0U) {
				/* Stop requested: the stack is still up, example_usbh_cdc_acm_stop() tears it down */
				break;
			}
			rtos_time_delay_ms(100);

			/* Announce the teardown BEFORE contending for the lock, so a worker
			   inside a transfer loop gives up its round instead of re-taking the
			   lock between its own retries and starving this thread out. */
			cdc_acm_teardown = 1U;

			rtos_mutex_take(cdc_acm_state_mutex, RTOS_MAX_TIMEOUT);
			/* Close the gate under the lock: no class API call is in flight here,
			   and any later one gives up on the cleared flag. */
			cdc_acm_stack_ready = 0U;

			/* Clear the setup flag here rather than relying on the DISCONNECTED
			   message: the class is about to be torn down, and a stale 1 left
			   over from this session would make cdc_acm_wait_ready() return
			   immediately after the re-init, before the new device has actually
			   been set up. */
			cdc_acm_is_ready = 0;

			usbh_stop();
			usbh_cdc_acm_deinit();
			usbh_deinit();
			rtos_mutex_give(cdc_acm_state_mutex);

			rtos_time_delay_ms(10);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());

			if (cdc_acm_app.quit != 0U) {
				/* Stop requested: leave the stack down, stack_ready tells stop it is gone */
				break;
			}

			rtos_mutex_take(cdc_acm_state_mutex, RTOS_MAX_TIMEOUT);

			ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
			if (ret != RTK_SUCCESS) {
				rtos_mutex_give(cdc_acm_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Init USBH fail\n");
				fatal = 1U;
				break;
			}

			ret = usbh_cdc_acm_init(&cdc_acm_usr_cb, &cdc_acm_class_cfg);
			if (ret != RTK_SUCCESS) {
				usbh_deinit();
				rtos_mutex_give(cdc_acm_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Init CDC ACM fail\n");
				fatal = 1U;
				break;
			}

			/* Re-arm USB TRX after the re-init. */
			ret = usbh_start();
			if (ret != RTK_SUCCESS) {
				usbh_cdc_acm_deinit();
				usbh_deinit();
				rtos_mutex_give(cdc_acm_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Start USBH fail\n");
				fatal = 1U;
				break;
			}

			/* Open the gate as the very last step, so no worker runs against a
			   half-rebuilt stack. Clear teardown only after ready is set, or a
			   worker could slip through seeing neither flag. */
			cdc_acm_stack_ready = 1U;
			cdc_acm_teardown = 0U;
			rtos_mutex_give(cdc_acm_state_mutex);

			RTK_LOGS(TAG, RTK_LOG_INFO, "Reinit done\n");
		}
	}

	if (fatal != 0U) {
		/* A re-init failed: the stack is gone for good (stack_ready stays 0) */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exit\n");
		if (usb_app_ctx_claim_stop(&cdc_acm_app) != 0U) {
			/* No stop is in flight: this thread finishes the teardown on its own */
			cdc_acm_wake_workers();
			if (usb_app_ctx_join(&cdc_acm_app, 1U) != RTK_SUCCESS) {
				/* The test thread may still touch the shared objects: leak them */
				rtos_task_delete(NULL);
			}
			cdc_acm_free_resource();
			usb_app_ctx_end(&cdc_acm_app);
			rtos_task_delete(NULL);
		}
	}
	usb_app_ctx_leave(&cdc_acm_app);
	rtos_task_delete(NULL);
}
#endif

/**
  * @brief  Long run on one enumerated device: open, loopback rounds, close, and again until it is gone
  * @retval None
  */
static void cdc_acm_longrun(void)
{
	u32 pass;
	u32 fail;
	u32 bad_cycles = 0U;

	if (cdc_acm_wait_ready() != RTK_SUCCESS) {
		return;
	}

	/* A new device, or a rebuilt stack: nothing of the last session is armed any more */
	cdc_acm_tx_pending = 0U;
	cdc_acm_rx_pending = 0U;
	RTK_LOGS(TAG, RTK_LOG_INFO, "Long run start, %u x %u x %uB per open\n", USBH_CDC_ACM_ROUNDS_PER_OPEN, USBH_CDC_ACM_LOOPBACK_CNT,
			 USBH_CDC_ACM_LOOPBACK_BUF_SIZE);

	while (cdc_acm_round_gone() == 0U) {
		fail = 0U;
		pass = cdc_acm_cycle(cdc_acm_total_cycle, &fail);
		if (cdc_acm_round_gone() != 0U) {
			/* Cut short by an unplug or a stop: not a verdict on the device */
			break;
		}
		cdc_acm_total_cycle++;
		cdc_acm_total_pass += pass;
		cdc_acm_total_fail += fail;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Cycle %u %s: pass %u fail %u, total pass %u fail %u, heap 0x%x\n", cdc_acm_total_cycle,
				 (fail == 0U) ? "PASS" : "FAIL", pass, fail, cdc_acm_total_pass, cdc_acm_total_fail, rtos_mem_get_free_heap_size());

		bad_cycles = (pass == 0U) ? (bad_cycles + 1U) : 0U;
		if (bad_cycles >= USBH_CDC_ACM_REBUILD_FAIL_CYCLES) {
#if USBH_CDC_ACM_HOT_PLUG_TEST
			/* The device is still attached but moves no data: rebuild the stack, which resets the
			   controller and enumerates the device afresh as a replug would. Its setup starts the next run. */
			RTK_LOGS(TAG, RTK_LOG_WARN, "No data in %u cycles, rebuild stack\n", bad_cycles);
			rtos_sema_give(cdc_acm_detach_sema);
			break;
#else
			bad_cycles = 0U;
#endif
		}
		rtos_time_delay_ms(USBH_CDC_ACM_REOPEN_DELAY_MS);
	}
}

/**
  * @brief  Test thread: one long run per enumerated device until quit
  * @param  param: Unused
  * @retval None
  */
static void example_usbh_cdc_acm_test_thread(void *param)
{
	UNUSED(param);

	/* One long run per enumerated device, until a stop or a fatal stack.
	   The wait is unbounded and blocking, so no device plugged in costs no CPU;
	   the teardown owner gives the sema to wake this thread. A count left by a
	   device that was unplugged right after setup just yields a run that sees
	   the device gone and returns at once. */
	RTK_LOGS(TAG, RTK_LOG_INFO, "Wait for device attach\n");
	for (;;) {
		rtos_sema_take(cdc_acm_ready_sema, RTOS_SEMA_MAX_COUNT);
		if (cdc_acm_app.quit != 0U) {
			break;
		}
		cdc_acm_round_session = cdc_acm_session;

		cdc_acm_longrun();
		if (cdc_acm_app.quit != 0U) {
			break;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "Long run end, wait for device re-attach\n");
	}

	usb_app_ctx_leave(&cdc_acm_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Bring the stack and the worker threads up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int cdc_acm_start(void)
{
	int ret;
	u32 workers = 0U;
	rtos_task_t task;

	ret = usb_app_ctx_begin(&cdc_acm_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	cdc_acm_teardown = 0U;
	cdc_acm_is_ready = 0;
	cdc_acm_total_cycle = 0U;
	cdc_acm_total_pass = 0U;
	cdc_acm_total_fail = 0U;

	ret = rtos_mutex_create(&cdc_acm_state_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create state mutex fail\n");
		goto error_exit;
	}

	ret = rtos_sema_create(&cdc_acm_detach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&cdc_acm_ready_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}
#if USBH_CDC_ACM_TP_TEST
	ret = rtos_sema_create(&cdc_acm_worker_exit_sema, 0U, 2U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}
#endif

	ret = rtos_sema_create(&cdc_acm_receive_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&cdc_acm_send_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}
#ifdef CONFIG_USBH_CDC_ACM_NOTIFY
	ret = rtos_sema_create(&cdc_acm_notify_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}
#endif
	ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = usbh_cdc_acm_init(&cdc_acm_usr_cb, &cdc_acm_class_cfg);
	if (ret != RTK_SUCCESS) {
		usbh_deinit();
		goto error_exit;
	}

	/* All class drivers registered; start USB TRX so enumeration can run. */
	ret = usbh_start();
	if (ret != RTK_SUCCESS) {
		usbh_cdc_acm_deinit();
		usbh_deinit();
		goto error_exit;
	}

	/* The stack is fully up: allow the worker threads to call the class API. */
	cdc_acm_stack_ready = 1U;

	ret = rtos_task_create(&task, "usbh_acm_test_thread", example_usbh_cdc_acm_test_thread, NULL,
						   USBH_CDC_ACM_TEST_THREAD_STACK_SIZE, USBH_CDC_ACM_TEST_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		goto exit_create_task_fail;
	}
	workers++;

#if USBH_CDC_ACM_HOT_PLUG_TEST
	/* Created last: it owns the stack once running, so nothing after it can fail */
	ret = rtos_task_create(&task, "usbh_acm_hotplug_thread",
						   example_usbh_cdc_acm_hotplug_thread, NULL,
						   USBH_CDC_ACM_HOTPLUG_THREAD_STACK_SIZE, USBH_CDC_ACM_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		goto exit_create_task_fail;
	}
#endif

	return RTK_SUCCESS;

exit_create_task_fail:
	/* Wake and join the workers already running before the stack goes away */
	cdc_acm_app.quit = 1U;
	cdc_acm_wake_workers();
	if (usb_app_ctx_join(&cdc_acm_app, workers) != RTK_SUCCESS) {
		/* A worker may still run on the stack: keep it, the app stays not idle */
		cdc_acm_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}
	cdc_acm_stack_deinit();

error_exit:
	cdc_acm_free_resource();
	usb_app_ctx_end(&cdc_acm_app);
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH CDC ACM demo aborted\n");

	return ret;
}

static void example_usbh_cdc_acm_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbh_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	cdc_acm_start();
	rtos_task_delete(NULL);
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the CDC ACM host, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_cdc_acm_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH CDC ACM demo start\n");

	return cdc_acm_start();
}

/**
  * @brief  Stop the CDC ACM host and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbh_cdc_acm_stop(void)
{
	if (usb_app_ctx_claim_stop(&cdc_acm_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&cdc_acm_app);
	}

	cdc_acm_wake_workers();
	if (usb_app_ctx_join(&cdc_acm_app, 1U + USBH_CDC_ACM_HOT_PLUG_TEST) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone: this caller is the only one left on the stack */
	cdc_acm_stack_deinit();
	cdc_acm_free_resource();
	usb_app_ctx_end(&cdc_acm_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH CDC ACM demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Example entry: start the CDC ACM host from its own thread
  * @retval None
  */
void example_usbh_cdc_acm(void)
{
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH CDC ACM demo start\n");

	ret = rtos_task_create(&task, "usbh_acm_thread", example_usbh_cdc_acm_thread, NULL,
						   USBH_CDC_ACM_INIT_THREAD_STACK_SIZE, USBH_CDC_ACM_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH CDC ACM thread fail\n");
	}
}
