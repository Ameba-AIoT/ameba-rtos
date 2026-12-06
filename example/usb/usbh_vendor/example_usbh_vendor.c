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
#include "usbh_vendor.h"
#include "usb_app.h"
#include "example_usbh_vendor.h"

/* Private defines -----------------------------------------------------------*/

#define USBH_VENDOR_HOT_PLUG_TEST                  1/* Hot plug / memory leak test */

/* Service intervals moved by one ISOC run; runs are re-armed back to back until detach or stop */
#define USBH_VENDOR_ISOC_RUN_CNT                   100U
#define USBH_VENDOR_ISOC_DONE_TIMEOUT_MS           2000U

/* Statistics log period: normal, and when any test failed since the last print */
#define USBH_VENDOR_STAT_PERIOD_MS                 5000U
#define USBH_VENDOR_STAT_ERR_PERIOD_MS             1000U
/* Slice of the ISOC done wait, so the statistics are printed on time during a run */
#define USBH_VENDOR_STAT_POLL_MS                   100U
/* Back-off after a start failure (e.g. pipe still busy with a timed out transfer), so a
   persistent failure does not spin the CPU */
#define USBH_VENDOR_RETRY_DELAY_MS                 100U
/* Errors of one test type logged one by one per statistics period, the rest are only counted */
#define USBH_VENDOR_ERR_LOG_MAX                    3U

/* Poll interval and budget of the "wait until the class is set up" helper.
   Polling rather than blocking on a sema because the setup flag is a level the
   test loops keep re-checking as their session gate, not a one-shot edge. The
   delay keeps the wait off the CPU, which matters under SMP: a tight spin here
   can starve the core the USB main task runs on. */
#define USBH_VENDOR_READY_POLL_MS                  10U
#define USBH_VENDOR_READY_TIMEOUT_MS               10000U

/* Budget for one BULK/INTR transfer completion callback. Bounded rather than
   RTOS_SEMA_MAX_COUNT so a device unplugged mid-transfer, which therefore never
   completes it, does not park the caller forever. */
#define USBH_VENDOR_XFER_TIMEOUT_MS                2000U

#define USBH_VENDOR_BULK_LOOPBACK_BUF_SIZE         512
#define USBH_VENDOR_INTR_LOOPBACK_BUF_SIZE         1024
#define USBH_VENDOR_ISOC_TEST_BUF_SIZE             1024

// Thread priorities
#define USBH_VENDOR_INIT_THREAD_PRIORITY                  1U
#define USBH_VENDOR_MAIN_TASK_PRIORITY                    3U
#define USBH_VENDOR_HOTPLUG_THREAD_PRIORITY               6U
#define USBH_VENDOR_TEST_THREAD_PRIORITY                  5U
// Thread stack sizes
#define USBH_VENDOR_INIT_THREAD_STACK_SIZE                  (1024U * 2)
#define USBH_VENDOR_MAIN_TASK_STACK_SIZE                    1024U
#define USBH_VENDOR_HOTPLUG_THREAD_STACK_SIZE               (1024U * 2)
#define USBH_VENDOR_TEST_THREAD_STACK_SIZE                  (1024U * 2)

/* Private types -------------------------------------------------------------*/

/* Test types, also the index of vendor_stat[]; the loopback ones come first and index vendor_loopback[] */
enum {
	VENDOR_STAT_BULK = 0,
	VENDOR_STAT_INTR,
	VENDOR_STAT_ISOC,
	VENDOR_STAT_NUM,
	VENDOR_LOOPBACK_NUM = VENDOR_STAT_ISOC,
};

/* Result of one test round; a failure kind minus 1 indexes vendor_stat_t::err[] */
enum {
	VENDOR_RES_OK = 0,
	VENDOR_RES_DATA,        /* Loopback data mismatch */
	VENDOR_RES_TIMEOUT,     /* Completion not reported in time */
	VENDOR_RES_START,       /* Transfer start refused */
	VENDOR_RES_ABORT,       /* Detach or stop: the session ends, the round is not counted */
};

/* Counters of one test type for the current attach. Written by the thread running that test only,
   read by the test thread to print them. */
typedef struct {
	u32 total;              /* Rounds (ISOC: runs) finished */
	u32 ok;                 /* Rounds passed */
	u32 fail;               /* Rounds failed, sum of err[] */
	u32 err[VENDOR_RES_START]; /* Failed rounds per kind: mismatch, timeout, start fail */
	u32 fail_shown;         /* fail at the last print: a difference means an error since then */
} vendor_stat_t;

/* One BULK/INTR loopback test, both run by the same code */
typedef struct {
	int (*transmit)(u8 *buf, u32 len);
	int (*receive)(u8 *buf, u32 len);
	rtos_sema_t *send_sema;
	rtos_sema_t *receive_sema;
	__IO int *rx_len;       /* IN byte count collected by vendor_cb_received() */
	u8 *tx_buf;
	u8 *rx_buf;
	u32 len;
	u8 stat_idx;
} vendor_loopback_t;

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static void vendor_cb_attached(void);
static void vendor_cb_detached(void);
static void vendor_cb_setup(void);
static void vendor_cb_process(usb_host_t *host, u8 msg);
static void vendor_cb_transmitted(u8 ep_type);
static void vendor_cb_received(u8 ep_type, u8 *buf, u32 len, int status);
static int vendor_lock_stack(void);
static void vendor_unlock_stack(void);
static void vendor_drain_sema(rtos_sema_t sema);
static int vendor_wait_ready(void);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "VND";

static u8 vendor_bulk_loopback_tx_buf[USBH_VENDOR_BULK_LOOPBACK_BUF_SIZE] USB_DMA_ALIGNED;
static u8 vendor_bulk_loopback_rx_buf[USBH_VENDOR_BULK_LOOPBACK_BUF_SIZE] USB_DMA_ALIGNED;
static u8 vendor_intr_loopback_tx_buf[USBH_VENDOR_INTR_LOOPBACK_BUF_SIZE] USB_DMA_ALIGNED;
static u8 vendor_intr_loopback_rx_buf[USBH_VENDOR_INTR_LOOPBACK_BUF_SIZE] USB_DMA_ALIGNED;
static u8 vendor_isoc_tx_buf[USBH_VENDOR_ISOC_TEST_BUF_SIZE] USB_DMA_ALIGNED;
static u8 vendor_isoc_rx_buf[USBH_VENDOR_ISOC_TEST_BUF_SIZE] USB_DMA_ALIGNED;

static rtos_sema_t vendor_detach_sema;
static rtos_sema_t vendor_attach_sema;
static rtos_sema_t vendor_bulk_receive_sema;
static rtos_sema_t vendor_bulk_send_sema;
static rtos_sema_t vendor_intr_receive_sema;
static rtos_sema_t vendor_intr_send_sema;
static rtos_sema_t vendor_isoc_txdone_sema;
static rtos_sema_t vendor_isoc_rxdone_sema;
static rtos_sema_t vendor_done_sema;

static __IO int vendor_is_ready = 0;
static __IO int vendor_bulk_total_rx_len = 0;
static __IO int vendor_intr_total_rx_len = 0;

/* Bumped by the detach callback, its only writer. A test thread compares it with the value of
   its own session, so a device re-plugged while it sleeps in a transfer wait, which sets
   vendor_is_ready again, can not keep it running into the next session. */
static volatile u32 vendor_session;
/* vendor_session of the running test session, set before its test threads are created */
static volatile u32 vendor_round_session;

static const char *const vendor_stat_name[VENDOR_STAT_NUM] = {"BULK", "INTR", "ISOC"};
static vendor_stat_t vendor_stat[VENDOR_STAT_NUM];
/* Time of the last statistics print, only used by the test thread */
static u32 vendor_stat_last_ms;

static const vendor_loopback_t vendor_loopback[VENDOR_LOOPBACK_NUM] = {
	{
		.transmit = usbh_vendor_bulk_transmit,
		.receive = usbh_vendor_bulk_receive,
		.send_sema = &vendor_bulk_send_sema,
		.receive_sema = &vendor_bulk_receive_sema,
		.rx_len = &vendor_bulk_total_rx_len,
		.tx_buf = vendor_bulk_loopback_tx_buf,
		.rx_buf = vendor_bulk_loopback_rx_buf,
		.len = USBH_VENDOR_BULK_LOOPBACK_BUF_SIZE,
		.stat_idx = VENDOR_STAT_BULK,
	},
	{
		.transmit = usbh_vendor_intr_transmit,
		.receive = usbh_vendor_intr_receive,
		.send_sema = &vendor_intr_send_sema,
		.receive_sema = &vendor_intr_receive_sema,
		.rx_len = &vendor_intr_total_rx_len,
		.tx_buf = vendor_intr_loopback_tx_buf,
		.rx_buf = vendor_intr_loopback_rx_buf,
		.len = USBH_VENDOR_INTR_LOOPBACK_BUF_SIZE,
		.stat_idx = VENDOR_STAT_INTR,
	},
};

/* Serializes every class API call of the three test threads against the hotplug
   thread's deinit/reinit. usbh_vendor_deinit() closes all pipes and frees the
   per-xfer buffers, and usbh_deinit() memset()s the whole host handle; the class
   API only checks its own state on entry, so under SMP a test thread on core 1
   can be past that check and inside usbh_xfer_submit() while core 0 frees the very
   tables it walks. The test threads must be excluded by lock, not by core.
   One lock for all three directions: arming a transfer is short, and the wait for
   the completion callback is deliberately left outside the lock.
   Created by the start entry and deleted by the stop owner once every thread is
   joined. vendor_stack_ready is the gate that keeps callers off the stack. */
static rtos_mutex_t vendor_state_mutex = NULL;

/* 1: usbh_init() and usbh_vendor_init() are both done and the class API may be
   called. Cleared before any teardown, so a non-zero value also implies
   vendor_state_mutex is valid. */
static volatile u8 vendor_stack_ready = 0;

/* Start/stop state. Workers joined through it: the test thread (which joins its
   bulk/intr test threads through vendor_done_sema) and the hotplug thread.
   vendor_app.quit tells every thread to leave, set by whoever owns the stop:
   example_usbh_vendor_stop(), or a worker that found the stack dead. */
static usb_app_ctx_t vendor_app;

/* Number of workers joined through vendor_app, counted before each is created */
static volatile u32 vendor_workers;

static const usbh_config_t usbh_cfg = {
	.speed = USB_SPEED_HIGH,
	.ext_intr_enable = USBH_SOF_INTR,
	.isr_priority = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_VENDOR_MAIN_TASK_STACK_SIZE,
	.main_task_priority = USBH_VENDOR_MAIN_TASK_PRIORITY,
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

static const usbh_vendor_cb_t vendor_usr_cb = {
	.attached = vendor_cb_attached,
	.detached = vendor_cb_detached,
	.setup = vendor_cb_setup,
	.transmitted = vendor_cb_transmitted,
	.received  = vendor_cb_received,
};

static const usbh_cb_t usbh_usr_cb = {
	.event = vendor_cb_process
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Take the stack lock if the class API may be called right now
  * @note   Gates on vendor_stack_ready BEFORE touching the mutex: the handle is
  *         still NULL if the example never started, and the flag is already
  *         cleared if a teardown is pending, a stop is requested or the stack is gone. A
  *         hotplug right after this check is harmless - the mutex stays valid and
  *         the re-check under it catches the loss.
  * @retval RTK_SUCCESS when the lock is held and the stack is usable, -RTK_ERR_IO when
  *         the caller must give up without unlocking
  */
static int vendor_lock_stack(void)
{
	if ((vendor_stack_ready == 0U) || (vendor_app.quit != 0U)) {
		return -RTK_ERR_IO;
	}

	rtos_mutex_take(vendor_state_mutex, RTOS_MAX_TIMEOUT);

	if ((vendor_stack_ready == 0U) || (vendor_app.quit != 0U)) {
		/* Lost the race against a teardown */
		rtos_mutex_give(vendor_state_mutex);
		return -RTK_ERR_IO;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Release the stack lock taken by vendor_lock_stack()
  * @note   The lock deliberately does NOT cover the wait for the completion
  *         callback that follows a transmit/receive: the callback never arrives
  *         for a device that was just unplugged, so holding the lock across it
  *         would block the hotplug thread for the whole transfer budget.
  * @retval None
  */
static void vendor_unlock_stack(void)
{
	rtos_mutex_give(vendor_state_mutex);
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
static void vendor_drain_sema(rtos_sema_t sema)
{
	while (rtos_sema_take(sema, 0) == RTK_SUCCESS) {
	}
}

/**
  * @brief  Wait until the class driver has finished its setup phase
  * @note   Bounded, and aborts early on a stop, so a test can not hang
  *         when no device is ever plugged in or the stack failed to come back.
  * @retval RTK_SUCCESS once the class is set up, -RTK_ERR_TIMEOUT on expiry or stop
  */
static int vendor_wait_ready(void)
{
	u32 waited = 0U;

	while (waited < USBH_VENDOR_READY_TIMEOUT_MS) {
		if (vendor_app.quit != 0U) {
			return -RTK_ERR_TIMEOUT;
		}
		if ((vendor_is_ready != 0) && (vendor_stack_ready != 0U)) {
			rtos_time_delay_ms(USBH_VENDOR_READY_POLL_MS);
			return RTK_SUCCESS;
		}
		rtos_time_delay_ms(USBH_VENDOR_READY_POLL_MS);
		waited += USBH_VENDOR_READY_POLL_MS;
	}

	RTK_LOGS(TAG, RTK_LOG_ERROR, "Wait ready timeout\n");
	return -RTK_ERR_TIMEOUT;
}

/**
  * @brief  Vendor attach callback
  */
static void vendor_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACH\n");
	rtos_sema_give(vendor_attach_sema);
}

/**
  * @brief  Vendor detach callback
  */
static void vendor_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DETACH\n");
	/* Ends the running test session, see vendor_session */
	vendor_session++;
#if USBH_VENDOR_HOT_PLUG_TEST
	rtos_sema_give(vendor_detach_sema);
#endif
}

/**
  * @brief  Vendor setup callback
  */
static void vendor_cb_setup(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "SETUP\n");
	vendor_is_ready = 1;
}

/**
  * @brief  Vendor receive callback
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  ep_type: Endpoint type
  * @param  buf: RX buffer
  * @param  len: RX data length (in bytes)
  * @param  status: Transfer status
  */
static void vendor_cb_received(u8 ep_type, u8 *buf, u32 len, int status)
{
	UNUSED(buf);
	u16 vendor_bulk_in_mps = usbh_vendor_get_bulk_ep_mps();
	u16 vendor_intr_in_mps = usbh_vendor_get_intr_ep_mps();

	switch (ep_type) {
	case USB_CH_EP_TYPE_BULK:
		if (status == RTK_SUCCESS) {
			vendor_bulk_total_rx_len += len;
			//ZLP or short packet
			if ((len == 0) || (len % vendor_bulk_in_mps)
				|| ((len % vendor_bulk_in_mps == 0) && (len < USBH_VENDOR_BULK_LOOPBACK_BUF_SIZE))
				|| (vendor_bulk_total_rx_len > USBH_VENDOR_BULK_LOOPBACK_BUF_SIZE)) {
				vendor_bulk_total_rx_len = 0;
				rtos_sema_give(vendor_bulk_receive_sema);
			}
		}
		break;
	case USB_CH_EP_TYPE_INTR:
		if (status == RTK_SUCCESS) {
			vendor_intr_total_rx_len += len;

			//transaction size > 0 and short packet
			if (((len < vendor_intr_in_mps) && (vendor_intr_total_rx_len > 0))
				|| (vendor_intr_total_rx_len >= USBH_VENDOR_INTR_LOOPBACK_BUF_SIZE)) { //
				vendor_intr_total_rx_len = 0;
				rtos_sema_give(vendor_intr_receive_sema);
			}
		} else {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%d RX fail: %d\n", ep_type, status);
		}

		break;
	case USB_CH_EP_TYPE_ISOC:
		rtos_sema_give(vendor_isoc_rxdone_sema);
		break;
	default:
		break;
	}
}

/**
  * @brief  Vendor transmit complete callback
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  ep_type: Endpoint type
  */
static void vendor_cb_transmitted(u8 ep_type)
{
	switch (ep_type) {
	case USB_CH_EP_TYPE_BULK:
		rtos_sema_give(vendor_bulk_send_sema);
		break;
	case USB_CH_EP_TYPE_INTR:
		rtos_sema_give(vendor_intr_send_sema);
		break;
	case USB_CH_EP_TYPE_ISOC:
		rtos_sema_give(vendor_isoc_txdone_sema);
		break;
	default:
		break;
	}
}

/**
  * @brief  Check that the test session started for the current attach may go on
  * @note   Ends on a stop, a detach (setup flag cleared by the host task) and a teardown (gate
  *         closed by the hotplug thread). The session number also ends it when the device was
  *         re-plugged during a transfer wait, which already set the setup flag again.
  * @retval 1 while the session goes on, 0 once it has to end
  */
static int vendor_session_alive(void)
{
	return (vendor_app.quit == 0U) && (vendor_is_ready != 0) && (vendor_stack_ready != 0U) &&
		   (vendor_session == vendor_round_session);
}

/**
  * @brief  Account one finished round and log its error, if any
  * @note   Called by the thread running the test only. At continuous rate a persistent failure
  *         would flood the console, so only the first USBH_VENDOR_ERR_LOG_MAX errors of a type
  *         since the last statistics print are logged one by one; the statistics count them all.
  * @param  idx: Test type, VENDOR_STAT_xxx
  * @param  res: Round result, VENDOR_RES_xxx but VENDOR_RES_ABORT
  * @param  stage: "TX" or "RX", the direction that failed
  * @param  detail: Mismatched bytes for VENDOR_RES_DATA, the error code for VENDOR_RES_START
  * @retval None
  */
static void vendor_stat_add(u8 idx, int res, const char *stage, int detail)
{
	vendor_stat_t *stat = &vendor_stat[idx];
	const char *name = vendor_stat_name[idx];
	u32 round = stat->total;

	stat->total++;
	if (res == VENDOR_RES_OK) {
		stat->ok++;
		return;
	}

	stat->fail++;
	stat->err[res - 1]++;
	if ((stat->fail - stat->fail_shown) > USBH_VENDOR_ERR_LOG_MAX) {
		return;
	}

	if (res == VENDOR_RES_DATA) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s mismatch @%u: %d bad\n", name, round, detail);
	} else if (res == VENDOR_RES_TIMEOUT) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s %s timeout @%u\n", name, stage, round);
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s %s start fail @%u: %d\n", name, stage, round, detail);
	}
}

/**
  * @brief  Print one statistics line per test type
  * @note   Task context only. The counters are written by the threads running the tests
  *         without a lock, so a line taken during a round may be off by that round; the final
  *         summary, printed once every test has ended, is exact. The rate is ok / total in 0.1 percent,
  *         scaled down by shifts instead of a 64-bit division, and never rounded up to 100.0 while a round failed.
  * @retval None
  */
static void vendor_stat_print(void)
{
	vendor_stat_t *stat;
	u32 total;
	u32 ok;
	u32 fail;
	u32 num;
	u32 den;
	u32 permille;
	u8 i;

	for (i = 0U; i < VENDOR_STAT_NUM; i++) {
		stat = &vendor_stat[i];
		ok = stat->ok;
		fail = stat->fail;
		total = stat->total;
		num = ok;
		den = total;
		/* num * 1000 must fit in 32 bits */
		while (den > (0xFFFFFFFFU / 1000U)) {
			den >>= 1;
			num >>= 1;
		}
		permille = (den != 0U) ? ((num * 1000U) / den) : 0U;
		if ((permille == 1000U) && (fail != 0U)) {
			permille = 999U;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "%s rnd %u ok %u fail %u (sub %u mis %u to %u) %u.%u%%\n", vendor_stat_name[i], total, ok, fail,
				 stat->err[VENDOR_RES_START - 1], stat->err[VENDOR_RES_DATA - 1], stat->err[VENDOR_RES_TIMEOUT - 1], permille / 10U, permille % 10U);
		stat->fail_shown = fail;
	}
}

/**
  * @brief  Print the statistics once their period is over
  * @note   Task context only, called by the test thread between and during its ISOC runs. The
  *         period drops from USBH_VENDOR_STAT_PERIOD_MS to USBH_VENDOR_STAT_ERR_PERIOD_MS when
  *         any test failed since the last print.
  * @retval None
  */
static void vendor_stat_poll(void)
{
	u32 now = rtos_time_get_current_system_time_ms();
	u32 period = USBH_VENDOR_STAT_PERIOD_MS;
	u8 i;

	for (i = 0U; i < VENDOR_STAT_NUM; i++) {
		if (vendor_stat[i].fail != vendor_stat[i].fail_shown) {
			period = USBH_VENDOR_STAT_ERR_PERIOD_MS;
		}
	}

	if ((now - vendor_stat_last_ms) >= period) {
		vendor_stat_print();
		vendor_stat_last_ms = now;
	}
}

/**
  * @brief  Count the RX bytes that differ from a pattern
  * @param  lb: Loopback test
  * @param  pattern: Expected byte value
  * @retval Number of mismatched bytes
  */
static int vendor_loopback_check(const vendor_loopback_t *lb, u8 pattern)
{
	int bad = 0;
	u32 i;

	for (i = 0U; i < lb->len; i++) {
		if (lb->rx_buf[i] != pattern) {
			bad++;
		}
	}

	return bad;
}

/**
  * @brief  Arm the IN transfer that receives the reply of the current round
  * @note   An IN transfer whose wait timed out stays armed in the class (rx_armed 1) and takes
  *         the next reply: the class refuses a second one as busy, so that one is waited for
  *         instead, and the RX state it may still write is left alone.
  * @param  lb: Loopback test
  * @param  rx_armed: 1 while an IN transfer of an earlier round may still be armed
  * @retval RTK_SUCCESS when a transfer is armed for the reply, -RTK_ERR_IO on detach or stop,
  *         else the start error
  */
static int vendor_loopback_arm_rx(const vendor_loopback_t *lb, u8 *rx_armed)
{
	int ret;

	if (vendor_lock_stack() != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	if (*rx_armed == 0U) {
		vendor_drain_sema(*lb->receive_sema);
		*lb->rx_len = 0;
		memset((void *)lb->rx_buf, 0, lb->len);
	}
	ret = lb->receive(lb->rx_buf, lb->len);
	vendor_unlock_stack();

	if (ret == -RTK_ERR_BUSY) {
		/* Still armed from an earlier round, or re-armed just as its late reply came in */
		*rx_armed = 1U;
		ret = RTK_SUCCESS;
	}

	return ret;
}

/**
  * @brief  Run one BULK/INTR loopback round: send a pattern, read it back and compare
  * @note   After a timeout the device may still deliver the reply of the failed round, which
  *         carries the previous pattern. Such a stale reply is dropped once and the reply of
  *         this round is received again, so one lost transfer does not leave every following
  *         round one reply behind. Only after a failed round: a device echoing old data after
  *         a good round is a real mismatch.
  * @param  lb: Loopback test
  * @param  pattern: Byte value filling the round, the round index
  * @param  stale_ok: 1 if the previous round failed, so a stale reply may be dropped
  * @param  rx_armed: 1 while an IN transfer of an earlier round may still be armed
  * @param  stage: Set to the direction that failed
  * @param  detail: Set to the mismatched byte count or the start error code
  * @retval VENDOR_RES_xxx
  */
static int vendor_loopback_round(const vendor_loopback_t *lb, u8 pattern, u8 stale_ok, u8 *rx_armed, const char **stage, int *detail)
{
	int ret;
	u8 got = 0U;

	if (vendor_session_alive() == 0) {
		return VENDOR_RES_ABORT;
	}

	memset((void *)lb->tx_buf, pattern, lb->len);

	/* Arm under the lock, then release it before waiting for the completion callback: the
	   callback never comes for a device that was just unplugged, and the hotplug thread must
	   not be blocked that long. */
	*stage = "TX";
	if (vendor_lock_stack() != RTK_SUCCESS) {
		return VENDOR_RES_ABORT;
	}
	vendor_drain_sema(*lb->send_sema);
	ret = lb->transmit(lb->tx_buf, lb->len);
	vendor_unlock_stack();
	if (ret != RTK_SUCCESS) {
		*detail = ret;
		return VENDOR_RES_START;
	}

	if (rtos_sema_take(*lb->send_sema, USBH_VENDOR_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
		return VENDOR_RES_TIMEOUT;
	}
	if (vendor_session_alive() == 0) {
		/* Woken by a stop, or the device is gone */
		return VENDOR_RES_ABORT;
	}

	*stage = "RX";
	if ((*rx_armed != 0U) && (rtos_sema_take(*lb->receive_sema, 0) == RTK_SUCCESS)) {
		/* The IN transfer left armed by an earlier round is done already: judge its reply */
		*rx_armed = 0U;
		got = 1U;
	}

	for (;;) {
		if (got == 0U) {
			ret = vendor_loopback_arm_rx(lb, rx_armed);
			if (ret == -RTK_ERR_IO) {
				return VENDOR_RES_ABORT;
			}
			if (ret != RTK_SUCCESS) {
				*detail = ret;
				return VENDOR_RES_START;
			}

			if (rtos_sema_take(*lb->receive_sema, USBH_VENDOR_XFER_TIMEOUT_MS) != RTK_SUCCESS) {
				*rx_armed = 1U;
				return VENDOR_RES_TIMEOUT;
			}
			*rx_armed = 0U;
		}
		got = 0U;

		if (vendor_session_alive() == 0) {
			/* Woken by a stop, the buffer holds no reply */
			return VENDOR_RES_ABORT;
		}
		if ((stale_ok == 0U) || (vendor_loopback_check(lb, (u8)(pattern - 1U)) != 0)) {
			break;
		}
		/* Stale reply of the previous, failed round: receive the one of this round */
		stale_ok = 0U;
	}

	ret = vendor_loopback_check(lb, pattern);
	if (ret != 0) {
		*detail = ret;
		return VENDOR_RES_DATA;
	}

	return VENDOR_RES_OK;
}

/**
  * @brief  BULK/INTR loopback thread: runs rounds back to back until detach or stop
  * @note   An error only fails its round, the next round starts right away (after a short
  *         back-off for a start failure). Gives vendor_done_sema once on leaving.
  * @param  param: Loopback test, const vendor_loopback_t *
  * @retval None
  */
static void example_usbh_vendor_loopback_thread(void *param)
{
	const vendor_loopback_t *lb = (const vendor_loopback_t *)param;
	const char *stage = "";
	int detail = 0;
	int res = VENDOR_RES_OK;
	u8 rx_armed = 0U;

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s loopback start, size %u\n", vendor_stat_name[lb->stat_idx], lb->len);

	for (;;) {
		/* The round index doubles as the data pattern */
		res = vendor_loopback_round(lb, (u8)(vendor_stat[lb->stat_idx].total & 0xFFU), (u8)(res != VENDOR_RES_OK), &rx_armed, &stage, &detail);
		/* A failure caused by a detach or a stop is not a test error */
		if ((res == VENDOR_RES_ABORT) || (vendor_session_alive() == 0)) {
			break;
		}
		vendor_stat_add(lb->stat_idx, res, stage, detail);
		if (res == VENDOR_RES_START) {
			rtos_time_delay_ms(USBH_VENDOR_RETRY_DELAY_MS);
		}
	}

	/* Every exit must release the counter: vendor_test_round() waits for one give per started
	   thread and would otherwise never finish. */
	rtos_sema_give(vendor_done_sema);
	rtos_task_delete(NULL);
}

/**
  * @brief  Wait for one ISOC done signal, printing the statistics meanwhile
  * @note   ISOC has no handshake or retry, so the done signal only arrives once the loop count,
  *         one service interval each, is exhausted; a device unplugged mid run never finishes the loop, so the
  *         wait is bounded and also gives up as soon as the session ends.
  * @param  sema: Done sema to wait for
  * @retval VENDOR_RES_OK, VENDOR_RES_TIMEOUT or VENDOR_RES_ABORT
  */
static int vendor_isoc_wait(rtos_sema_t sema)
{
	u32 waited = 0U;

	while (waited < USBH_VENDOR_ISOC_DONE_TIMEOUT_MS) {
		if (rtos_sema_take(sema, USBH_VENDOR_STAT_POLL_MS) == RTK_SUCCESS) {
			/* Woken by the done callback or by a stop, the caller tells them apart */
			return VENDOR_RES_OK;
		}
		vendor_stat_poll();
		if (vendor_session_alive() == 0) {
			return VENDOR_RES_ABORT;
		}
		waited += USBH_VENDOR_STAT_POLL_MS;
	}

	return VENDOR_RES_TIMEOUT;
}

/**
  * @brief  Run one ISOC OUT + IN run of USBH_VENDOR_ISOC_RUN_CNT service intervals
  * @note   The class runs the loop from its ISOC completions. Both directions are armed under
  *         one lock hold: the done semas are only given after the whole loop finishes,
  *         so waiting for them inside the lock would block a hotplug for the entire ISOC run.
  * @param  stage: Set to the direction that failed
  * @param  detail: Set to the start error code
  * @retval VENDOR_RES_xxx
  */
static int vendor_isoc_run(const char **stage, int *detail)
{
	int ret;

	*stage = "TX";
	if (vendor_lock_stack() != RTK_SUCCESS) {
		return VENDOR_RES_ABORT;
	}

	vendor_drain_sema(vendor_isoc_txdone_sema);
	vendor_drain_sema(vendor_isoc_rxdone_sema);

	ret = usbh_vendor_isoc_transmit(vendor_isoc_tx_buf, USBH_VENDOR_ISOC_TEST_BUF_SIZE, USBH_VENDOR_ISOC_RUN_CNT);
	if (ret != RTK_SUCCESS) {
		vendor_unlock_stack();
		*detail = ret;
		return VENDOR_RES_START;
	}

	ret = usbh_vendor_isoc_receive(vendor_isoc_rx_buf, USBH_VENDOR_ISOC_TEST_BUF_SIZE, USBH_VENDOR_ISOC_RUN_CNT);
	vendor_unlock_stack();
	if (ret != RTK_SUCCESS) {
		/* The OUT run goes on and ends by itself, a later start retries both */
		*stage = "RX";
		*detail = ret;
		return VENDOR_RES_START;
	}

	ret = vendor_isoc_wait(vendor_isoc_txdone_sema);
	if (ret != VENDOR_RES_OK) {
		return ret;
	}

	*stage = "RX";
	return vendor_isoc_wait(vendor_isoc_rxdone_sema);
}

/**
  * @brief  ISOC test: runs ISOC runs back to back until detach or stop
  * @note   Runs in the test thread, which also prints the statistics of all tests from here,
  *         so it returns only once the session ends, even when the ISOC test itself stopped.
  * @retval None
  */
static void vendor_isoc_test(void)
{
	const char *stage = "";
	int detail = 0;
	int res;

	RTK_LOGS(TAG, RTK_LOG_INFO, "ISOC test start, cnt %u, size %u\n", USBH_VENDOR_ISOC_RUN_CNT, USBH_VENDOR_ISOC_TEST_BUF_SIZE);

	for (;;) {
		vendor_stat_poll();
		res = vendor_isoc_run(&stage, &detail);
		/* A failure caused by a detach or a stop is not a test error, and a done sema taken
		   after a stop was given by vendor_wake_workers() */
		if ((res == VENDOR_RES_ABORT) || (vendor_session_alive() == 0)) {
			break;
		}
		vendor_stat_add(VENDOR_STAT_ISOC, res, stage, detail);
		if ((res == VENDOR_RES_START) && (detail == -RTK_ERR_BADARG)) {
			/* No ISOC pipe on this device: it never starts, keep only the statistics going */
			RTK_LOGS(TAG, RTK_LOG_ERROR, "ISOC test skip\n");
			break;
		}
		if (res == VENDOR_RES_START) {
			rtos_time_delay_ms(USBH_VENDOR_RETRY_DELAY_MS);
		}
	}

	while (vendor_session_alive() != 0) {
		vendor_stat_poll();
		rtos_time_delay_ms(USBH_VENDOR_STAT_POLL_MS);
	}
}

static void vendor_cb_process(usb_host_t *host, u8 msg)
{
	UNUSED(host);

	switch (msg) {
	case USBH_EVENT_DISCONNECTED:
		vendor_is_ready = 0;
		break;

	case USBH_EVENT_CONNECTED:
		break;

	default:
		break;
	}
}

/**
  * @brief  Wake every thread parked on a sema so it observes vendor_app.quit
  * @note   Gives are harmless when nobody waits: every waiter drains or re-checks quit.
  * @retval None
  */
static void vendor_wake_workers(void)
{
	rtos_sema_give(vendor_detach_sema);
	rtos_sema_give(vendor_attach_sema);
	rtos_sema_give(vendor_bulk_send_sema);
	rtos_sema_give(vendor_bulk_receive_sema);
	rtos_sema_give(vendor_intr_send_sema);
	rtos_sema_give(vendor_intr_receive_sema);
	rtos_sema_give(vendor_isoc_txdone_sema);
	rtos_sema_give(vendor_isoc_rxdone_sema);
}

/**
  * @brief  Free the OS objects created by the start entry
  * @retval None
  */
static void vendor_free_resource(void)
{
	rtos_sema_delete(vendor_detach_sema);
	rtos_sema_delete(vendor_attach_sema);
	rtos_sema_delete(vendor_intr_receive_sema);
	rtos_sema_delete(vendor_intr_send_sema);
	rtos_sema_delete(vendor_bulk_receive_sema);
	rtos_sema_delete(vendor_bulk_send_sema);
	rtos_sema_delete(vendor_isoc_rxdone_sema);
	rtos_sema_delete(vendor_isoc_txdone_sema);
	rtos_sema_delete(vendor_done_sema);
	rtos_mutex_delete(vendor_state_mutex);
	vendor_detach_sema = NULL;
	vendor_attach_sema = NULL;
	vendor_intr_receive_sema = NULL;
	vendor_intr_send_sema = NULL;
	vendor_bulk_receive_sema = NULL;
	vendor_bulk_send_sema = NULL;
	vendor_isoc_rxdone_sema = NULL;
	vendor_isoc_txdone_sema = NULL;
	vendor_done_sema = NULL;
	vendor_state_mutex = NULL;
}

/**
  * @brief  Finish a teardown owned by the caller (quit is already set)
  * @param  joins: Number of workers still to join
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time,
  *         in which case everything is kept and the app stays STOPPING
  */
static int vendor_finish_stop(u32 joins)
{
	vendor_wake_workers();
	if (usb_app_ctx_join(&vendor_app, joins) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone. The stack is still up unless a hotplug reinit failed. */
	if (vendor_stack_ready != 0U) {
		vendor_stack_ready = 0U;
		usbh_stop();
		usbh_vendor_deinit();
		usbh_deinit();
	}
	vendor_free_resource();
	usb_app_ctx_end(&vendor_app);

	return RTK_SUCCESS;
}

#if USBH_VENDOR_HOT_PLUG_TEST
static void example_usbh_vendor_hotplug_thread(void *param)
{
	int ret = 0;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* The USB OTG ISR is delivered on CPU0: the GIC pins every SPI to core 0
	   (ITARGETSR is written to 0x01010101 in arm_gic.c gic_dist_init). Pinning
	   the hotplug/deinit thread to CPU0 puts it on the same core as the ISR, so
	   the local interrupt disables inside the teardown are meaningful again. The
	   test threads stay unaffined: a pending teardown is excluded from them by
	   vendor_state_mutex, not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		if (rtos_sema_take(vendor_detach_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (vendor_app.quit != 0U) {
				/* Stop requested: the stack is still up, the stop owner tears it down */
				goto hotplug_leave;
			}
			rtos_time_delay_ms(100);//make sure disconnect handle finish before deinit.
			if (vendor_app.quit != 0U) {
				goto hotplug_leave;
			}

			rtos_mutex_take(vendor_state_mutex, RTOS_MAX_TIMEOUT);
			/* Close the gate under the lock: no class API call is in flight here,
			   and any later one gives up on the cleared flag. */
			vendor_stack_ready = 0U;

			/* Clear the setup flag here rather than relying on the DISCONNECTED
			   message: the class is about to be torn down, and a stale 1 left
			   over from this session would make vendor_wait_ready() return
			   immediately after the re-init, before the new device is set up. */
			vendor_is_ready = 0;

			usbh_stop();
			usbh_vendor_deinit();
			usbh_deinit();
			rtos_mutex_give(vendor_state_mutex);

			rtos_time_delay_ms(10);

			RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());

			rtos_mutex_take(vendor_state_mutex, RTOS_MAX_TIMEOUT);

			ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
			if (ret != RTK_SUCCESS) {
				rtos_mutex_give(vendor_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail: %d\n", ret);
				break;
			}

			ret = usbh_vendor_init(&vendor_usr_cb);
			if (ret != RTK_SUCCESS) {
				usbh_deinit();
				rtos_mutex_give(vendor_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail: %d\n", ret);
				break;
			}

			/* Re-arm USB TRX after the re-init. */
			ret = usbh_start();
			if (ret != RTK_SUCCESS) {
				usbh_vendor_deinit();
				usbh_deinit();
				rtos_mutex_give(vendor_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail: %d\n", ret);
				break;
			}

			/* Open the gate as the very last step, so no test thread runs against
			   a half-rebuilt stack. */
			vendor_stack_ready = 1U;
			rtos_mutex_give(vendor_state_mutex);

			RTK_LOGS(TAG, RTK_LOG_INFO, "Reinit done\n");
		}
	}

	/* A re-init failed, so the stack is gone for good: vendor_stack_ready stays 0,
	   which keeps the test threads out. */
	RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exit\n");
	if (usb_app_ctx_claim_stop(&vendor_app) != 0U) {
		/* No stop is in flight: wake and join the other workers, then free on our own */
		if (vendor_finish_stop(vendor_workers - 1U) == RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH VENDOR demo aborted\n");
		}
		rtos_task_delete(NULL);
	}

hotplug_leave:
	usb_app_ctx_leave(&vendor_app);
	rtos_task_delete(NULL);
}
#endif

/**
  * @brief  Run the continuous test session for the attached device
  * @note   The BULK and INTR loopback tests run in their own threads, the ISOC test runs in this
  *         one, which also prints the statistics; all three go on until the device is detached
  *         or the app is stopped. Returns only once every test it started has ended: they use
  *         the semas and the stack, which the stop owner frees once this thread is gone. Each
  *         test leaves within one transfer timeout of a detach or a stop, since both make it
  *         give up.
  * @retval None
  */
static void vendor_test_round(void)
{
	int ret;
	int started = 0;
	int i;

	if (vendor_wait_ready() != RTK_SUCCESS) {
		return;
	}

	/* Counters are per attach. Set before any test thread runs, so they see a clean state. */
	vendor_round_session = vendor_session;
	memset((void *)vendor_stat, 0, sizeof(vendor_stat));
	vendor_stat_last_ms = rtos_time_get_current_system_time_ms();

	/* Count the tests that actually got started, and wait for exactly that many below.
	   Waiting for a fixed count regardless would hang here when a thread failed to spawn,
	   because nobody is left to give the missing counts. A test that failed to spawn is
	   skipped, the others still run. */
	for (i = 0; i < VENDOR_LOOPBACK_NUM; i++) {
		ret = rtos_task_create(NULL, (i == VENDOR_STAT_BULK) ? "usbh_vendor_bulk_test_thread" : "usbh_vendor_intr_test_thread",
							   example_usbh_vendor_loopback_thread, (void *)&vendor_loopback[i], USBH_VENDOR_TEST_THREAD_STACK_SIZE,
							   USBH_VENDOR_TEST_THREAD_PRIORITY);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create %s thread fail\n", vendor_stat_name[vendor_loopback[i].stat_idx]);
			continue;
		}
		started++;
	}

	vendor_isoc_test();

	for (i = 0; i < started; i++) {
		while (rtos_sema_take(vendor_done_sema, USBH_VENDOR_READY_TIMEOUT_MS) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Wait test done timeout\n");
		}
	}

	/* Final summary of this attach */
	vendor_stat_print();
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH VENDOR demo done\n");
}

static void example_usbh_vendor_test_thread(void *param)
{
	UNUSED(param);

	/* One test session per attach, lasting until that device is detached: a device plugged in
	   again gives the sema once more and is tested once the session is over. Waits without a
	   limit for the next device, a stop wakes it through the same sema. */
	for (;;) {
		if (rtos_sema_take(vendor_attach_sema, RTOS_MAX_TIMEOUT) != RTK_SUCCESS) {
			continue;
		}
		if (vendor_app.quit != 0U) {
			break;
		}
		vendor_test_round();
	}

	usb_app_ctx_leave(&vendor_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Bring the stack and the worker threads up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int vendor_start(void)
{
	int ret;
#if USBH_VENDOR_HOT_PLUG_TEST
	rtos_task_t task = NULL;
#endif

	ret = usb_app_ctx_begin(&vendor_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}
	vendor_workers = 0U;
	vendor_is_ready = 0;
	vendor_bulk_total_rx_len = 0;
	vendor_intr_total_rx_len = 0;

	ret = rtos_mutex_create(&vendor_state_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create state mutex fail\n");
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_detach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_attach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_intr_receive_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_intr_send_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_bulk_receive_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_bulk_send_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_isoc_txdone_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_isoc_rxdone_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = rtos_sema_create(&vendor_done_sema, 0U, 3U);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
	if (ret != RTK_SUCCESS) {
		goto error_exit;
	}

	ret = usbh_vendor_init(&vendor_usr_cb);
	if (ret != RTK_SUCCESS) {
		usbh_deinit();
		goto error_exit;
	}

	/* All class drivers registered; start USB TRX so enumeration can run. */
	ret = usbh_start();
	if (ret != RTK_SUCCESS) {
		usbh_vendor_deinit();
		usbh_deinit();
		goto error_exit;
	}

	/* The stack is fully up: allow the test threads to call the class API. */
	vendor_stack_ready = 1U;

	/* Counted before the create: a hotplug fatal path may read it right away */
	vendor_workers++;
	ret = rtos_task_create(NULL, "usbh_vendor_thread", example_usbh_vendor_test_thread, NULL,
						   USBH_VENDOR_INIT_THREAD_STACK_SIZE, USBH_VENDOR_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		vendor_workers--;
		goto start_fail;
	}

#if USBH_VENDOR_HOT_PLUG_TEST
	/* Created last: it may own a teardown once running, so nothing after it can fail */
	vendor_workers++;
	ret = rtos_task_create(&task, "usbh_vendor_hotplug_thread",
						   example_usbh_vendor_hotplug_thread, NULL,
						   USBH_VENDOR_HOTPLUG_THREAD_STACK_SIZE, USBH_VENDOR_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		vendor_workers--;
		goto start_fail;
	}
#endif

	return RTK_SUCCESS;

start_fail:
	/* Wake and join the workers already running, then tear the stack down */
	if (usb_app_ctx_claim_stop(&vendor_app) == 0U) {
		/* A concurrent stop owns the teardown */
		return ret;
	}
	if (vendor_finish_stop(vendor_workers) != RTK_SUCCESS) {
		/* A worker may still run on the stack: keep it, the app stays STOPPING */
		return -RTK_ERR_TIMEOUT;
	}
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH VENDOR demo aborted\n");

	return ret;

error_exit:
	vendor_free_resource();
	usb_app_ctx_end(&vendor_app);
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH VENDOR demo aborted\n");

	return ret;
}

static void example_usbh_vendor_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbh_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	if (vendor_start() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Start fail\n");
	}
	rtos_task_delete(NULL);
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the USB host vendor test, used by the USB app manager
  * @note   Task context only. The test itself runs in a worker thread.
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_vendor_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH VENDOR demo start\n");

	return vendor_start();
}

/**
  * @brief  Stop the USB host vendor test and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbh_vendor_stop(void)
{
	int ret;

	if (usb_app_ctx_claim_stop(&vendor_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&vendor_app);
	}

	ret = vendor_finish_stop(vendor_workers);
	if (ret == RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "USBH VENDOR demo stop\n");
	}

	return ret;
}

/**
  * @brief  Example entry: start the USB host vendor test from its own thread
  * @retval None
  */
void example_usbh_vendor(void)
{
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH VENDOR demo start\n");

	ret = rtos_task_create(&task, "usbh_vendor_start_thread", example_usbh_vendor_thread, NULL,
						   USBH_VENDOR_INIT_THREAD_STACK_SIZE, USBH_VENDOR_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH VENDOR thread fail\n");
	}
}
