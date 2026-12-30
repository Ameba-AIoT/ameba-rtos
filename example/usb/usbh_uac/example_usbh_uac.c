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
#include "usbh_uac.h"
#include "atcmd_service.h"
#include "usb_app.h"
#include "usb_audio_adapter.h"
#include "example_usbh_uac.h"

/* Private defines -----------------------------------------------------------*/

/**
 * @brief Hot-plug / memory-leak stress-test enable.
 *        1 = soft re-init on every device detach, 0 = run once.
 */
#define USBH_UAC_HOT_PLUG_TEST                  1

/**
 * @brief Ring-buffer depth (USB frames) reserved for each ISOC path.
 *        Passed to usbh_uac_init via usbh_uac_config_t::isoc_*_frm_cnt.
 *        At least one of OUT/IN must be non-zero.
 */
#define USBH_UAC_FRAME_CNT                      20

/**
 * @brief Number of full-buffer playback loops performed per test run.
 */
#define USBH_UAC_TEST_CNT                       60

/**
 * @brief Playback/record statistics print interval (ms).
 */
#define USBH_UAC_DEBUG_TRACE_STEP               10000U

/**
 * @brief Minimum interval (ms) between statistics prints triggered by a changed error counter.
 */
#define USBH_UAC_DEBUG_TRACE_ERR_STEP           1000U

/**
 * @brief Back-off (ms) before a stream that failed on an attached device is set up and started again.
 */
#define USBH_UAC_RECOVER_DELAY_MS               500U

/**
 * @brief Record capture buffer size (bytes) per usbh_uac_record_dequeue() call.
 */
#define USBH_UAC_RECORD_BUFFER_SIZE             1024

/* Playback audio format configuration ----------------------------------------
 * The PCM data in the audio header file uses this format.  The UAC device must
 * support the same format or the demo will fall back gracefully.
 */
#define USBH_UAC_PLAYBACK_CHANNELS              2       /* Stereo */
#define USBH_UAC_PLAYBACK_BITWIDTH              16      /* 16-bit samples */
#define USBH_UAC_PLAYBACK_SAMPLING_FREQ         48000   /* 48 kHz */

/* Volume in percent: the step of AT+USBHUAC=vol,up|down, and the start value while the device volume can not be read */
#define USBH_UAC_VOL_INIT                       50U
#define USBH_UAC_VOL_STEP                       10U

/* Thread priorities (higher number = higher priority) */
#define USBH_UAC_INIT_THREAD_PRIORITY           5
#define USBH_UAC_MAIN_TASK_PRIORITY             5
#define USBH_UAC_HOTPLUG_THREAD_PRIORITY        6
#define USBH_UAC_PLAYBACK_THREAD_PRIORITY       4
#define USBH_UAC_RECORD_THREAD_PRIORITY         4

/* Thread stack sizes */
#define USBH_UAC_INIT_THREAD_STACK_SIZE         1024U
#define USBH_UAC_MAIN_TASK_STACK_SIZE           1024U
#define USBH_UAC_HOTPLUG_THREAD_STACK_SIZE      1024U
#define USBH_UAC_PLAYBACK_THREAD_STACK_SIZE     1200U
/* Local monitoring opens playback with the selected USB device rate, channels and bit depth.
 * These set the PCM buffer size, not the task stack size. Recheck stack high-water marks
 * when a new format changes the conversion path or the local audio backend. */
#define USBH_UAC_RECORD_THREAD_STACK_SIZE       2200U

/**
 * @brief Fill playback buffer with a fixed pattern (0x88) for TX validation
 *        instead of real PCM audio.  Disable for normal operation.
 */
#define USBH_UAC_XFER_CHECK                     0

#if USBH_UAC_XFER_CHECK
#define USBH_UAC_OUT_DATA                       0x88
#else
#include "example_usbh_uac_audio_data.h"
#endif

/* Private types -------------------------------------------------------------*/

/**
 * @brief Per-channel (playback or record) runtime state.
 */
typedef struct {
	rtos_task_t task;       /*!< Worker thread handle */
	int err_count;          /*!< Transfer error counter */
	u32 count;              /*!< Total successful loop count */
	u8 cur_volume;          /*!< Last volume percentage [0..100] the device accepted */
	u8 mute;                /*!< Last mute state the device accepted */
	__IO u8 on;             /*!< Stream switch of AT+USBHUAC=play|record: 1 on after attach for play, 0 for record */
} uac_chan_ctx_t;

/**
 * @brief Top-level application context - all UAC demo state lives here.
 */
typedef struct {
	/* ---- Playback state ---- */
	uac_chan_ctx_t playback;
	/* ---- Record state ---- */
	uac_chan_ctx_t record;

	/* ---- Synchronisation ---- */
	rtos_sema_t detach_sema;        /*!< Given by cb_detached; taken by hotplug thread */
	rtos_sema_t playback_start_sema;    /*!< Given when setup completes; wakes play thread */
	rtos_sema_t record_start_sema;  /*!< Given when setup completes; wakes record thread */

#if USBH_UAC_HOT_PLUG_TEST
	rtos_task_t hotplug_task;       /*!< Hot-plug monitoring thread handle */
#endif

	__IO u8 is_ready;               /*!< Device enumerated and configured */
} uac_ctx_t;

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static void usbh_uac_atcmd(u16 argc, char **argv);

static int uac_cb_init(void);
static void uac_cb_deinit(void);
static void uac_cb_attached(void);
static void uac_cb_detached(void);
static void uac_cb_setup(void);
static void uac_cb_process(usb_host_t *host, u8 msg);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UAC";

#if USBH_UAC_XFER_CHECK
/** Fixed-pattern playback buffer used only by the TX validation path. */
static u32 uac_data_len = 1200;
static unsigned char uac_audio_data[1200] = {0,};
#endif

/** Single application-level context instance. */
static uac_ctx_t uac_ctx;

/** Record capture destination buffer. */
static u8 uac_record_buffer[USBH_UAC_RECORD_BUFFER_SIZE];

/* Serializes the USB stack bring up / tear down against the class API callers.
   usbh_uac_deinit() frees the ISOC ring buffers and the per-direction format
   tables that usbh_uac_playback_queue()/usbh_uac_record_dequeue()/usbh_uac_set_format() dereference, and
   usbh_deinit() memset()s the whole host handle; the class API only checks its own
   ready state on entry, so under SMP a worker on core 1 can be past that check
   while core 0 frees what it walks. The workers must be excluded by lock, not by
   core.
   Split per direction, plus one for the control requests the shell commands issue,
   so full-duplex playback and capture still run concurrently - a single lock would
   serialize them against each other for no reason. The hotplug thread takes all
   three before tearing down.
   Created by the first start and never deleted: the shell can not be joined by the
   example, so there is no point in time at which these mutexes are provably
   unreferenced. uac_stack_ready is the gate that keeps callers off the stack
   instead. */
static rtos_mutex_t uac_playback_mutex = NULL;
static rtos_mutex_t uac_record_mutex = NULL;
static rtos_mutex_t uac_ctrl_mutex = NULL;

/* 1: usbh_init() and usbh_uac_init() are both done and the class API may be
   called. Cleared before any tear down, so a non-zero value also implies the three
   mutexes above are valid. */
static volatile u8 uac_stack_ready = 0;

/* Set by the hotplug thread BEFORE it takes the locks, so a worker inside a
   playback or capture loop gives up its round instead of re-taking a lock between
   its own buffers and starving the teardown out. */
static volatile u8 uac_teardown = 0;

/* Start/stop state: example_usbh_uac_stop(), or the hotplug thread when the stack can not be
   rebuilt, sets quit, wakes the play, record and hotplug threads and joins them */
static usb_app_ctx_t uac_app;

static const usbh_config_t usbh_cfg = {
	.speed = USB_SPEED_HIGH,
	.ext_intr_enable = USBH_SOF_INTR,
	.isr_priority = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_UAC_MAIN_TASK_STACK_SIZE,
	.main_task_priority = USBH_UAC_MAIN_TASK_PRIORITY,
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
#elif defined (CONFIG_AMEBAPRO3)
	/*FIFO total depth is 2232 DWORD, resv 8 DWORD for DMA addr */
	.rx_fifo_depth = 1712,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth = 256,
#endif
};

static const usbh_uac_cb_t uac_cfg = {
	.init             = uac_cb_init,
	.deinit           = uac_cb_deinit,
	.attached         = uac_cb_attached,
	.detached         = uac_cb_detached,
	.setup            = uac_cb_setup,
};

static const usbh_uac_config_t uac_class_cfg = {
	/* Ring-buffer depth (frames) for OUT playback and IN record paths; 0 disables that
	 * direction, and usbh_uac_init() rejects the configuration when both are 0. */
	.isoc_out_frm_cnt = USBH_UAC_FRAME_CNT,
	.isoc_in_frm_cnt  = USBH_UAC_FRAME_CNT,
};

static const usbh_cb_t usbh_usr_cb = {
	.event = uac_cb_process
};

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not. Static and used:
   the section, kept by the linker, is the only user, and the name stays local in a usb_drd image */
ATCMD_TABLE_DATA_SECTION
__attribute__((used)) static const log_item_t usbh_uac_cmd_table[] = {
	{"+USBHUAC", usbh_uac_atcmd},
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Take one of the per-direction stack locks if the class API may be used
  * @note   Gates on uac_stack_ready BEFORE touching the mutex: the handle is
  *         still NULL if the example never started, and the flag is already cleared
  *         if a teardown is pending. A hotplug right after this check is harmless,
  *         the mutex stays valid and the re-check under it catches the loss.
  * @param  lock: One of uac_playback_mutex / _record_mutex / _ctrl_mutex
  * @retval RTK_SUCCESS when the lock is held and the stack is usable, -RTK_ERR_IO when
  *         the caller must give up without unlocking
  */
static int uac_lock(rtos_mutex_t lock)
{
	if ((uac_stack_ready == 0U) || (uac_teardown != 0U) || (uac_app.quit != 0U) || (lock == NULL)) {
		return -RTK_ERR_IO;
	}

	if (rtos_mutex_take(lock, RTOS_MAX_TIMEOUT) != RTK_SUCCESS) {
		/* Not held: the caller gives up and must not unlock */
		return -RTK_ERR_IO;
	}

	if ((uac_stack_ready == 0U) || (uac_teardown != 0U) || (uac_app.quit != 0U)) {
		/* Lost the race against a teardown */
		rtos_mutex_give(lock);
		return -RTK_ERR_IO;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Release a lock taken by uac_lock()
  * @param  lock: The same handle that was passed to uac_lock()
  * @retval None
  */
static void uac_unlock(rtos_mutex_t lock)
{
	rtos_mutex_give(lock);
}

/**
  * @brief  UAC class init callback - invoked once when the driver is registered.
  * @retval RTK_SUCCESS
  */
static int uac_cb_init(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "INIT\n");
	return RTK_SUCCESS;
}

/**
  * @brief  UAC class deinit callback - invoked when the driver is unregistered.
  */
static void uac_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DEINIT\n");
}

/**
  * @brief  UAC attach callback - device plugged in and enumerated.
  */
static void uac_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACH\n");
	/* Defaults of every new device: play on, record off, the volume and mute values the AT commands assume */
	uac_ctx.playback.on = 1U;
	uac_ctx.record.on = 0U;
	uac_ctx.playback.cur_volume = USBH_UAC_VOL_INIT;
	uac_ctx.record.cur_volume = USBH_UAC_VOL_INIT;
	uac_ctx.playback.mute = 0U;
	uac_ctx.record.mute = 0U;
}

/**
  * @brief  UAC detach callback - device removed.
  *         Clears is_ready, stops audio pipelines, signals hotplug thread.
  */
static void uac_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DETACH play=%u rec=%u\n",
			 uac_ctx.playback.count, uac_ctx.record.count);

	uac_ctx.is_ready = 0;
	/* Deliberately NOT under the play/record locks: this callback runs on the USB
	   main task, and the hotplug thread calls usbh_uac_deinit() while holding them,
	   which reaches this same callback - taking them here would self-deadlock. The
	   workers are kept off the stack by is_ready and the gate instead. */
	usbh_uac_playback_stop();
	usbh_uac_record_stop();

#if USBH_UAC_HOT_PLUG_TEST
	rtos_sema_give(uac_ctx.detach_sema);
#endif
}

/**
  * @brief  UAC setup callback - device fully configured and ready.
  *         Marks is_ready and wakes play + record worker threads.
  */
static void uac_cb_setup(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "SETUP\n");
	uac_ctx.is_ready = 1;
	rtos_sema_give(uac_ctx.playback_start_sema);
	rtos_sema_give(uac_ctx.record_start_sema);
}

/**
  * @brief  USB host top-level event callback (connect / disconnect / probe fail).
  * @param  host: USB host handle (unused)
  * @param  msg:  Event identifier
  * @retval RTK_SUCCESS
  */
static void uac_cb_process(usb_host_t *host, u8 msg)
{
	UNUSED(host);

	switch (msg) {
	case USBH_EVENT_DISCONNECTED:
		uac_ctx.is_ready = 0;
		break;
	case USBH_EVENT_CONNECTED:
		break;
	case USBH_EVENT_PROBE_FAIL:
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Probe Fail\n");
		uac_ctx.is_ready = 0;
		break;
	default:
		break;
	}
}

/**
  * @brief  Set a stream that failed on a device still attached up again
  * @note   Waits the back-off, then wakes its worker as the setup callback does. Nothing to do if the
  *         device is gone, the next setup wakes it, or if the stream was switched off meanwhile.
  * @param  start_sema: Start sema of the stream worker
  * @param  chan: Stream state
  * @retval None
  */
static void uac_recover(rtos_sema_t start_sema, const uac_chan_ctx_t *chan)
{
	rtos_time_delay_ms(USBH_UAC_RECOVER_DELAY_MS);
	if ((uac_ctx.is_ready != 0U) && (uac_teardown == 0U) && (uac_app.quit == 0U) && (chan->on != 0U)) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Stream recover\n");
		rtos_sema_give(start_sema);
	}
}

/**
  * @brief  Audio playback worker thread.
  *
  *         Resident thread that lives for the duration of the demo.  Each
  *         iteration:
  *           1. Blocks on playback_start_sema until the device is set up.
  *           2. Queries OUT alt-settings and selects the matching format.
  *           3. Streams the embedded PCM buffer in random-sized chunks for
  *              USBH_UAC_TEST_CNT iterations.
  *           4. Stops the OUT pipeline and loops back to step 1.
  * @param  param: Unused
  */
static void example_usbh_uac_playback_thread(void *param)
{
	const unsigned char *uac_audio_data_handle = uac_audio_data;
	const usbh_uac_audio_fmt_t *fmt_info = NULL;
	const usbh_uac_audio_fmt_t *audio_fmt = NULL;
	u32 audio_total_data_len = uac_data_len;
	u32 playback_loop_count = 0;
	u32 frame_size = 0;
	u32 total_len = 0;
	u32 send_len = 0;
	u32 offset = 0;
	u32 debug_time = 0;
	u32 now;
	int last_err = 0;
	int ret;
	u8 is_playing = 0;
	u8 recover = 0U;
	u8 fmt_cnt;
	u8 i = 0;
	u8 show_wait = 1U;

	UNUSED(param);

	while (uac_app.quit == 0U) {
		/*
		 * PHASE 1: WAIT FOR DEVICE
		 */
		/* Not again right after a device without this stream: the thread just keeps waiting */
		if (show_wait != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play wait setup\n");
		}
		show_wait = 1U;

		if (rtos_sema_take(uac_ctx.playback_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}

		if (uac_app.quit != 0U) {
			break;
		}

		if (uac_ctx.is_ready == 0) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Play not ready\n");
			continue;
		}

		if (uac_teardown != 0U) {
			continue;
		}

		if (uac_ctx.playback.on == 0U) {
			/* Switched off by AT+USBHUAC=play,0: park here until play,1 gives the sema again */
			show_wait = 0U;
			continue;
		}

		if (uac_lock(uac_playback_mutex) != RTK_SUCCESS) {
			continue;
		}

		if (!usbh_uac_is_playback_supported()) {
			uac_unlock(uac_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play not support\n");
			show_wait = 0U;
			continue;
		}

		/*
		 * PHASE 2: AUDIO FORMAT SELECTION
		 */
		fmt_info = usbh_uac_get_formats(USBH_UAC_PLAYBACK, &fmt_cnt);

		if ((fmt_info == NULL) || (fmt_cnt == 0)) {
			uac_unlock(uac_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Play get fmt fail\n");
			continue;
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Play fmt list:\n");
		for (i = 0; i < fmt_cnt; i++) {
			audio_fmt = &(fmt_info[i]);
			if (audio_fmt->freq_continuous != 0U) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "[%d] CH=%d BW=%d FREQ=%d-%d\n",
						 i, audio_fmt->ch_cnt, audio_fmt->bit_width, audio_fmt->sampling_freq, audio_fmt->sampling_freq_max);
			} else {
				RTK_LOGS(TAG, RTK_LOG_INFO, "[%d] CH=%d BW=%d FREQ=%d\n",
						 i, audio_fmt->ch_cnt, audio_fmt->bit_width, audio_fmt->sampling_freq);
			}
		}

		/* The class matches the format, a discrete rate or one within a continuous range (FREQ=min-max
		   above), and fails on a mismatch */
		if (usbh_uac_set_format(USBH_UAC_PLAYBACK,
								USBH_UAC_PLAYBACK_CHANNELS,
								USBH_UAC_PLAYBACK_BITWIDTH,
								USBH_UAC_PLAYBACK_SAMPLING_FREQ) != RTK_SUCCESS) {
			uac_unlock(uac_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Play set alt fail\n");
			continue;
		}

		frame_size = usbh_uac_get_frame_size(USBH_UAC_PLAYBACK);
		/* Release before the sleep and the playback loop below: the loop re-takes
		   the lock per buffer, so a teardown only waits for one usbh_uac_playback_queue()
		   rather than for the whole playback session. */
		uac_unlock(uac_playback_mutex);
		rtos_time_delay_ms(100);

		RTK_LOGS(TAG, RTK_LOG_INFO, "Play start, data=%d frame=%d test_cnt=%d\n",
				 audio_total_data_len, frame_size, USBH_UAC_TEST_CNT);

#if USBH_UAC_XFER_CHECK
		memset((void *)uac_audio_data, USBH_UAC_OUT_DATA, uac_data_len);
#endif

		/*
		 * PHASE 3: CONTINUOUS PLAYBACK
		 */
		if (uac_ctx.is_ready != 0) {
			if (uac_lock(uac_playback_mutex) != RTK_SUCCESS) {
				continue;
			}
			usbh_uac_playback_start();
			uac_unlock(uac_playback_mutex);
			is_playing = 1;
			playback_loop_count = 0;
			uac_ctx.playback.err_count = 0;
			last_err = 0;
		}

		total_len = audio_total_data_len;

		while ((uac_ctx.is_ready != 0) && (uac_app.quit == 0U) && (uac_ctx.playback.on != 0U)) {
			offset = 0;
			playback_loop_count++;
			uac_ctx.playback.count++;

			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Play loop %d total %d\n",
					 playback_loop_count, uac_ctx.playback.count);

			while ((offset < total_len) && (uac_ctx.is_ready != 0) && (uac_app.quit == 0U) && (uac_ctx.playback.on != 0U)) {
				send_len = 0;
				if (TRNG_get_random_bytes(&send_len, 2) != RTK_SUCCESS) {
					send_len = 0;
				}
				send_len = send_len & 0x0FFFU;

				/* A failed or zero draw falls back to one packet, so every round moves data
				   instead of spinning without a delay */
				if (send_len == 0) {
					send_len = (frame_size != 0U) ? frame_size : 1U;
				}

				if (offset + send_len > total_len) {
					send_len = total_len - offset;
				}

				if (uac_lock(uac_playback_mutex) != RTK_SUCCESS) {
					goto playback_stop;
				}
				ret = usbh_uac_playback_queue(uac_audio_data_handle + offset, send_len, 10);
				uac_unlock(uac_playback_mutex);

				if (ret < 0) {
					/* Stream stopped or device gone: end this session. A device still attached gets
					   it set up again below, a gone one by its next setup. */
					RTK_LOGS(TAG, RTK_LOG_WARN, "Play write err %d\n", -ret);
					recover = 1U;
					goto playback_stop;
				}

				/* Keep what was queued and retry only the rest: resending it would play it twice */
				offset += (u32)ret;
				if ((u32)ret != send_len) {
					/* Ring stayed full: the device consumes slower than expected, back off */
					uac_ctx.playback.err_count++;
					rtos_time_delay_ms(2);
				}
			}

			/* Every USBH_UAC_DEBUG_TRACE_STEP, or sooner once err moves */
			now = usb_os_get_timestamp_ms();
			if (((now - debug_time) >= USBH_UAC_DEBUG_TRACE_STEP) ||
				((uac_ctx.playback.err_count != last_err) && ((now - debug_time) >= USBH_UAC_DEBUG_TRACE_ERR_STEP))) {
				debug_time = now;
				last_err = uac_ctx.playback.err_count;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Play status loop=%d err=%d\n",
						 playback_loop_count, uac_ctx.playback.err_count);
			}

			/* Honour test count limit when HOT_PLUG_TEST is disabled */
#if !USBH_UAC_HOT_PLUG_TEST
			if (playback_loop_count >= (u32)USBH_UAC_TEST_CNT) {
				break;
			}
#endif
		}

playback_stop:
		if (is_playing != 0) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play stop loops=%d\n", playback_loop_count);
			/* Best effort: on a closed gate the stack is already down and the
			   class has stopped the stream itself in the detach callback. */
			if (uac_lock(uac_playback_mutex) == RTK_SUCCESS) {
				usbh_uac_playback_stop();
				uac_unlock(uac_playback_mutex);
			}
			is_playing = 0;
			rtos_time_delay_ms(50);
		}
		if (recover != 0U) {
			recover = 0U;
			uac_recover(uac_ctx.playback_start_sema, &uac_ctx.playback);
		}
	}

	if (is_playing != 0) {
		if (uac_lock(uac_playback_mutex) == RTK_SUCCESS) {
			usbh_uac_playback_stop();
			uac_unlock(uac_playback_mutex);
		}
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Play exit\n");
	uac_ctx.playback.task = NULL;
	usb_app_ctx_leave(&uac_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Audio record worker thread.
  *
  *         Resident thread that lives for the duration of the demo.  Each
  *         iteration:
  *           1. Blocks on record_start_sema until the device is set up.
  *           2. Queries IN alt-settings and selects the first advertised one.
  *           3. Opens the local playback for monitoring, when the SDK has one.
  *           4. Pulls ISOC IN data into uac_record_buffer until the
  *              device disappears or the demo is shutting down.
  *           5. Tears down the IN pipeline / local playback and returns to step 1.
  * @param  param: Unused
  */
static void example_usbh_uac_record_thread(void *param)
{
	const usbh_uac_audio_fmt_t *fmt_info = NULL;
	const usbh_uac_audio_fmt_t *audio_fmt = NULL;
	u32 record_loop_count = 0;
	u32 frame_size = 0;
	u32 total_read = 0;
	u32 last_read = 0;
	u32 read_len = 0;
	u32 debug_time = 0;
	u32 now;
	int last_err = 0;
	int ret;
	u8 is_recording = 0;
	u8 recover = 0U;
	u8 fmt_cnt;
	u8 i = 0;
	u8 show_wait = 1U;

	usb_audio_playback_config_t playback_config;
	u32 track_rate = 0U;
	u32 track_channel = 0U;
	u32 track_format = 0U;
	u8 monitoring = 0U;

	UNUSED(param);

	while (uac_app.quit == 0U) {
		/* Not again right after a device without this stream: the thread just keeps waiting */
		if (show_wait != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec wait setup\n");
		}
		show_wait = 1U;

		if (rtos_sema_take(uac_ctx.record_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}

		if (uac_app.quit != 0U) {
			break;
		}

		if (uac_ctx.is_ready == 0) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Rec not ready\n");
			continue;
		}

		if (uac_teardown != 0U) {
			continue;
		}

		if (uac_ctx.record.on == 0U) {
			/* Off after attach and after AT+USBHUAC=record,0: park here until record,1 gives the sema */
			show_wait = 0U;
			continue;
		}

		if (uac_lock(uac_record_mutex) != RTK_SUCCESS) {
			continue;
		}

		if (!usbh_uac_is_record_supported()) {
			uac_unlock(uac_record_mutex);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec not support\n");
			show_wait = 0U;
			continue;
		}

		fmt_info = usbh_uac_get_formats(USBH_UAC_RECORD, &fmt_cnt);

		if ((fmt_info == NULL) || (fmt_cnt == 0)) {
			uac_unlock(uac_record_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Rec get fmt fail\n");
			continue;
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec fmt list:\n");
		for (i = 0; i < fmt_cnt; i++) {
			audio_fmt = &(fmt_info[i]);
			if (audio_fmt->freq_continuous != 0U) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "[%d] CH=%d BW=%d FREQ=%d-%d\n",
						 i, audio_fmt->ch_cnt, audio_fmt->bit_width, audio_fmt->sampling_freq, audio_fmt->sampling_freq_max);
			} else {
				RTK_LOGS(TAG, RTK_LOG_INFO, "[%d] CH=%d BW=%d FREQ=%d\n",
						 i, audio_fmt->ch_cnt, audio_fmt->bit_width, audio_fmt->sampling_freq);
			}
		}

		/* Select the first advertised IN format */
		if (usbh_uac_set_format(USBH_UAC_RECORD,
								fmt_info[0].ch_cnt,
								fmt_info[0].bit_width,
								fmt_info[0].sampling_freq) != RTK_SUCCESS) {
			uac_unlock(uac_record_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Rec set alt fail\n");
			continue;
		}

		frame_size = usbh_uac_get_frame_size(USBH_UAC_RECORD);
		/* Copy the format fields out while still holding the lock: fmt_info points
		   into the class format table, which usbh_uac_deinit() frees once the lock
		   is released. Everything below uses only the copies. */
		track_rate    = fmt_info[0].sampling_freq;
		track_channel = fmt_info[0].ch_cnt;
		track_format  = fmt_info[0].bit_width;
		fmt_info = NULL;
		/* Release before the local playback setup and the capture loop: both can run
		   for a long time, and the loop re-takes the lock per read so a teardown
		   only waits for one usbh_uac_record_dequeue(). */
		uac_unlock(uac_record_mutex);
		rtos_time_delay_ms(100);

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec init ch=%d rate=%d bits=%d\n",
				 track_channel, track_rate, track_format);

		/* Local monitoring output is optional. On any failure below the capture still starts: the IN alt
		   setting is already selected, and the data is read and dropped instead. */
		playback_config.sample_rate = track_rate;
		playback_config.channels = (u8)track_channel;
		playback_config.format = (track_format == 24U) ? USB_AUDIO_FORMAT_PCM_24 :
								 ((track_format == 32U) ? USB_AUDIO_FORMAT_PCM_32 : USB_AUDIO_FORMAT_PCM_16);
		playback_config.buffer_bytes = usb_audio_playback_get_min_buffer_bytes(playback_config.sample_rate, playback_config.channels, playback_config.format) * 10U;
		if (playback_config.buffer_bytes == 0U) {
			playback_config.buffer_bytes = track_rate * track_format / 8U * track_channel / 1000U * 100U;
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec track buf resize %d\n", playback_config.buffer_bytes);
		} else {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec track buf %d\n", playback_config.buffer_bytes);
		}
		playback_config.start_threshold_bytes = playback_config.buffer_bytes;
		ret = usb_audio_playback_open(&playback_config);
		if (ret == RTK_SUCCESS) {
			ret = usb_audio_playback_start();
			if (ret != RTK_SUCCESS) {
				usb_audio_playback_close();
			}
		}
		if (ret == RTK_SUCCESS) {
			monitoring = 1U;
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec track started\n");
		} else {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Rec track fail, drain without output\n");
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec start, frame=%d\n", frame_size);

		if (uac_ctx.is_ready != 0) {
			if (uac_lock(uac_record_mutex) != RTK_SUCCESS) {
				goto record_stop;
			}
			usbh_uac_record_start();
			uac_unlock(uac_record_mutex);
			is_recording = 1;
			record_loop_count = 0;
			total_read = 0;
			last_read = 0;
			last_err = uac_ctx.record.err_count;
		}

		while ((uac_ctx.is_ready != 0) && (uac_app.quit == 0U) && (uac_ctx.record.on != 0U)) {
			read_len = USBH_UAC_RECORD_BUFFER_SIZE;
			if (uac_lock(uac_record_mutex) != RTK_SUCCESS) {
				goto record_stop;
			}
			ret = usbh_uac_record_dequeue(uac_record_buffer, read_len, 1000);
			uac_unlock(uac_record_mutex);

			if (ret < 0) {
				/* Stream stopped or device gone: end this session, set up again as for play */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Rec read err %d\n", -ret);
				recover = 1U;
				goto record_stop;
			}

			if (ret > 0) {
				record_loop_count++;
				uac_ctx.record.count++;
				total_read += (u32)ret;

				if (monitoring != 0U) {
					usb_audio_playback_queue(uac_record_buffer, (u32)ret, true);
				}
			} else {
				/* Running stream, no data within the timeout: count it and keep waiting */
				uac_ctx.record.err_count++;
			}

			/* Every USBH_UAC_DEBUG_TRACE_STEP, or at once when the stream stops: a first empty read after data.
			 * An idle stream, e.g. a device not recording yet, keeps the long period */
			now = usb_os_get_timestamp_ms();
			if (((now - debug_time) >= USBH_UAC_DEBUG_TRACE_STEP) ||
				((uac_ctx.record.err_count != last_err) && (total_read != last_read) && ((now - debug_time) >= USBH_UAC_DEBUG_TRACE_ERR_STEP))) {
				debug_time = now;
				last_err = uac_ctx.record.err_count;
				last_read = total_read;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Rec status loop=%d bytes=%d empty=%d\n",
						 record_loop_count, total_read, uac_ctx.record.err_count);
			}
		}

record_stop:
		if (is_recording != 0) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec stop loops=%d bytes=%d\n",
					 record_loop_count, total_read);
			/* Best effort: on a closed gate the stack is already down and the class
			   has stopped the stream itself in the detach callback. */
			if (uac_lock(uac_record_mutex) == RTK_SUCCESS) {
				usbh_uac_record_stop();
				uac_unlock(uac_record_mutex);
			}
			is_recording = 0;
			rtos_time_delay_ms(50);
		}

		if (monitoring != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec track stop\n");
			usb_audio_playback_close();
			monitoring = 0U;
		}
		if (recover != 0U) {
			recover = 0U;
			uac_recover(uac_ctx.record_start_sema, &uac_ctx.record);
		}
	}

	if (is_recording != 0) {
		if (uac_lock(uac_record_mutex) == RTK_SUCCESS) {
			usbh_uac_record_stop();
			uac_unlock(uac_record_mutex);
		}
	}

	if (monitoring != 0U) {
		usb_audio_playback_close();
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Rec exit\n");
	uac_ctx.record.task = NULL;
	usb_app_ctx_leave(&uac_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Tear the stack down under all three locks if it is up
  * @note   Only called once no other thread can rebuild the stack
  * @retval None
  */
static void uac_stack_deinit(void)
{
	/* Announce the teardown BEFORE contending for the locks, so a worker inside
	 * a playback or capture loop gives up its round instead of re-taking a lock
	 * between buffers and starving this thread out of a teardown it must do. */
	uac_teardown = 1U;

	/* All three locks, always in this order (play, record, ctrl). The workers
	 * and the shell each take exactly one, never two, so a fixed order here is
	 * enough to rule out a cycle. */
	rtos_mutex_take(uac_playback_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(uac_record_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(uac_ctrl_mutex, RTOS_MAX_TIMEOUT);
	/* Close the gate under the locks: no class API call is in flight here, and
	 * any later one gives up on the cleared flag. */
	if (uac_stack_ready != 0U) {
		uac_stack_ready = 0U;
		usbh_stop();
		usbh_uac_deinit();
		usbh_deinit();
	}
	rtos_mutex_give(uac_ctrl_mutex);
	rtos_mutex_give(uac_record_mutex);
	rtos_mutex_give(uac_playback_mutex);
}

/**
  * @brief  Free the semas, the three mutexes are kept
  * @retval None
  */
static void uac_free_resource(void)
{
	if (uac_ctx.detach_sema != NULL) {
		rtos_sema_delete(uac_ctx.detach_sema);
		uac_ctx.detach_sema = NULL;
	}
	if (uac_ctx.playback_start_sema != NULL) {
		rtos_sema_delete(uac_ctx.playback_start_sema);
		uac_ctx.playback_start_sema = NULL;
	}
	if (uac_ctx.record_start_sema != NULL) {
		rtos_sema_delete(uac_ctx.record_start_sema);
		uac_ctx.record_start_sema = NULL;
	}
}

#if USBH_UAC_HOT_PLUG_TEST
/**
  * @brief  Hot-plug worker thread.
  *         Blocks on detach_sema.  On each detach event it tears down UAC and
  *         the USB host, drains stale start semaphores so play/record threads
  *         do not re-enter with stale state, then re-initializes the host.
  * @param  param: Unused
  */
static void example_usbh_uac_hotplug_thread(void *param)
{
	int ret;
	u32 hotplug_count = 0;
	u8 fatal = 0U;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* The USB OTG ISR is delivered on CPU0: the GIC pins every SPI to core 0
	   (ITARGETSR is written to 0x01010101 in arm_gic.c gic_dist_init). Pinning the
	   hotplug/deinit thread to CPU0 puts it on the same core as the ISR, so the
	   local interrupt disables inside the teardown are meaningful again. The play
	   and record workers stay unaffined: a pending teardown is excluded from them by
	   the per-direction mutexes, not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		if (rtos_sema_take(uac_ctx.detach_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		if (uac_app.quit != 0U) {
			/* Stop requested: the stack is still up, example_usbh_uac_stop() tears it down */
			break;
		}

		hotplug_count++;
		RTK_LOGS(TAG, RTK_LOG_INFO, "========== Hotplug #%u ==========\n", hotplug_count);

		rtos_time_delay_ms(200);

		uac_stack_deinit();

		rtos_time_delay_ms(100);
		RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());

		/* Drain stale semaphore counts so play/record threads don't unblock
		 * with is_ready == 0 on the next plug-in. */
		while (rtos_sema_take(uac_ctx.playback_start_sema, 0) == RTK_SUCCESS) {}
		while (rtos_sema_take(uac_ctx.record_start_sema, 0) == RTK_SUCCESS) {}

		if (uac_app.quit != 0U) {
			/* Stop requested during the teardown: leave the stack down, stop sees uac_stack_ready = 0.
			   The drain above may have eaten the wakeups stop gave the workers: give them again. */
			rtos_sema_give(uac_ctx.playback_start_sema);
			rtos_sema_give(uac_ctx.record_start_sema);
			break;
		}

		rtos_mutex_take(uac_playback_mutex, RTOS_MAX_TIMEOUT);
		rtos_mutex_take(uac_record_mutex, RTOS_MAX_TIMEOUT);
		rtos_mutex_take(uac_ctrl_mutex, RTOS_MAX_TIMEOUT);

		ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
		if (ret != RTK_SUCCESS) {
			rtos_mutex_give(uac_ctrl_mutex);
			rtos_mutex_give(uac_record_mutex);
			rtos_mutex_give(uac_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail %d\n", ret);
			fatal = 1U;
			break;
		}

		ret = usbh_uac_init(&uac_cfg, &uac_class_cfg);
		if (ret != RTK_SUCCESS) {
			usbh_deinit();
			rtos_mutex_give(uac_ctrl_mutex);
			rtos_mutex_give(uac_record_mutex);
			rtos_mutex_give(uac_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail %d\n", ret);
			fatal = 1U;
			break;
		}

		usbh_start();

		/* Open the gate as the very last step, so no worker runs against a half
		 * rebuilt stack. Clear teardown only after ready is set, or a worker could
		 * slip through seeing neither flag. */
		uac_stack_ready = 1U;
		uac_teardown = 0U;

		rtos_mutex_give(uac_ctrl_mutex);
		rtos_mutex_give(uac_record_mutex);
		rtos_mutex_give(uac_playback_mutex);

		RTK_LOGS(TAG, RTK_LOG_INFO, "Reinit done\n");
	}

	if (fatal != 0U) {
		/* A re-init failed, so the stack is gone for good (uac_stack_ready stays 0) */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exit\n");
		if (usb_app_ctx_claim_stop(&uac_app) != 0U) {
			/* No stop is in flight: wake the workers through quit, join them and free on our own.
			   The stack is down, so no class callback can give a sema any more. */
			rtos_sema_give(uac_ctx.playback_start_sema);
			rtos_sema_give(uac_ctx.record_start_sema);
			if (usb_app_ctx_join(&uac_app, 2U) != RTK_SUCCESS) {
				/* A worker may still touch the shared objects: leak them, the app stays STOPPING */
				rtos_task_delete(NULL);
			}
			uac_free_resource();
			usb_app_ctx_end(&uac_app);
			rtos_task_delete(NULL);
		}
	}
	usb_app_ctx_leave(&uac_app);
	rtos_task_delete(NULL);
}
#endif /* USBH_UAC_HOT_PLUG_TEST */

/**
  * @brief  Create the synchronisation objects, spawn the resident play and record
  *         workers, bring up the USB host and UAC class driver, and (optionally)
  *         start the hot-plug worker.
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int uac_start(void)
{
	int ret;
	u32 workers = 0U;
#if USBH_UAC_HOT_PLUG_TEST
	rtos_task_t task;
#endif

	ret = usb_app_ctx_begin(&uac_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	uac_ctx.is_ready = 0U;
	uac_ctx.playback.on = 1U;
	uac_ctx.record.on = 0U;
	uac_ctx.playback.cur_volume = USBH_UAC_VOL_INIT;
	uac_ctx.record.cur_volume = USBH_UAC_VOL_INIT;
	uac_teardown = 0U;

	/* Created by the first start and never deleted, see the declarations */
	if (uac_playback_mutex == NULL) {
		ret = rtos_mutex_create(&uac_playback_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play mutex fail\n");
			goto free_sema_exit;
		}
	}
	if (uac_record_mutex == NULL) {
		ret = rtos_mutex_create(&uac_record_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record mutex fail\n");
			goto free_sema_exit;
		}
	}
	if (uac_ctrl_mutex == NULL) {
		ret = rtos_mutex_create(&uac_ctrl_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ctrl mutex fail\n");
			goto free_sema_exit;
		}
	}

	ret = rtos_sema_create(&uac_ctx.detach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create detach sema fail\n");
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uac_ctx.playback_start_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play sema fail\n");
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uac_ctx.record_start_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record sema fail\n");
		goto free_sema_exit;
	}

	/* Create resident play thread. */
	ret = rtos_task_create(&uac_ctx.playback.task, "usbh_uac_play_thread",
						   example_usbh_uac_playback_thread, NULL,
						   USBH_UAC_PLAYBACK_THREAD_STACK_SIZE, USBH_UAC_PLAYBACK_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play thread fail\n");
		goto free_sema_exit;
	}
	workers++;

	/* Create resident record thread. */
	ret = rtos_task_create(&uac_ctx.record.task, "usbh_uac_record_thread",
						   example_usbh_uac_record_thread, NULL,
						   USBH_UAC_RECORD_THREAD_STACK_SIZE, USBH_UAC_RECORD_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record thread fail\n");
		goto stop_workers_exit;
	}
	workers++;

	/* Initialise USB host. */
	ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH init fail %d\n", ret);
		goto stop_workers_exit;
	}

	/* Register UAC class driver. */
	ret = usbh_uac_init(&uac_cfg, &uac_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC init fail %d\n", ret);
		/* Only the host core is up and the gate was never opened: no lock needed here. */
		usbh_deinit();
		goto stop_workers_exit;
	}

	/* Start USB TRX so enumeration can begin. */
	usbh_start();

	/* The stack is fully up: allow the workers and the shell to call the class. */
	uac_stack_ready = 1U;

#if USBH_UAC_HOT_PLUG_TEST
	/* Created last: it owns the stack once running, so nothing after it can fail */
	ret = rtos_task_create(&task, "usbh_uac_hotplug_thread",
						   example_usbh_uac_hotplug_thread, NULL,
						   USBH_UAC_HOTPLUG_THREAD_STACK_SIZE, USBH_UAC_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create hotplug thread fail\n");
		/* The gate is already open and both workers exist, so hold it shut under all
		   three locks for this rollback too, exactly as the hotplug thread does. */
		uac_stack_deinit();
		goto stop_workers_exit;
	}
#endif

	return RTK_SUCCESS;

stop_workers_exit:
	/* Wake the workers blocked on their sema so they observe quit, and join them */
	uac_app.quit = 1U;
	rtos_sema_give(uac_ctx.playback_start_sema);
	rtos_sema_give(uac_ctx.record_start_sema);
	if (usb_app_ctx_join(&uac_app, workers) != RTK_SUCCESS) {
		/* A worker may still touch the semas: keep them, the app stays not idle */
		uac_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}

free_sema_exit:
	uac_free_resource();
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH UAC demo aborted\n");
	usb_app_ctx_end(&uac_app);

	return ret;
}

/**
  * @brief  Standalone entry thread: brings the demo up and leaves
  * @param  param: Unused
  */
static void example_usbh_uac_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbh_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	if (uac_start() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Start fail\n");
	}
	rtos_task_delete(NULL);
}

/**
  * @brief  Print the AT command usage, the numbers come from the macros
  * @retval None
  */
static void usbh_uac_cmd_usage(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBHUAC=<cmd>[,<args>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  play,<0|1|on|off>         Playback switch, on after attach\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  record,<0|1|on|off>       Record switch, off after attach\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  vol,<0..100|up|down>[,<play|record>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "                            Volume in percent, or step it by %u from the device volume\n", USBH_UAC_VOL_STEP);
	RTK_LOGS(TAG, RTK_LOG_INFO, "  mute[,<0|1|on|off>][,<play|record>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "                            Mute, toggle it when no value is given\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  status                    Print the state\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  help                      Print this help\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play/record: a switch as the first token, the stream (default play) as the last one of vol/mute\n");
}

/**
  * @brief  Parse a decimal AT argument and check its range
  * @param  arg: Argument string
  * @param  max: Largest accepted value
  * @param  val: Output value, written only on success
  * @retval RTK_SUCCESS when the whole string is a number in [0, max], -RTK_ERR_BADARG otherwise
  */
static int usbh_uac_parse_u32(const char *arg, u32 max, u32 *val)
{
	char *end = NULL;
	u32 num;

	if ((arg == NULL) || (arg[0] < '0') || (arg[0] > '9')) {
		return -RTK_ERR_BADARG;
	}

	num = (u32)_strtoul(arg, &end, 10);
	if ((end == NULL) || (*end != '\0') || (num > max)) {
		return -RTK_ERR_BADARG;
	}

	*val = num;
	return RTK_SUCCESS;
}

/**
  * @brief  Parse an AT boolean: 0|1|on|off
  * @param  arg: Argument string
  * @param  val: Output value 0 or 1, written only on success
  * @retval RTK_SUCCESS, or -RTK_ERR_BADARG
  */
static int usbh_uac_parse_bool(const char *arg, u8 *val)
{
	if (arg == NULL) {
		return -RTK_ERR_BADARG;
	}
	if ((_stricmp(arg, "1") == 0) || (_stricmp(arg, "on") == 0)) {
		*val = 1U;
	} else if ((_stricmp(arg, "0") == 0) || (_stricmp(arg, "off") == 0)) {
		*val = 0U;
	} else {
		return -RTK_ERR_BADARG;
	}
	return RTK_SUCCESS;
}

/**
  * @brief  Parse an AT audio stream: play|record
  * @param  arg:    Argument string
  * @param  stream: Output USBH_UAC_PLAYBACK or USBH_UAC_RECORD, written only on success
  * @retval RTK_SUCCESS, or -RTK_ERR_BADARG
  */
static int usbh_uac_parse_stream(const char *arg, u8 *stream)
{
	if (arg == NULL) {
		return -RTK_ERR_BADARG;
	}
	if (_stricmp(arg, "play") == 0) {
		*stream = USBH_UAC_PLAYBACK;
	} else if (_stricmp(arg, "record") == 0) {
		*stream = USBH_UAC_RECORD;
	} else {
		return -RTK_ERR_BADARG;
	}
	return RTK_SUCCESS;
}

/**
  * @brief  Find the channel a control request of one audio stream goes to
  * @note   Called under uac_ctrl_mutex: the Feature Unit info is only valid while the stack is up
  * @param  stream: USBH_UAC_PLAYBACK or USBH_UAC_RECORD
  * @param  ctrl:   USB_UAC1_CONTROL_MUTE or USB_UAC1_CONTROL_VOLUME
  * @retval The first channel with the control, the master first, or -1 when the stream or the control is missing
  */
static int usbh_uac_ctrl_ch(u8 stream, u16 ctrl)
{
	const usbh_uac_fu_info_t *info;
	u8 ch;

	if (!((stream == USBH_UAC_PLAYBACK) ? usbh_uac_is_playback_supported() : usbh_uac_is_record_supported())) {
		return -1;
	}

	info = usbh_uac_get_volume_ctrl_info(stream);
	for (ch = 0U; (info != NULL) && (ch <= info->num_channels); ch++) {
		if ((info->bma_controls[ch] & ctrl) != 0U) {
			return (int)ch;
		}
	}
	return -1;
}

/**
  * @brief  AT+USBHUAC=play|record,<0|1|on|off>: switch one stream
  * @note   The worker of the stream sees the flag between two buffers: off ends its session and stops the
  *         stream, on gives its start sema. Under the ctrl lock, which keeps a stop from freeing the sema
  *         meanwhile. Not under the stream lock: the worker, of a higher priority, takes that one again right
  *         after each buffer, so a waiting shell would never get it.
  * @param  chan: Stream state
  * @param  sema: The start sema of the stream worker
  * @param  arg: Switch argument
  * @retval RTK_SUCCESS or a negative error
  */
static int usbh_uac_cmd_switch(uac_chan_ctx_t *chan, rtos_sema_t sema, const char *arg)
{
	const char *name = (chan == &uac_ctx.playback) ? "Play" : "Record";
	u8 val;
	u8 supported;

	if (usbh_uac_parse_bool(arg, &val) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUAC=%s,<0|1|on|off>\n", (chan == &uac_ctx.playback) ? "play" : "record");
		return -RTK_ERR_BADARG;
	}

	if (uac_lock(uac_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	supported = (chan == &uac_ctx.playback) ? (u8)usbh_uac_is_playback_supported() : (u8)usbh_uac_is_record_supported();
	if (supported == 0U) {
		uac_unlock(uac_ctrl_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}
	chan->on = val;
	if (val != 0U) {
		/* Also restarts a session that ended on an error. A spare wakeup is harmless: the worker
		   re-checks is_ready and the switch after every take */
		rtos_sema_give(sema);
	}
	uac_unlock(uac_ctrl_mutex);

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s %s\n", name, (val != 0U) ? "on" : "off");
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHUAC=vol,<0..100|up|down>[,<play|record>]: set the volume and read it back
  * @param  argc: Token count, the subcommand included
  * @param  argv: Tokens
  * @retval RTK_SUCCESS or a negative error
  */
static int usbh_uac_cmd_vol(u16 argc, u8 *argv[])
{
	uac_chan_ctx_t *chan;
	const char *arg = (const char *)argv[1];
	u32 val = 0U;
	u8 stream = USBH_UAC_PLAYBACK;
	u8 step = 0U;
	u8 percent;
	int ch;
	int ret;

	if ((argc < 2U) || (argc > 3U) || ((argc == 3U) && (usbh_uac_parse_stream((const char *)argv[2], &stream) != RTK_SUCCESS))) {
		ret = -RTK_ERR_BADARG;
	} else if (_stricmp(arg, "up") == 0) {
		step = 1U;
		ret = RTK_SUCCESS;
	} else if (_stricmp(arg, "down") == 0) {
		step = 2U;
		ret = RTK_SUCCESS;
	} else {
		ret = usbh_uac_parse_u32(arg, 100U, &val);
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUAC=vol,<0..100|up|down>[,<play|record>]\n");
		return -RTK_ERR_BADARG;
	}
	chan = (stream == USBH_UAC_PLAYBACK) ? &uac_ctx.playback : &uac_ctx.record;

	/* Shell context, i.e. a thread of its own: excluded from a concurrent teardown like the workers */
	if (uac_lock(uac_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	ch = usbh_uac_ctrl_ch(stream, USB_UAC1_CONTROL_VOLUME);
	if (ch < 0) {
		uac_unlock(uac_ctrl_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}

	/* A step starts from the volume the device holds, not from one assumed at attach: a device keeps its own
	   volume, e.g. 0 dB, and stepping from an assumed 50% would drop it at once. The last value the device
	   accepted when it can not be read. Saturated at both ends */
	if (step != 0U) {
		ret = usbh_uac_get_volume_percent(stream, &percent);
		if (ret == RTK_SUCCESS) {
			chan->cur_volume = percent;
		} else {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Get vol fail %d, use local\n", ret);
		}
	}
	if (step == 1U) {
		val = (chan->cur_volume > (100U - USBH_UAC_VOL_STEP)) ? 100U : (chan->cur_volume + USBH_UAC_VOL_STEP);
	} else if (step == 2U) {
		val = (chan->cur_volume < USBH_UAC_VOL_STEP) ? 0U : (chan->cur_volume - USBH_UAC_VOL_STEP);
	}

	ret = usbh_uac_set_volume(stream, (u8)val);
	if (ret != RTK_SUCCESS) {
		uac_unlock(uac_ctrl_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Vol fail %d\n", ret);
		return -RTK_ERR_IO;
	}
	chan->cur_volume = (u8)val;

	/* Read back what the device took */
	ret = usbh_uac_get_volume_percent(stream, &percent);
	if (ret == RTK_SUCCESS) {
		val = percent;
	} else {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Vol readback fail\n");
	}
	uac_unlock(uac_ctrl_mutex);

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s vol %u\n", (stream == USBH_UAC_PLAYBACK) ? "Play" : "Record", val);
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHUAC=mute[,<0|1|on|off>][,<play|record>]: set or toggle the mute and read it back
  * @param  argc: Token count, the subcommand included
  * @param  argv: Tokens
  * @retval RTK_SUCCESS or a negative error
  */
static int usbh_uac_cmd_mute(u16 argc, u8 *argv[])
{
	uac_chan_ctx_t *chan;
	u8 stream = USBH_UAC_PLAYBACK;
	u8 toggle = 0U;
	u8 val = 0U;
	u8 cur;
	int ch;
	int ret = RTK_SUCCESS;

	/* A bool second token is the value, else it must be the stream; with both the order is fixed */
	if (argc == 1U) {
		toggle = 1U;
	} else if (argc == 2U) {
		if (usbh_uac_parse_bool((const char *)argv[1], &val) != RTK_SUCCESS) {
			toggle = 1U;
			ret = usbh_uac_parse_stream((const char *)argv[1], &stream);
		}
	} else if ((argc != 3U) || (usbh_uac_parse_bool((const char *)argv[1], &val) != RTK_SUCCESS)) {
		ret = -RTK_ERR_BADARG;
	} else {
		ret = usbh_uac_parse_stream((const char *)argv[2], &stream);
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUAC=mute[,<0|1|on|off>][,<play|record>]\n");
		return -RTK_ERR_BADARG;
	}
	chan = (stream == USBH_UAC_PLAYBACK) ? &uac_ctx.playback : &uac_ctx.record;

	if (uac_lock(uac_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	ch = usbh_uac_ctrl_ch(stream, USB_UAC1_CONTROL_MUTE);
	if (ch < 0) {
		uac_unlock(uac_ctrl_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}

	if (toggle != 0U) {
		/* Toggle the device state; the last one it accepted when it can not be read */
		ret = usbh_uac_get_mute(stream, (u8)ch, &cur);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Get mute fail %d, use local\n", ret);
			cur = chan->mute;
		}
		val = (cur != 0U) ? 0U : 1U;
	}

	ret = usbh_uac_set_mute(stream, val);
	if (ret != RTK_SUCCESS) {
		uac_unlock(uac_ctrl_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Mute fail %d\n", ret);
		return -RTK_ERR_IO;
	}
	chan->mute = val;

	if (usbh_uac_get_mute(stream, (u8)ch, &cur) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Mute readback fail\n");
		cur = val;
	}
	uac_unlock(uac_ctrl_mutex);

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s mute %s\n", (stream == USBH_UAC_PLAYBACK) ? "Play" : "Record", (cur != 0U) ? "on" : "off");
	return RTK_SUCCESS;
}

/**
  * @brief  Refresh the volume and mute of one stream from the device
  * @note   Under the ctrl lock. A stream or control the device lacks, or a read that fails, keeps the last value.
  * @param  chan:   Stream state
  * @param  stream: USBH_UAC_PLAYBACK or USBH_UAC_RECORD
  * @retval None
  */
static void usbh_uac_sync_ctrl(uac_chan_ctx_t *chan, u8 stream)
{
	u8 val;
	int ch;
	int ret;

	ret = usbh_uac_get_volume_percent(stream, &val);
	if (ret == RTK_SUCCESS) {
		chan->cur_volume = val;
	}
	ch = usbh_uac_ctrl_ch(stream, USB_UAC1_CONTROL_MUTE);
	if (ch >= 0) {
		ret = usbh_uac_get_mute(stream, (u8)ch, &val);
		if (ret == RTK_SUCCESS) {
			chan->mute = (val != 0U) ? 1U : 0U;
		}
	}
}

/**
  * @brief  AT+USBHUAC=status: print the state, also without a device
  * @note   The volume and mute are read from an attached device, a device keeps its own across an attach
  * @retval RTK_SUCCESS
  */
static int usbh_uac_cmd_status(void)
{
	if ((uac_ctx.is_ready != 0U) && (uac_lock(uac_ctrl_mutex) == RTK_SUCCESS)) {
		usbh_uac_sync_ctrl(&uac_ctx.playback, USBH_UAC_PLAYBACK);
		usbh_uac_sync_ctrl(&uac_ctx.record, USBH_UAC_RECORD);
		uac_unlock(uac_ctrl_mutex);
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "attached: %s\n", (uac_ctx.is_ready != 0U) ? "yes" : "no");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play: %s\n", (uac_ctx.playback.on != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: %s\n", (uac_ctx.record.on != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play mute: %s\n", (uac_ctx.playback.mute != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play vol: %u\n", uac_ctx.playback.cur_volume);
	RTK_LOGS(TAG, RTK_LOG_INFO, "record mute: %s\n", (uac_ctx.record.mute != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "record vol: %u\n", uac_ctx.record.cur_volume);
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHUAC dispatcher
  * @param  argc: Token count
  * @param  argv: Tokens, argv[0] is the subcommand
  * @retval RTK_SUCCESS or a negative error
  */
static int usbh_uac_cmd(u16 argc, u8 *argv[])
{
	const char *cmd = (argc != 0U) ? (const char *)argv[0] : NULL;

	if (cmd == NULL) {
		usbh_uac_cmd_usage();
		return -RTK_ERR_BADARG;
	}
	if ((_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		usbh_uac_cmd_usage();
		return RTK_SUCCESS;
	}

	/* Refused while the app is not running, a hotplug reinit is fine */
	if (uac_app.state != USB_APP_STATE_RUNNING) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not running\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "status") == 0) {
		return usbh_uac_cmd_status();
	}
	if ((_stricmp(cmd, "play") != 0) && (_stricmp(cmd, "record") != 0) && (_stricmp(cmd, "vol") != 0) && (_stricmp(cmd, "mute") != 0)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBHUAC=help\n", cmd);
		return -RTK_ERR_BADARG;
	}
	if (uac_ctx.is_ready == 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "play") == 0) {
		return usbh_uac_cmd_switch(&uac_ctx.playback, uac_ctx.playback_start_sema, (argc == 2U) ? (const char *)argv[1] : NULL);
	}
	if (_stricmp(cmd, "record") == 0) {
		return usbh_uac_cmd_switch(&uac_ctx.record, uac_ctx.record_start_sema, (argc == 2U) ? (const char *)argv[1] : NULL);
	}
	if (_stricmp(cmd, "vol") == 0) {
		return usbh_uac_cmd_vol(argc, argv);
	}
	return usbh_uac_cmd_mute(argc, argv);
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void usbh_uac_atcmd(u16 argc, char **argv)
{
	int ret = usbh_uac_cmd((argc != 0U) ? (argc - 1U) : 0U, (u8 **)&argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the UAC host, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_uac_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UAC demo start\n");

	return uac_start();
}

/**
  * @brief  Stop the UAC host and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbh_uac_stop(void)
{
	u32 workers = 2U;

	if (usb_app_ctx_claim_stop(&uac_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&uac_app);
	}

	/* Play/record threads: parked on their start sema, or failing fast on the closed gate */
	rtos_sema_give(uac_ctx.playback_start_sema);
	rtos_sema_give(uac_ctx.record_start_sema);
#if USBH_UAC_HOT_PLUG_TEST
	/* Hotplug thread: parked on detach, or inside a rebuild that checks quit */
	rtos_sema_give(uac_ctx.detach_sema);
	workers++;
#endif
	if (usb_app_ctx_join(&uac_app, workers) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone. The stack is down already if the hotplug thread left mid-rebuild. */
	uac_stack_deinit();
	uac_free_resource();
	usb_app_ctx_end(&uac_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UAC demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Entry point for the USB host UAC demo.
  *         Spawns the bootstrap thread and returns immediately.
  *         Safe to call once during application startup.
  */
void example_usbh_uac(void)
{
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UAC demo start\n");

	ret = rtos_task_create(&task, "usbh_uac_thread",
						   example_usbh_uac_thread, NULL,
						   USBH_UAC_INIT_THREAD_STACK_SIZE, USBH_UAC_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH UAC thread fail\n");
	}
}

