/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "platform_stdlib.h"
#include "basic_types.h"
#include "os_wrapper.h"
#include "usbh_uvc.h"
#include "usbh_uac.h"
#include "atcmd_service.h"
#include "usb_app.h"
#include "usb_audio_adapter.h"
#include "example_usbh_composite_uvc_uac.h"


/* Private defines -----------------------------------------------------------*/

/**
 * @brief Enable hot-plug support for memory leak testing
 * When enabled, the system will automatically reinitialize after device removal
 */
#define USBH_UVC_UAC_HOT_PLUG_TEST            1

/* Volume step of vol,up|down in percent, and the volume a stream starts from while the device volume can not be read */
#define USBH_UAC_VOL_STEP                     10U
#define USBH_UAC_VOL_INIT                     50U

/**
 * @brief Statistics print interval in milliseconds
 * Video/play/record threads log their loop counters once per this period
 */
#define USBH_UAC_DEBUG_TRACE_STEP             10000U

/**
 * @brief Minimum interval in milliseconds between statistics prints triggered by an error
 * A changed play err counter, or a record period without data, is logged this soon
 */
#define USBH_UAC_DEBUG_TRACE_ERR_STEP         1000U
/* Back-off (ms) before a stream that failed on an attached device is restarted */
#define USBH_UAC_RECOVER_DELAY_MS             500U

/**
 * @brief Time to wait after an async set_mute/set_volume before issuing the
 *        sync read-back. The set path is event-driven via SOF, so we give the
 *        state machine a few SOFs to flush before querying.
 */
#define USBH_UAC_VERIFY_SETTLE_MS             50

/**
 * @brief Number of frames for ISOC transfer buffer
 * Affects latency and buffer size for audio streaming
 */
#define USBH_UAC_FRAME_CNT                    20

/**
 * @brief Record buffer size for audio capture
 */
#define USBH_UAC_RECORD_BUFFER_SIZE           1024

/* UAC playback configuration: preferred channel count and sampling frequency.
 * The stream thread iterates the device's advertised format list and selects
 * the entry that matches these values; falls back to index 0 if not found. */
#define USBH_UAC_PLAYBACK_CHANNELS            2
#define USBH_UAC_PLAYBACK_BITWIDTH            16
#define USBH_UAC_PLAYBACK_SAMPLING_FREQ       48000

/* UAC capture configuration: this camera is mono-only (CH=1); 48kHz is fmt[5]. */
#define USBH_UAC_REC_CHANNELS                 1
#define USBH_UAC_REC_BITWIDTH                 16
#define USBH_UAC_REC_SAMPLING_FREQ            48000

/* UVC stream configuration.
 * Must name a resolution the camera actually advertises for the requested
 * format, otherwise the device silently negotiates down in PROBE and the
 * returned bFrameIndex no longer matches what was asked for. */
#define USBH_UVC_STREAM_WIDTH                 1920
#define USBH_UVC_STREAM_HEIGHT                1080
#define USBH_UVC_STREAM_FRAMERATE             30
#define USBH_UVC_STREAM_INDEX                 0

/* Frame buffer size in bytes.
 * H264 @ 1080p 30 fps: I-frames peak well under 250 KB. A build may override it, e.g. for a
 * board without PSRAM. */
#ifndef USBH_UVC_FRAME_BUF_SIZE
#define USBH_UVC_FRAME_BUF_SIZE               (250 * 1024)
#endif

/* Ctrl setup timeouts: UVC Probe/Commit callback and UAC CLASS_REQUEST ready */
#define USBH_COMPOSITE_CTRL_TIMEOUT_MS        2000U

/* Silence buffer size for playback demo (bytes per usbh_uac_playback_queue call) */
#define USBH_UAC_SILENCE_BUF_SIZE             256U

/* Timeout passed to usbh_uac_playback_queue / usbh_uac_record_dequeue, in milliseconds */
#define USBH_UAC_WRITE_TIMEOUT_MS             10U
#define USBH_UAC_READ_TIMEOUT_MS              1000U

/* Inter-iteration delay in the play data loop */
#define USBH_UAC_PLAYBACK_LOOP_DELAY_MS       10U

/* Polling delay when usbh_uvc_get_frame returns NULL */
#define USBH_UVC_FRAME_POLL_DELAY_MS          1U

/* Polling delay used by the ctrl thread while waiting for the device to detach */
#define USBH_COMPOSITE_DETACH_POLL_MS         50U

/* Thread priority definitions (higher number = higher priority) */
#define USBH_UAC_PLAYBACK_THREAD_PRIORITY     4       /* Audio playback thread */
#define USBH_UAC_RECORD_THREAD_PRIORITY       4       /* Audio record thread */
#define USBH_UVC_CTRL_THREAD_PRIORITY         3       /* UVC/UAC ctrl setup thread */
#define USBH_UVC_STREAM_THREAD_PRIORITY       3       /* UVC frame data thread */
#define USBH_UVC_UAC_MAIN_THREAD_PRIORITY     5       /* USB host main thread */
#define USBH_UVC_UAC_HOTPLUG_THREAD_PRIORITY  6       /* Hot-plug detection thread */

/* Thread stack sizes in bytes */
#define USBH_UVC_CTRL_THREAD_STACK_SIZE        1024U   /* UVC/UAC ctrl setup thread, runs usbh_uvc_set_param() and its control requests */
#define USBH_UVC_STREAM_THREAD_STACK_SIZE      512U    /* UVC frame data thread, measured used=264B */
#define USBH_UVC_UAC_MAIN_TASK_STACK_SIZE      1024U
#define USBH_UAC_PLAYBACK_THREAD_STACK_SIZE    1024U
#define USBH_UAC_RECORD_THREAD_STACK_SIZE      2048U
#define USBH_UVC_UAC_HOTPLUG_THREAD_STACK_SIZE 768U
#define USBH_UVC_UAC_INIT_THREAD_STACK_SIZE    1024U

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int composite_cmd(u16 argc, u8 *argv[]);
static void composite_atcmd(u16 argc, char **argv);

static void example_usbh_uac_uvc_thread(void *param);
static void uvc_uac_ctrl_thread(void *param);
static void uvc_stream_thread(void *param);
static void uac_playback_thread(void *param);
static void uac_record_thread(void *param);
#if USBH_UVC_UAC_HOT_PLUG_TEST
static void uvc_uac_hotplug_thread(void *param);
#endif
static void composite_wake_workers(void);
static void composite_free_sema(void);
static int uvc_cb_init(void);
static void uvc_cb_deinit(void);
static void uvc_cb_attached(void);
static void uvc_cb_detached(void);
static void uvc_cb_setup(void);
static void uvc_cb_setparam(int status);
static int uac_cb_init(void);
static void uac_cb_deinit(void);
static void uac_cb_attached(void);
static void uac_cb_detached(void);
static void uac_cb_setup(void);
static void uac_cb_process(usb_host_t *host, u8 msg);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "COMP";

/**
 * @brief Semaphore signaled when device is detached
 * Used to trigger hot-plug reinitialization sequence
 */
static rtos_sema_t uvc_uac_detach_sema;

/**
 * @brief Semaphore signaled when playback device setup is complete
 * Indicates audio playback can begin
 */
static rtos_sema_t uac_playback_start_sema;

/**
 * @brief Semaphore signaled when record device setup is complete
 * Indicates audio capture can begin
 */
static rtos_sema_t uac_record_start_sema;

/**
 * @brief Semaphore signaled when UVC setup is complete
 * Indicates video streaming can begin
 */
static rtos_sema_t uvc_stream_start_sema;

/**
 * @brief Semaphore signaled when UVC set_param (Probe/Commit/SET_INTERFACE) completes
 */
static rtos_sema_t uvc_setparam_sema;

/**
 * @brief Semaphore signaled when UAC CLASS_REQUEST setup completes.
 * The ctrl thread waits on this before issuing usbh_uac_set_format() so
 * that it does not race with the UAC class driver's own setup transfers.
 */
static rtos_sema_t uac_ready_sema;

/**
 * @brief Semaphore signaled by the ctrl thread after full UVC+UAC setup.
 * Releases the UVC frame data thread to begin get/put frame loop.
 */
static rtos_sema_t uvc_data_start_sema;

/* Every sema above: created by each start, deleted by the stop once no worker is left */
static rtos_sema_t *const composite_sema[] = {
	&uvc_uac_detach_sema, &uac_playback_start_sema, &uac_record_start_sema, &uvc_stream_start_sema,
	&uvc_setparam_sema, &uac_ready_sema, &uvc_data_start_sema,
};

/**
 * @brief Status reported by the UVC set_param callback (RTK_SUCCESS / -RTK_ERR_IO)
 */
/* Written by uvc_cb_setparam (class/core context), read by the ctrl thread
   after it takes uvc_setparam_sema. Under SMP those are different cores, so
   volatile keeps the reader from using a value cached before the callback ran. */
static volatile int uvc_setparam_status;

/**
 * @brief UVC stream context for set_param / start
 */
static usbh_uvc_s_ctx_t uvc_s_ctx;

/**
 * @brief Flag indicating device is ready for data transfer
 * Set after successful device enumeration and configuration
 * Reset when device is removed
 */
static __IO int uvc_uac_is_ready = 0;

/* IN format the ctrl thread negotiated, ch_cnt 0 for none. Written before it gives
   uac_record_start_sema and read by the record thread after taking it, so the
   sema orders the access and no lock is needed. */
static usbh_uac_audio_fmt_t uac_rec_fmt;

/* Serializes the USB stack bring up / tear down against the class API callers.
   usbh_uac_deinit() frees the ISOC ring buffers and the per-direction format
   tables, usbh_uvc_deinit() frees the video frame buffers that
   usbh_uvc_get_frame()/_put_frame() hand out, and usbh_deinit() memset()s the
   whole host handle. Each class API only checks its own ready state on entry, so
   under SMP a worker on core 1 can be past that check while core 0 frees what it
   walks. The workers must be excluded by lock, not by core.
   Split four ways - video, playback, capture and the control/setup path - so the
   streams still run concurrently; a single lock would serialize video against
   audio for no reason. The teardown takes all four, always in the order video,
   play, record, ctrl. Each worker takes exactly one at a time, never two, so a
   fixed order here is enough to rule out a cycle.
   Created by the first start and never deleted: an AT caller can not be joined by
   the example, so there is no point in time at which these mutexes are provably
   unreferenced. composite_stack_ready is the gate that keeps callers off the stack. */
static rtos_mutex_t composite_video_mutex = NULL;
static rtos_mutex_t composite_playback_mutex = NULL;
static rtos_mutex_t composite_record_mutex = NULL;
static rtos_mutex_t composite_ctrl_mutex = NULL;

/* 1: the whole stack is up and the class APIs may be called. Cleared before any
   tear down, so a non-zero value also implies the four mutexes are valid. */
static volatile u8 composite_stack_ready = 0;

/* Set by the teardown BEFORE it takes the locks, so a worker inside a streaming
   loop gives up its round instead of re-taking a lock between frames and starving
   the teardown out. */
static volatile u8 composite_teardown = 0;

/* Start/stop state: example_usbh_composite_uvc_uac_stop(), or the hotplug thread when the
   stack can not be rebuilt, sets quit, wakes every worker and joins them. quit also makes
   the workers leave their loops for good. */
static usb_app_ctx_t composite_app;

static const usbh_config_t usbh_cfg = {
	.speed = USB_SPEED_HIGH,
	.ext_intr_enable = USBH_SOF_INTR,
	.isr_priority = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_UVC_UAC_MAIN_TASK_STACK_SIZE,
	.main_task_priority = USBH_UVC_UAC_MAIN_THREAD_PRIORITY,
	.tick_source = USBH_SOF_TICK,
	.class_num = 2U,   /* UVC + UAC */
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

static const usbh_uvc_config_t uvc_cfg_ctx = {
	.frame_buf_size = USBH_UVC_FRAME_BUF_SIZE,
#if USBH_UVC_USE_HW
	.hw_isr_pri = INT_PRI_MIDDLE,
#endif
};

static const usbh_uvc_cb_t uvc_cb = {
	.init = uvc_cb_init,
	.deinit = uvc_cb_deinit,
	.attached = uvc_cb_attached,
	.detached = uvc_cb_detached,
	.setup = uvc_cb_setup,
	.set_param = uvc_cb_setparam,
};

static const usbh_uac_cb_t uac_cb = {
	.init = uac_cb_init,
	.deinit = uac_cb_deinit,
	.attached = uac_cb_attached,
	.detached = uac_cb_detached,
	.setup = uac_cb_setup,
};

static const usbh_uac_config_t uac_class_cfg = {
	.isoc_in_frm_cnt = USBH_UAC_FRAME_CNT,
	.isoc_out_frm_cnt = USBH_UAC_FRAME_CNT,
};

static const usbh_cb_t usbh_usr_cb = {
	.event = uac_cb_process
};

/**
 * @brief Global record buffer for audio capture
 */
static u8 uac_record_buffer[USBH_UAC_RECORD_BUFFER_SIZE];

/**
 * @brief Count of transfer errors
 */
static int uac_err_count;

/**
 * @brief Total number of complete audio playback loops
 */
static u32 uac_playback_count = 0;

/**
 * @brief Total number of complete audio record loops
 */
static u32 uac_record_count = 0;

/**
 * @brief Total number of UVC frames received
 */
static u32 uvc_frame_count = 0;

/**
 * @brief Handle for audio playback thread (resident)
 */
static rtos_task_t uac_playback_task = NULL;

/**
 * @brief Handle for audio record thread (resident)
 */
static rtos_task_t uac_record_task = NULL;

/**
 * @brief Handle for UVC/UAC ctrl setup thread (resident)
 */
static rtos_task_t uvc_ctrl_task = NULL;

/**
 * @brief Handle for UVC frame data thread (resident)
 */
static rtos_task_t uvc_stream_task = NULL;

static rtos_task_t uvc_uac_hotplug_task = NULL;

/* Per stream state of the AT commands, reset on every attach */
typedef struct {
	u8 cur_volume;          /*!< Last volume percentage [0..100] the device accepted */
	u8 mute;                /*!< Last mute state the device accepted */
	__IO u8 on;             /*!< Stream switch of AT+USBHUVCUAC=play|record: play on, record off after attach */
	__IO u8 configured;     /*!< 1 once the ctrl thread selected the stream format, so the switch may start it */
} uac_chan_ctx_t;

static uac_chan_ctx_t uac_playback_ctx = {.cur_volume = USBH_UAC_VOL_INIT};

static uac_chan_ctx_t uac_record_ctx = {.cur_volume = USBH_UAC_VOL_INIT};

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not. Static and used:
   the section, kept by the linker, is the only user, and the name stays local in a usb_drd image */
ATCMD_TABLE_DATA_SECTION
__attribute__((used)) static const log_item_t usbh_composite_uvc_uac_cmd_table[] = {
	{"+USBHUVCUAC", composite_atcmd},
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Take one of the per-path stack locks if the class API may be used
  * @note   Gates on composite_stack_ready BEFORE touching the mutex: the handle is
  *         still NULL if the example never started, and the flag is already cleared
  *         if a teardown is pending. A hotplug right after this check is harmless,
  *         the mutex stays valid and the re-check under it catches the loss.
  * @param  lock: One of composite_video_mutex / _play_mutex / _record_mutex / _ctrl_mutex
  * @retval RTK_SUCCESS when the lock is held and the stack is usable, -RTK_ERR_IO when
  *         the caller must give up without unlocking
  */
static int composite_lock(rtos_mutex_t lock)
{
	if ((composite_stack_ready == 0U) || (composite_teardown != 0U) || (composite_app.quit != 0U) || (lock == NULL)) {
		return -RTK_ERR_IO;
	}

	if (rtos_mutex_take(lock, RTOS_MAX_TIMEOUT) != RTK_SUCCESS) {
		/* Not held: the caller gives up and must not unlock */
		return -RTK_ERR_IO;
	}

	if ((composite_stack_ready == 0U) || (composite_teardown != 0U) || (composite_app.quit != 0U)) {
		/* Lost the race against a teardown or a stop */
		rtos_mutex_give(lock);
		return -RTK_ERR_IO;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Release a lock taken by composite_lock()
  * @param  lock: The same handle that was passed to composite_lock()
  * @retval None
  */
static void composite_unlock(rtos_mutex_t lock)
{
	rtos_mutex_give(lock);
}

/**
 * @brief Handle for hot-plug monitoring thread
 */
#if USBH_UVC_UAC_HOT_PLUG_TEST
#endif

/**
 * @brief USB host controller configuration
 * Defines hardware parameters and priorities.
 * class_num = 2 because the example registers two independent standard class
 * drivers (UVC + UAC) to the host core - there is no composite class layer.
 */

/**
 * @brief UVC global context (frame buffer sizing at init time)
 */

/**
 * @brief UVC (USB Video Class) callback configuration
 */

/**
 * @brief UAC (USB Audio Class) callback configuration
 */

/**
 * @brief General USB host event callbacks
 */

/**
  * @brief  UVC class init callback, invoked once when the UVC class driver is
  *         registered to the USB host stack.
  * @retval Status
  */
static int uvc_cb_init(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC INIT\n");
	return RTK_SUCCESS;
}

/**
  * @brief  UVC class deinit callback.
  */
static void uvc_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC DEINIT\n");
}

/**
  * @brief  UVC attach callback, fired when a UVC-capable device is plugged in.
  */
static void uvc_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC ATTACH\n");
	uvc_frame_count = 0;
}

/**
  * @brief  UVC detach callback, fired when the device is unplugged.
  */
static void uvc_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC DETACH frames=%d\n", uvc_frame_count);
	uvc_uac_is_ready = 0;
	/* Halt ISOC; frame buffers remain (freed only by usbh_uvc_deinit). */
	usbh_uvc_stop(USBH_UVC_STREAM_INDEX);
}

/**
  * @brief  UVC setup callback, fired after device enumeration and class
  *         setup completes. Marks the device ready and wakes the stream thread.
  */
static void uvc_cb_setup(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC SETUP\n");
	uvc_uac_is_ready = 1;
	rtos_sema_give(uvc_stream_start_sema);
}

/**
  * @brief  UVC set_param callback, fired after Probe/Commit/SET_INTERFACE
  *         negotiation completes.
  * @param  status: RTK_SUCCESS on success, -RTK_ERR_NOMEM or -RTK_ERR_IO on failure.
  * @retval Status
  */
static void uvc_cb_setparam(int status)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC setparam status=%d\n", status);
	uvc_setparam_status = status;
	rtos_sema_give(uvc_setparam_sema);
}

/**
  * @brief  UAC class init callback.
  * @retval Status
  */
static int uac_cb_init(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC INIT\n");
	return RTK_SUCCESS;
}

/**
  * @brief  UAC class deinit callback.
  */
static void uac_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC DEINIT\n");
}

/**
  * @brief  UAC attach callback.
  */
static void uac_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC ATTACH\n");
	uac_playback_count = 0;
	uac_record_count = 0;
	/* Defaults of every new device: play on, record off, the volume and mute values the AT commands assume */
	uac_playback_ctx.on = 1U;
	uac_record_ctx.on = 0U;
	uac_playback_ctx.configured = 0U;
	uac_record_ctx.configured = 0U;
	uac_playback_ctx.cur_volume = USBH_UAC_VOL_INIT;
	uac_record_ctx.cur_volume = USBH_UAC_VOL_INIT;
	uac_playback_ctx.mute = 0U;
	uac_record_ctx.mute = 0U;
}

/**
  * @brief  UAC detach callback.
  */
static void uac_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC DETACH played=%d rec=%d\n",
			 uac_playback_count, uac_record_count);

	uvc_uac_is_ready = 0;

	usbh_uac_playback_stop();
	usbh_uac_record_stop();

	/* Unblock data threads if they are still waiting for ctrl setup to complete */
	rtos_sema_give(uac_playback_start_sema);
	rtos_sema_give(uac_record_start_sema);

#if USBH_UVC_UAC_HOT_PLUG_TEST
	rtos_sema_give(uvc_uac_detach_sema);
#endif
}

/**
  * @brief  UAC setup callback, fired after device enumeration.
  */
static void uac_cb_setup(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC SETUP\n");

	uvc_uac_is_ready = 1;

	/* Signal the UVC stream thread that UAC CLASS_REQUEST setup is done. */
	rtos_sema_give(uac_ready_sema);
}

/**
  * @brief  Generic USB host process callback.
  * @param  host: USB host handle (unused).
  * @param  msg:  Event identifier dispatched by the host core.
  * @retval Status
  */
static void uac_cb_process(usb_host_t *host, u8 msg)
{
	UNUSED(host);

	switch (msg) {
	case USBH_EVENT_DISCONNECTED:
		uvc_uac_is_ready = 0;
		break;

	case USBH_EVENT_CONNECTED:
		break;

	case USBH_EVENT_PROBE_FAIL:
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Probe Fail\n");
		uvc_uac_is_ready = 0;
		break;

	default:
		break;
	}
}

/**
  * @brief  Composite ctrl setup thread (UVC + UAC).
  *
  *         Handles all ep0 control transfers for each attach cycle:
  *           1. UVC Probe/Commit/SET_INTERFACE (usbh_uvc_set_param, async, cb-waited)
  *           2. UVC ISOC data start            (usbh_uvc_start)
  *           3. UAC OUT SET_INTERFACE          (usbh_uac_set_format, blocking)
  *           4. UAC IN  SET_INTERFACE          (usbh_uac_set_format, blocking)
  *           5. UAC playback data start        (usbh_uac_playback_start)
  *           6. UAC capture data start         (usbh_uac_record_start)
  *         After all ctrl work, releases the three data threads via semaphores and
  *         waits idle until the device detaches or app exits.
  * @param  param: Unused.
  * @retval None
  */
static void uvc_uac_ctrl_thread(void *param)
{
	const usbh_uac_audio_fmt_t *fmt_out = NULL;
	const usbh_uac_audio_fmt_t *fmt_in = NULL;
	u32 freq;
	u8 is_streaming = 0U;
	u8 is_playing = 0U;
	u8 is_recording = 0U;
	u8 do_ctrl_setup = 0U;
	u8 setparam_ok = 0U;
	u8 uac_ready;
	u8 fmt_cnt = 0U;
	u8 i = 0U;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Ctrl wait setup\n");
		do_ctrl_setup = 0U;
		uac_rec_fmt.ch_cnt = 0U;

		if (rtos_sema_take(uvc_stream_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		/* cppcheck-suppress oppositeInnerCondition ; volatile: the stop owner sets this from another core while we block on the sema above */
		if (composite_app.quit != 0U) {
			break;
		}

		if (uvc_uac_is_ready != 0U) {
			do_ctrl_setup = 1U;
		} else {
			RTK_LOGS(TAG, RTK_LOG_WARN, "UVC not ready\n");
		}

		if (composite_teardown != 0U) {
			do_ctrl_setup = 0U;
		}

		/* Wait for UAC CLASS_REQUEST setup to finish (usually already done). Done before the
		   ctrl lock: the wait touches no stack state and composite_lock() re-checks
		   stack_ready/teardown afterwards, so a teardown is not held up by it. */
		uac_ready = 1U;
		if ((do_ctrl_setup != 0U) && (rtos_sema_take(uac_ready_sema, USBH_COMPOSITE_CTRL_TIMEOUT_MS) != RTK_SUCCESS)) {
			uac_ready = 0U;
		}

		if ((do_ctrl_setup != 0U) && (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS)) {
			/* Stack went away between the ready check and here */
			do_ctrl_setup = 0U;
		}

		if (do_ctrl_setup != 0U) {
			/* The negotiation runs under the ctrl lock, except for the wait on the UVC
			   set_param result: that wait touches no stack state, so the lock is dropped
			   across it and a teardown is not held up by it. A teardown still waits for an
			   in-flight UAC set_format: up to two control transfers (SET_INTERFACE, SET_CUR
			   sampling frequency), each bounded by USBH_CTRL_XFER_TIMEOUT_MS, but never for a
			   data stream. */
			if (uac_ready == 0U) {
				if ((!usbh_uac_is_playback_supported()) && (!usbh_uac_is_record_supported())) {
					RTK_LOGS(TAG, RTK_LOG_INFO, "UVC-only device (no UAC attached)\n");
				} else {
					RTK_LOGS(TAG, RTK_LOG_WARN, "UAC setup timeout, continuing anyway\n");
				}
			}

			/* 1. UVC set_param: Probe/Commit/SET_INTERFACE (async, result via cb) */
			RTK_LOGS(TAG, RTK_LOG_INFO, "UVC set param (%dx%d@%dfps)\n",
					 USBH_UVC_STREAM_WIDTH, USBH_UVC_STREAM_HEIGHT, USBH_UVC_STREAM_FRAMERATE);
			uvc_s_ctx.width = USBH_UVC_STREAM_WIDTH;
			uvc_s_ctx.height = USBH_UVC_STREAM_HEIGHT;
			uvc_s_ctx.frame_rate = USBH_UVC_STREAM_FRAMERATE;
			uvc_s_ctx.fmt_type = USBH_UVC_FORMAT_H264;
			uvc_s_ctx.frame_buf_size = USBH_UVC_FRAME_BUF_SIZE;
			if (usbh_uvc_set_param(&uvc_s_ctx, USBH_UVC_STREAM_INDEX) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "UVC setparam req fail\n");
				setparam_ok = 0U;
			} else {
				composite_unlock(composite_ctrl_mutex);
				setparam_ok = (rtos_sema_take(uvc_setparam_sema, USBH_COMPOSITE_CTRL_TIMEOUT_MS) == RTK_SUCCESS) ? 1U : 0U;
				if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
					/* Stack went away during the wait: skip the rest of this round */
					do_ctrl_setup = 0U;
				}
			}

			if (do_ctrl_setup == 0U) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Ctrl setup aborted\n");
			} else if (setparam_ok == 0U) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "UVC setparam fail/timeout\n");
			} else if (uvc_setparam_status != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "UVC setparam fail=%d\n", uvc_setparam_status);
			} else {
				/* 2. UVC start: begin ISOC video data transfer. is_streaming gates the
				 * release of the frame data thread, so it must only be set when the
				 * stream really started - usbh_uvc_get_frame() is not safe before it. */
				if (usbh_uvc_start(USBH_UVC_STREAM_INDEX) != RTK_SUCCESS) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "UVC start fail\n");
				} else {
					is_streaming = 1U;
					RTK_LOGS(TAG, RTK_LOG_INFO, "UVC streaming started\n");
				}
			}

			/* 3. UAC OUT SET_INTERFACE (blocking ctrl), skipped once a stop is claimed */
			if ((do_ctrl_setup != 0U) && (composite_app.quit == 0U) && (usbh_uac_is_playback_supported())) {
				fmt_out = usbh_uac_get_formats(USBH_UAC_PLAYBACK, &fmt_cnt);
				if ((fmt_out != NULL) && (fmt_cnt > 0U)) {
					RTK_LOGS(TAG, RTK_LOG_INFO, "Play fmt list:\n");
					for (i = 0U; i < fmt_cnt; i++) {
						RTK_LOGS(TAG, RTK_LOG_INFO, "[%d] CH=%d BW=%d FREQ=%d-%d\n",
								 i, fmt_out[i].ch_cnt, fmt_out[i].bit_width, fmt_out[i].sampling_freq, fmt_out[i].sampling_freq_max);
					}
					for (i = 0U; i < fmt_cnt; i++) {
						if ((fmt_out[i].ch_cnt == USBH_UAC_PLAYBACK_CHANNELS) &&
							(usbh_uac_is_sampling_freq_supported(&fmt_out[i], USBH_UAC_PLAYBACK_SAMPLING_FREQ))) {
							break;
						}
					}
					if (i >= fmt_cnt) {
						i = 0U;
						RTK_LOGS(TAG, RTK_LOG_WARN, "Play: %dch/%dHz not found, using fmt[0]\n",
								 USBH_UAC_PLAYBACK_CHANNELS, USBH_UAC_PLAYBACK_SAMPLING_FREQ);
					}
					/* The requested rate on a match, which may lie inside a continuous range; the
					   lower bound of fmt[0] otherwise */
					freq = (usbh_uac_is_sampling_freq_supported(&fmt_out[i], USBH_UAC_PLAYBACK_SAMPLING_FREQ)) ? USBH_UAC_PLAYBACK_SAMPLING_FREQ : fmt_out[i].sampling_freq;
					if (usbh_uac_set_format(USBH_UAC_PLAYBACK,
											fmt_out[i].ch_cnt,
											fmt_out[i].bit_width,
											freq) == RTK_SUCCESS) {
						/* 5. UAC play start, unless AT+USBHUVCUAC=play,0 switched it off; play,1 starts it then */
						uac_playback_ctx.configured = 1U;
						is_playing = 1U;
						if (uac_playback_ctx.on != 0U) {
							usbh_uac_playback_start();
							RTK_LOGS(TAG, RTK_LOG_INFO, "UAC play started\n");
						}
					} else {
						RTK_LOGS(TAG, RTK_LOG_ERROR, "Play set alt fail\n");
					}
				} else {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Play get fmt fail\n");
				}
			}

			/* 4. UAC IN SET_INTERFACE (blocking ctrl), skipped once a stop is claimed */
			if ((do_ctrl_setup != 0U) && (composite_app.quit == 0U) && (usbh_uac_is_record_supported())) {
				fmt_in = usbh_uac_get_formats(USBH_UAC_RECORD, &fmt_cnt);
				if ((fmt_in != NULL) && (fmt_cnt > 0U)) {
					RTK_LOGS(TAG, RTK_LOG_INFO, "Rec fmt list:\n");
					for (i = 0U; i < fmt_cnt; i++) {
						RTK_LOGS(TAG, RTK_LOG_INFO, "[%d] CH=%d BW=%d FREQ=%d-%d\n",
								 i, fmt_in[i].ch_cnt, fmt_in[i].bit_width, fmt_in[i].sampling_freq, fmt_in[i].sampling_freq_max);
					}
					for (i = 0U; i < fmt_cnt; i++) {
						if ((fmt_in[i].ch_cnt == USBH_UAC_REC_CHANNELS) &&
							(usbh_uac_is_sampling_freq_supported(&fmt_in[i], USBH_UAC_REC_SAMPLING_FREQ))) {
							break;
						}
					}
					if (i >= fmt_cnt) {
						i = 0U;
						RTK_LOGS(TAG, RTK_LOG_WARN, "Rec: %dch/%dHz not found, using fmt[0]\n",
								 USBH_UAC_REC_CHANNELS, USBH_UAC_REC_SAMPLING_FREQ);
					}
					/* The requested rate on a match, which may lie inside a continuous range; the
					   lower bound of fmt[0] otherwise */
					freq = (usbh_uac_is_sampling_freq_supported(&fmt_in[i], USBH_UAC_REC_SAMPLING_FREQ)) ? USBH_UAC_REC_SAMPLING_FREQ : fmt_in[i].sampling_freq;
					if (usbh_uac_set_format(USBH_UAC_RECORD,
											fmt_in[i].ch_cnt,
											fmt_in[i].bit_width,
											freq) == RTK_SUCCESS) {
						uac_rec_fmt = fmt_in[i];
						uac_rec_fmt.sampling_freq = freq;
						/* 6. UAC capture start: off after attach, AT+USBHUVCUAC=record,1 starts it */
						uac_record_ctx.configured = 1U;
						is_recording = 1U;
						if (uac_record_ctx.on != 0U) {
							usbh_uac_record_start();
							RTK_LOGS(TAG, RTK_LOG_INFO, "UAC rec started\n");
						}
					} else {
						RTK_LOGS(TAG, RTK_LOG_ERROR, "Rec set alt fail\n");
					}
				} else {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Rec get fmt fail\n");
				}
			}

			/* Negotiation done: release the ctrl lock before the long detach wait
			   below, so a teardown is not blocked for the whole session. Not held when
			   the stack went away during the UVC wait. */
			if (do_ctrl_setup != 0U) {
				composite_unlock(composite_ctrl_mutex);
			}
		}

		/* Release UAC data threads unconditionally (they guard via is_ready). */
		rtos_sema_give(uac_playback_start_sema);
		rtos_sema_give(uac_record_start_sema);

		/* Only release UVC data thread if streaming was actually started.
		 * usbh_uvc_get_frame() will crash if called before usbh_uvc_start(). */
		if (is_streaming != 0U) {
			rtos_sema_give(uvc_data_start_sema);
		}

		/* Wait for device to disappear (detach callbacks set is_ready=0) */
		while ((uvc_uac_is_ready != 0U) && (composite_app.quit == 0U)) {
			rtos_time_delay_ms(USBH_COMPOSITE_DETACH_POLL_MS);
		}

		/* Guard stops for app-exit path (detach callbacks already stopped on detach).
		   Each stop takes its own path lock, and all are best effort: on a closed
		   gate the stack is already down and the classes stopped their streams
		   themselves in the detach callbacks. */
		if (is_streaming != 0U) {
			if (composite_lock(composite_video_mutex) == RTK_SUCCESS) {
				usbh_uvc_stop(USBH_UVC_STREAM_INDEX);
				composite_unlock(composite_video_mutex);
			}
			is_streaming = 0U;
		}
		if (is_playing != 0U) {
			if (composite_lock(composite_playback_mutex) == RTK_SUCCESS) {
				usbh_uac_playback_stop();
				composite_unlock(composite_playback_mutex);
			}
			is_playing = 0U;
		}
		if (is_recording != 0U) {
			if (composite_lock(composite_record_mutex) == RTK_SUCCESS) {
				usbh_uac_record_stop();
				composite_unlock(composite_record_mutex);
			}
			is_recording = 0U;
		}

		if (composite_app.quit != 0U) {
			break;
		}
		rtos_time_delay_ms(USBH_UAC_VERIFY_SETTLE_MS);
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Ctrl thread exit\n");

	uvc_ctrl_task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  UVC frame data thread.
  *
  *         Resident thread that only pulls and releases video frames. Each
  *         attach cycle: blocks on uvc_data_start_sema until the ctrl
  *         thread has completed full UVC+UAC setup, then loops on
  *         usbh_uvc_get_frame / usbh_uvc_put_frame until the device detaches.
  * @param  param: Unused.
  * @retval None
  */
static void uvc_stream_thread(void *param)
{
	usbh_uvc_frame_t *frame = NULL;
	u32 frame_count = 0U;
	u32 debug_time = 0U;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "UVC stream wait\n");

		if (rtos_sema_take(uvc_data_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		/* cppcheck-suppress oppositeInnerCondition ; volatile: the stop owner sets this from another core while we block on the sema above */
		if (composite_app.quit != 0U) {
			break;
		}

		frame_count = 0U;
		debug_time = usb_os_get_timestamp_ms();

		while ((uvc_uac_is_ready != 0U) && (composite_app.quit == 0U)) {
			/* get_frame, the dereference and put_frame must sit in ONE lock hold:
			   the returned pointer points into the stream's frame buffers, which
			   usbh_uvc_deinit() frees. Releasing between get and put would leave a
			   borrowed frame across a teardown, and put_frame would then write to
			   freed memory. get_frame is internally bounded (it returns NULL rather
			   than blocking forever), so the hold stays short. */
			if (composite_lock(composite_video_mutex) != RTK_SUCCESS) {
				break;
			}
			frame = usbh_uvc_get_frame(USBH_UVC_STREAM_INDEX);
			if (frame != NULL) {
				frame_count++;
				uvc_frame_count++;
				if ((usb_os_get_timestamp_ms() - debug_time) >= USBH_UAC_DEBUG_TRACE_STEP) {
					debug_time = usb_os_get_timestamp_ms();
					RTK_LOGS(TAG, RTK_LOG_INFO, "UVC frames: %d (size=%d, ts=%d)\n",
							 frame_count, frame->byteused, frame->timestamp);
				}
				usbh_uvc_put_frame(frame, USBH_UVC_STREAM_INDEX);
				composite_unlock(composite_video_mutex);
			} else {
				composite_unlock(composite_video_mutex);
				rtos_time_delay_ms(USBH_UVC_FRAME_POLL_DELAY_MS);
			}
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "UVC stream stop, total frames=%d\n", frame_count);
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "UVC stream exit\n");

	uvc_stream_task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Restart a stream that failed on a device still attached
  * @note   Waits the back-off, then restarts the stream under its lock, as AT+USBHUVCUAC=play|record,1
  *         does, and wakes its data thread. Nothing to do if the device is gone, the next setup starts
  *         it, if the stream was switched off meanwhile, or if the ctrl thread never selected its format.
  * @param  chan: Stream state, &uac_playback_ctx or &uac_record_ctx
  * @retval None
  */
static void composite_uac_recover(const uac_chan_ctx_t *chan)
{
	u8 is_playback = (chan == &uac_playback_ctx) ? 1U : 0U;
	rtos_mutex_t lock = (is_playback != 0U) ? composite_playback_mutex : composite_record_mutex;

	rtos_time_delay_ms(USBH_UAC_RECOVER_DELAY_MS);
	if (composite_lock(lock) != RTK_SUCCESS) {
		return;
	}
	if ((uvc_uac_is_ready != 0U) && (chan->on != 0U) && (chan->configured != 0U)) {
		if (is_playback != 0U) {
			usbh_uac_playback_stop();
			usbh_uac_playback_start();
		} else {
			usbh_uac_record_stop();
			usbh_uac_record_start();
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "%s recover\n", (is_playback != 0U) ? "Play" : "Rec");
		rtos_sema_give((is_playback != 0U) ? uac_playback_start_sema : uac_record_start_sema);
	}
	composite_unlock(lock);
}

/**
  * @brief  Audio playback worker thread.
  * @param  param: Unused.
  * @retval None
  */
static void uac_playback_thread(void *param)
{
	static u8 silence[USBH_UAC_SILENCE_BUF_SIZE] = {0U};
	u32 playback_loop_count = 0U;
	u32 frame_size = 0U;
	u32 debug_time = 0U;
	u32 now;
	int last_err = 0;
	int ret;
	u8 show_wait = 1U;
	u8 recover = 0U;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		if (recover != 0U) {
			recover = 0U;
			composite_uac_recover(&uac_playback_ctx);
		}
		/* Not again right after a device without this stream: the thread just keeps waiting */
		if (show_wait != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play wait start\n");
		}
		show_wait = 1U;

		/* Waits until the setup thread completes all ctrl setup and calls usbh_uac_playback_start() */
		if (rtos_sema_take(uac_playback_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		/* cppcheck-suppress oppositeInnerCondition ; volatile: the stop owner sets this from another core while we block on the sema above */
		if (composite_app.quit != 0U) {
			break;
		}
		if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
			continue;
		}
		if ((uvc_uac_is_ready == 0U) || (!usbh_uac_is_playback_supported())) {
			composite_unlock(composite_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_WARN, "Play not ready or not supported\n");
			show_wait = 0U;
			continue;
		}
		if (uac_playback_ctx.on == 0U) {
			/* Switched off by AT+USBHUVCUAC=play,0: park here until play,1 gives the sema again */
			composite_unlock(composite_playback_mutex);
			show_wait = 0U;
			continue;
		}

		frame_size = usbh_uac_get_frame_size(USBH_UAC_PLAYBACK);
		composite_unlock(composite_playback_mutex);
		if ((frame_size == 0U) || (frame_size > (u32)sizeof(silence))) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Play frame %d out of range, clamp to %d\n",
					 frame_size, (u32)sizeof(silence));
			frame_size = (u32)sizeof(silence);
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "Play data start, frame=%d\n", frame_size);

		playback_loop_count = 0U;
		last_err = uac_err_count;
		debug_time = usb_os_get_timestamp_ms();
		while ((uvc_uac_is_ready != 0U) && (composite_app.quit == 0U) && (uac_playback_ctx.on != 0U)) {
			playback_loop_count++;
			uac_playback_count++;

			/* Send silence (zeros) as demo playback data. Write exactly one ISOC
			 * frame per call so the OUT buffer stays full. A negative return means the
			 * stream stopped or the device is gone; a short one means the ring buffer
			 * stayed full for the whole timeout. Back off in that case: the timeout
			 * alone does not throttle the loop when the write fails immediately. */
			if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
				break;
			}
			ret = usbh_uac_playback_queue(silence, frame_size, USBH_UAC_WRITE_TIMEOUT_MS);
			composite_unlock(composite_playback_mutex);
			if (ret < 0) {
				/* Stream stopped or device gone: a device still attached gets it restarted */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Play write err %d\n", -ret);
				recover = 1U;
				break;
			}
			if ((u32)ret != frame_size) {
				uac_err_count++;
				rtos_time_delay_ms(USBH_UAC_PLAYBACK_LOOP_DELAY_MS);
			}

			/* Every USBH_UAC_DEBUG_TRACE_STEP, or sooner once err moves */
			now = usb_os_get_timestamp_ms();
			if (((now - debug_time) >= USBH_UAC_DEBUG_TRACE_STEP) ||
				((uac_err_count != last_err) && ((now - debug_time) >= USBH_UAC_DEBUG_TRACE_ERR_STEP))) {
				debug_time = now;
				last_err = uac_err_count;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Play loop=%d err=%d\n",
						 playback_loop_count, uac_err_count);
			}
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Play data stop, loops=%d\n", playback_loop_count);
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Play exit\n");

	uac_playback_task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Audio record worker thread.
  *
  *         Resident thread that lives for the entire demo. Each iteration:
  *           1. Blocks on `uac_record_start_sema` until a device is set up.
  *           2. Takes the IN format the ctrl thread negotiated.
  *           3. Opens the local playback for monitoring, when the SDK has one.
  *           4. Pulls isochronous IN data into `uac_record_buffer` until the
  *              device disappears or the demo is shutting down.
  *           5. Tears down the IN pipeline / local playback and returns to step 1.
  * @param  param: Unused.
  * @retval None
  */
static void uac_record_thread(void *param)
{
	u32 record_loop_count = 0U;
	u32 frame_size = 0U;
	u32 total_read = 0U;
	u32 read_len = 0U;
	u32 debug_time = 0U;
	u32 last_read = 0U;
	u32 now;
	int ret = 0;
	u8 show_wait = 1U;
	u8 stalled = 0U;
	u8 recover = 0U;
	u8 have_fmt = 0U;
	usb_audio_playback_config_t playback_config;
	u32 g_track_rate = 0U;
	u32 g_track_channel = 0U;
	u32 g_track_format = 0U;
	u8 monitoring = 0U;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		if (recover != 0U) {
			recover = 0U;
			composite_uac_recover(&uac_record_ctx);
		}
		/* Not again right after a device without this stream: the thread just keeps waiting */
		if (show_wait != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec wait start\n");
		}
		show_wait = 1U;

		/* Waits until the setup thread completes all ctrl setup and calls usbh_uac_record_start() */
		if (rtos_sema_take(uac_record_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		/* cppcheck-suppress oppositeInnerCondition ; volatile: the stop owner sets this from another core while we block on the sema above */
		if (composite_app.quit != 0U) {
			break;
		}
		if (composite_lock(composite_record_mutex) != RTK_SUCCESS) {
			continue;
		}
		if ((uvc_uac_is_ready == 0U) || (!usbh_uac_is_record_supported())) {
			composite_unlock(composite_record_mutex);
			RTK_LOGS(TAG, RTK_LOG_WARN, "Rec not ready or not supported\n");
			show_wait = 0U;
			continue;
		}
		if (uac_record_ctx.on == 0U) {
			/* Off after attach and after AT+USBHUVCUAC=record,0: park here until record,1 gives the sema */
			composite_unlock(composite_record_mutex);
			show_wait = 0U;
			continue;
		}

		frame_size = usbh_uac_get_frame_size(USBH_UAC_RECORD);

		/* Monitor in the format the ctrl thread negotiated, not the first one listed */
		have_fmt = (uac_rec_fmt.ch_cnt != 0U) ? 1U : 0U;
		if (have_fmt != 0U) {
			g_track_rate = uac_rec_fmt.sampling_freq;
			g_track_channel = uac_rec_fmt.ch_cnt;
			g_track_format = uac_rec_fmt.bit_width;
		}
		/* Done with the class queries: release before the local playback setup and the
		   capture loop, which re-takes the lock per read. */
		composite_unlock(composite_record_mutex);

		if (have_fmt != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec init ch=%d rate=%d bits=%d\n",
					 g_track_channel, g_track_rate, g_track_format);

			/* Local monitoring output is optional. On any failure below the read loop still runs: capture
			   is already started in the driver, so the IN buffer must be drained or the ISOC pipe stalls. */
			playback_config.sample_rate = g_track_rate;
			playback_config.channels = (u8)g_track_channel;
			playback_config.format = (g_track_format == 24U) ? USB_AUDIO_FORMAT_PCM_24 :
									 ((g_track_format == 32U) ? USB_AUDIO_FORMAT_PCM_32 : USB_AUDIO_FORMAT_PCM_16);
			playback_config.buffer_bytes = usb_audio_playback_get_min_buffer_bytes(playback_config.sample_rate, playback_config.channels, playback_config.format) * 10U;
			if (playback_config.buffer_bytes == 0U) {
				playback_config.buffer_bytes = g_track_rate * g_track_format / 8U * g_track_channel / 1000U * 100U;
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
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec data start, frame=%d\n", frame_size);

		record_loop_count = 0U;
		total_read = 0U;
		last_read = 0U;
		stalled = 0U;
		debug_time = usb_os_get_timestamp_ms();

		while ((uvc_uac_is_ready != 0U) && (composite_app.quit == 0U) && (uac_record_ctx.on != 0U)) {
			read_len = USBH_UAC_RECORD_BUFFER_SIZE;
			if (composite_lock(composite_record_mutex) != RTK_SUCCESS) {
				break;
			}
			ret = usbh_uac_record_dequeue(uac_record_buffer, read_len, USBH_UAC_READ_TIMEOUT_MS);
			composite_unlock(composite_record_mutex);

			if (ret < 0) {
				/* Stream stopped or device gone: restarted as for play */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Rec read err %d\n", -ret);
				recover = 1U;
				break;
			}

			if (ret > 0) {
				record_loop_count++;
				uac_record_count++;
				total_read += (u32)ret;

				if (monitoring != 0U) {
					usb_audio_playback_queue(uac_record_buffer, (u32)ret, true);
				}
			}

			/* Every USBH_UAC_DEBUG_TRACE_STEP, or at once on the first period without data. A stream
			 * that stays idle, e.g. a device not recording yet, keeps the long period */
			now = usb_os_get_timestamp_ms();
			if (((now - debug_time) >= USBH_UAC_DEBUG_TRACE_STEP) ||
				((total_read == last_read) && (stalled == 0U) && ((now - debug_time) >= USBH_UAC_DEBUG_TRACE_ERR_STEP))) {
				if (total_read != last_read) {
					RTK_LOGS(TAG, RTK_LOG_INFO, "Rec loop=%d bytes=%d\n",
							 record_loop_count, total_read);
					stalled = 0U;
				} else {
					RTK_LOGS(TAG, RTK_LOG_WARN, "Rec loop=%d no data\n", record_loop_count);
					stalled = 1U;
				}
				debug_time = now;
				last_read = total_read;
			}
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec data stop, loops=%d bytes=%d\n",
				 record_loop_count, total_read);

		if (monitoring != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec track stop\n");
			usb_audio_playback_close();
			monitoring = 0U;
		}
	}

	if (monitoring != 0U) {
		usb_audio_playback_close();
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Rec exit\n");

	uac_record_task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Bring up the USB host stack: core -> each class -> TRX.
  * @note   Reused by both the initial start-up and the hotplug re-init path.
  *         usbh_start() is issued only after every class driver is registered,
  *         so the Phase-1 match sees both drivers and enumeration can proceed.
  * @retval RTK_SUCCESS on success, other HAL_Status code on failure (all partial resources rolled back)
  */
static int composite_init_stack(void)
{
	int ret;

	ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH init fail: %d\n", ret);
		return ret;
	}

	ret = usbh_uvc_init(&uvc_cb, &uvc_cfg_ctx);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "UVC init failed: %d\n", ret);
		goto exit_usbh_init;
	}

	ret = usbh_uac_init(&uac_cb, &uac_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC init fail: %d\n", ret);
		goto exit_uvc_init;
	}

	usbh_start();

	/* Open the gate as the very last step, so no worker runs against a half built
	   stack. This helper is reused by the hotplug thread, so the re-attach path
	   re-opens it here too; teardown is cleared alongside it because a worker that
	   saw neither flag would slip through. */
	composite_stack_ready = 1U;
	composite_teardown = 0U;

	return RTK_SUCCESS;

exit_uvc_init:
	usbh_uvc_deinit();
exit_usbh_init:
	usbh_deinit();
	return ret;
}

/**
  * @brief  Tear down the USB host stack, in the reverse order of
  *         composite_init_stack(): TRX -> classes -> core.
  * @note   No return value: a teardown failure has no recoverable path, so the
  *         only sequence of release calls in this example lives here.
  * @retval None
  */
static void composite_deinit_stack(void)
{
	/* Announce the teardown BEFORE contending for the locks, so a worker inside a
	   streaming loop gives up its round instead of re-taking a lock between frames
	   and starving this caller out. */
	composite_teardown = 1U;

	/* All four locks, always in this order (video, play, record, ctrl). */
	rtos_mutex_take(composite_video_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(composite_playback_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(composite_record_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(composite_ctrl_mutex, RTOS_MAX_TIMEOUT);
	/* Close the gate under the locks: no class API call is in flight here, and any
	   later one gives up on the cleared flag. */
	composite_stack_ready = 0U;

	usbh_stop();
	usbh_uac_deinit();
	usbh_uvc_deinit();
	usbh_deinit();

	rtos_mutex_give(composite_ctrl_mutex);
	rtos_mutex_give(composite_record_mutex);
	rtos_mutex_give(composite_playback_mutex);
	rtos_mutex_give(composite_video_mutex);
}

/**
  * @brief  Wake every worker parked on a start sema, so it observes quit and leaves
  * @retval None
  */
static void composite_wake_workers(void)
{
	rtos_sema_give(uac_playback_start_sema);
	rtos_sema_give(uac_record_start_sema);
	rtos_sema_give(uvc_stream_start_sema);
	rtos_sema_give(uvc_data_start_sema);
	rtos_sema_give(uac_ready_sema);
	rtos_sema_give(uvc_setparam_sema);
}

/**
  * @brief  Free the semas created by the start, the four mutexes are kept
  * @note   Only called once no worker is left and the stack is down
  * @retval None
  */
static void composite_free_sema(void)
{
	u8 i;

	for (i = 0U; i < (u8)(sizeof(composite_sema) / sizeof(composite_sema[0])); i++) {
		if (*composite_sema[i] != NULL) {
			rtos_sema_delete(*composite_sema[i]);
			*composite_sema[i] = NULL;
		}
	}
}

#if USBH_UVC_UAC_HOT_PLUG_TEST
/**
  * @brief  Hot-plug worker thread for memory-leak / re-enumeration soak testing.
  *
  *         Sleeps on uvc_uac_detach_sema. On each detach event it tears
  *         down both class drivers and the host core, drains any pending start
  *         semaphores so the workers do not re-enter with stale state, then
  *         re-initializes the host stack so a freshly plugged device can be
  *         re-enumerated.
  * @param  param: Unused.
  * @retval None
  */
static void uvc_uac_hotplug_thread(void *param)
{
	u32 hotplug_count = 0;
	u8 fatal = 0U;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* The USB OTG ISR is delivered on CPU0: the GIC pins every SPI to core 0
	   (ITARGETSR is written to 0x01010101 in arm_gic.c gic_dist_init). Pinning the
	   hotplug/deinit thread to CPU0 puts it on the same core as the ISR, so the
	   local interrupt disables inside the teardown are meaningful again. The four
	   workers stay unaffined: a pending teardown is excluded from them by the
	   per-path mutexes, not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		if (rtos_sema_take(uvc_uac_detach_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (composite_app.quit != 0U) {
				/* Stop requested: the stack is still up, the stop tears it down */
				break;
			}
			hotplug_count++;
			RTK_LOGS(TAG, RTK_LOG_INFO, "\n========== Hotplug #%d ==========\n", hotplug_count);

			rtos_time_delay_ms(200);

			/* Cleanup USB resources */
			composite_deinit_stack();

			rtos_time_delay_ms(100);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());

			/* Clear stale semaphores */
			while (rtos_sema_take(uac_playback_start_sema, 0) == RTK_SUCCESS) {
			}
			while (rtos_sema_take(uac_record_start_sema, 0) == RTK_SUCCESS) {
			}
			while (rtos_sema_take(uvc_stream_start_sema, 0) == RTK_SUCCESS) {
			}
			while (rtos_sema_take(uac_ready_sema, 0) == RTK_SUCCESS) {
			}
			while (rtos_sema_take(uvc_data_start_sema, 0) == RTK_SUCCESS) {
			}
			while (rtos_sema_take(uvc_setparam_sema, 0) == RTK_SUCCESS) {
			}

			if (composite_app.quit != 0U) {
				/* Stop requested during the teardown: leave the stack down, the stop sees
				   composite_stack_ready = 0. The drain above may have eaten the wakeups the
				   stop gave the workers: give them again. */
				composite_wake_workers();
				break;
			}

			/* Reinitialize USB stack (composite_init_stack() re-arms USB TRX) */
			if (composite_init_stack() != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail\n");
				fatal = 1U;
				break;
			}

			RTK_LOGS(TAG, RTK_LOG_INFO, "Reinit done\n");
		}
	}

	uvc_uac_hotplug_task = NULL;
	if (fatal != 0U) {
		/* A re-init failed, so the stack is gone for good (composite_stack_ready stays 0)
		   and no class callback can give a sema any more */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exit\n");
		if (usb_app_ctx_claim_stop(&composite_app) != 0U) {
			/* No stop is in flight: wake the workers through quit, join them and free on our own */
			composite_wake_workers();
			if (usb_app_ctx_join(&composite_app, 4U) != RTK_SUCCESS) {
				/* A worker may still touch the semas: leak them, the app stays STOPPING */
				rtos_task_delete(NULL);
			}
			composite_free_sema();
			usb_app_ctx_end(&composite_app);
			rtos_task_delete(NULL);
		}
		/* A stop owns the teardown: the drain may have eaten its wakeups, give them again */
		composite_wake_workers();
	}
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}
#endif

/**
  * @brief  Compute the expected raw dB value the driver would have written for a
  *         given percent, given the channel's own min/max range. Mirrors the
  *         logic in usbh_uac_volume_to_db() so each verified channel is compared
  *         against its own quantisation range.
  * @param  vol_min: Minimum raw dB value reported by the device for this channel.
  * @param  vol_max: Maximum raw dB value reported by the device for this channel.
  * @param  percent: Volume percentage (0-100).
  * @param  expect:  Output pointer for the computed dB value.
  * @retval void
  */
static void composite_compute_expected_db(s16 vol_min, s16 vol_max, u8 percent, s16 *expect)
{
	s32 range;
	s32 raw;

	if (percent == 0) {
		*expect = vol_min;
	} else if (percent >= 100) {
		*expect = vol_max;
	} else {
		/* Must match usbh_uac_volume_to_db() exactly (same integer
		   truncation and s64 intermediate) so verification never flags an
		   expected value as a mismatch. */
		range = (s32)vol_max - (s32)vol_min;
		raw = (s32)vol_min + (s32)((s64)percent * range / 100);
		if (raw < vol_min) {
			raw = vol_min;
		} else if (raw > vol_max) {
			raw = vol_max;
		} else {
			/* within range */
		}
		*expect = (s16)raw;
	}
}

/**
  * @brief  Verify the most recent set_mute() by walking every channel
  *         (master + per-channel) on the active Feature Unit whose support
  *         bitmap has USB_UAC1_CONTROL_MUTE set, querying each, and reporting
  *         OK / FAIL per channel plus a summary line. A mismatch is always an
  *         ERROR - mute has no quantisation, so the device must report exactly
  *         what was written.
  * @param  stream:        Audio stream the set_mute() was issued for.
  * @param  expected_mute: Mute byte the caller wrote (0 or 1).
  * @retval void
  */
static void composite_verify_mute(u8 stream, u8 expected_mute)
{
	const usbh_uac_fu_info_t *info;
	u8 verified = 0;
	u8 ok = 0;
	u8 fail = 0;
	u8 ch;

	/* Shell context: the reads are excluded from a teardown like the set is, and the
	   lock is held across the settle delay so the stack can not go away in between. */
	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return;
	}

	rtos_time_delay_ms(USBH_UAC_VERIFY_SETTLE_MS);

	info = usbh_uac_get_volume_ctrl_info(stream);
	if (info == NULL) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Verify mute(%d) no FU\n", stream);
		composite_unlock(composite_ctrl_mutex);
		return;
	}

	for (ch = 0; ch <= info->num_channels; ch++) {
		u8 read_mute = 0;
		int ret;

		if (!(info->bma_controls[ch] & USB_UAC1_CONTROL_MUTE)) {
			continue;
		}
		verified++;

		ret = usbh_uac_get_mute(stream, ch, &read_mute);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Verify mute(%d) ch=%d read err=%d\n", stream, ch, ret);
			fail++;
			continue;
		}

		if (read_mute == expected_mute) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Verify mute(%d) ch=%d ok val=%d\n", stream, ch, read_mute);
			ok++;
		} else {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Verify mute(%d) ch=%d FAIL expect=%d got=%d\n",
					 stream, ch, expected_mute, read_mute);
			fail++;
		}
	}

	composite_unlock(composite_ctrl_mutex);

	if (verified == 0) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Verify mute(%d) no ch supports MUTE\n", stream);
	} else {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Verify mute(%d) summary: %d ok, %d fail (total %d)\n",
				 stream, ok, fail, verified);
	}
}

/**
  * @brief  Verify the most recent set_volume() by walking every channel
  *         (master + per-channel) on the active Feature Unit whose support
  *         bitmap has USB_UAC1_CONTROL_VOLUME set, querying each, and reporting
  *         OK / WARN per channel plus a summary line. Each channel is compared
  *         against its own min/max range because the driver re-computes the dB
  *         target per channel. A mismatch is WARN rather than ERROR since
  *         devices commonly quantise to a coarser step than requested.
  * @param  stream:           Audio stream the set_volume() was issued for.
  * @param  expected_percent: Volume percentage the caller wrote.
  * @retval void
  */
static void composite_verify_volume(u8 stream, u8 expected_percent)
{
	const usbh_uac_fu_info_t *info;
	u8 verified = 0;
	u8 ok = 0;
	u8 warn = 0;
	u8 err = 0;
	u8 ch;

	/* Same locking as composite_verify_mute() */
	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return;
	}

	rtos_time_delay_ms(USBH_UAC_VERIFY_SETTLE_MS);

	info = usbh_uac_get_volume_ctrl_info(stream);
	if (info == NULL) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Verify vol(%d) no FU\n", stream);
		composite_unlock(composite_ctrl_mutex);
		return;
	}

	for (ch = 0; ch <= info->num_channels; ch++) {
		s16 read_vol = 0;
		s16 vol_min = 0;
		s16 vol_max = 0;
		s16 expect_db = 0;
		int ret;

		if (!(info->bma_controls[ch] & USB_UAC1_CONTROL_VOLUME)) {
			continue;
		}
		verified++;

		ret = usbh_uac_get_volume(stream, ch, &read_vol, &vol_min, &vol_max);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Verify vol(%d) ch=%d read err=%d\n", stream, ch, ret);
			err++;
			continue;
		}

		composite_compute_expected_db(vol_min, vol_max, expected_percent, &expect_db);

		if (read_vol == expect_db) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Verify vol(%d) ch=%d ok %d%% db=0x%04x\n",
					 stream, ch, expected_percent, (u16)read_vol);
			ok++;
		} else {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Verify vol(%d) ch=%d %d%% expect=0x%04x got=0x%04x [0x%04x..0x%04x]\n",
					 stream, ch, expected_percent, (u16)expect_db, (u16)read_vol, (u16)vol_min, (u16)vol_max);
			warn++;
		}
	}

	composite_unlock(composite_ctrl_mutex);

	if (verified == 0) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Verify vol(%d) no ch supports VOLUME\n", stream);
	} else {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Verify vol(%d) summary: %d ok, %d warn, %d err (total %d)\n",
				 stream, ok, warn, err, verified);
	}
}

/**
  * @brief  Parse a whole-string decimal AT argument and check its range
  * @param  arg: Argument string
  * @param  max: Largest accepted value
  * @param  val: Output value, written only on success
  * @retval RTK_SUCCESS for a number in [0, max], -RTK_ERR_BADARG otherwise
  */
static int composite_parse_u32(const u8 *arg, u32 max, u32 *val)
{
	char *end = NULL;
	u32 num;

	if ((arg == NULL) || (arg[0] < (u8)'0') || (arg[0] > (u8)'9')) {
		return -RTK_ERR_BADARG;
	}

	num = (u32)_strtoul((const char *)arg, &end, 10);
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
static int composite_parse_bool(const u8 *arg, u8 *val)
{
	if (arg == NULL) {
		return -RTK_ERR_BADARG;
	}
	if ((_stricmp((const char *)arg, "1") == 0) || (_stricmp((const char *)arg, "on") == 0)) {
		*val = 1U;
	} else if ((_stricmp((const char *)arg, "0") == 0) || (_stricmp((const char *)arg, "off") == 0)) {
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
static int composite_parse_stream(const u8 *arg, u8 *stream)
{
	if (arg == NULL) {
		return -RTK_ERR_BADARG;
	}
	if (_stricmp((const char *)arg, "play") == 0) {
		*stream = USBH_UAC_PLAYBACK;
	} else if (_stricmp((const char *)arg, "record") == 0) {
		*stream = USBH_UAC_RECORD;
	} else {
		return -RTK_ERR_BADARG;
	}
	return RTK_SUCCESS;
}

/**
  * @brief  Print the AT command usage, the numbers come from the macros
  * @retval None
  */
static void composite_cmd_usage(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBHUVCUAC=<cmd>[,<args>]\n");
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
  * @brief  AT+USBHUVCUAC=play|record,<0|1|on|off>: switch one stream
  * @note   Under the stream lock, the one the data thread takes per buffer: off stops the stream and the data
  *         thread leaves its loop, on starts it again once the ctrl thread selected its format and gives the
  *         data thread its start sema. For off the switch is cleared before the lock is asked for: the data
  *         thread, of a higher priority, takes that lock again right after each buffer, so a waiting shell
  *         would never get it while the loop runs; seeing the cleared switch, the loop ends and lets it go.
  * @param  chan: Stream state
  * @param  arg: Switch argument, NULL when missing
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_cmd_switch(uac_chan_ctx_t *chan, const u8 *arg)
{
	u8 is_playback = (chan == &uac_playback_ctx) ? 1U : 0U;
	rtos_mutex_t lock = (is_playback != 0U) ? composite_playback_mutex : composite_record_mutex;
	u8 supported;
	u8 val;
	u8 on;

	if (composite_parse_bool(arg, &val) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUVCUAC=%s,<0|1|on|off>\n", (is_playback != 0U) ? "play" : "record");
		return -RTK_ERR_BADARG;
	}

	/* Remembered before it is cleared, the stop below needs it */
	on = chan->on;
	if (val == 0U) {
		chan->on = 0U;
	}
	if (composite_lock(lock) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	supported = (is_playback != 0U) ? (u8)usbh_uac_is_playback_supported() : (u8)usbh_uac_is_record_supported();
	if (supported == 0U) {
		composite_unlock(lock);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}
	if ((val != 0U) && (on == 0U) && (chan->configured != 0U)) {
		if (is_playback != 0U) {
			usbh_uac_playback_start();
		} else {
			usbh_uac_record_start();
		}
	} else if ((val == 0U) && (on != 0U)) {
		if (is_playback != 0U) {
			usbh_uac_playback_stop();
		} else {
			usbh_uac_record_stop();
		}
	} else {
		/* Unchanged, or not configured yet: the ctrl thread starts it with the switch it finds */
	}
	chan->on = val;
	if (val != 0U) {
		rtos_sema_give((is_playback != 0U) ? uac_playback_start_sema : uac_record_start_sema);
	}
	composite_unlock(lock);

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s %s\n", (is_playback != 0U) ? "Play" : "Record", (val != 0U) ? "on" : "off");
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHUVCUAC=vol,<0..100|up|down>[,<play|record>]: set the volume and read it back
  * @param  argc: Token count, the subcommand included
  * @param  argv: Tokens
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_cmd_vol(u16 argc, u8 *argv[])
{
	uac_chan_ctx_t *chan;
	u32 val = 0U;
	u8 stream = USBH_UAC_PLAYBACK;
	u8 step = 0U;
	u8 percent;
	int ret = RTK_SUCCESS;

	if ((argc < 2U) || (argc > 3U) || ((argc == 3U) && (composite_parse_stream(argv[2], &stream) != RTK_SUCCESS))) {
		ret = -RTK_ERR_BADARG;
	} else if (_stricmp((const char *)argv[1], "up") == 0) {
		step = 1U;
	} else if (_stricmp((const char *)argv[1], "down") == 0) {
		step = 2U;
	} else {
		ret = composite_parse_u32(argv[1], 100U, &val);
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUVCUAC=vol,<0..100|up|down>[,<play|record>]\n");
		return -RTK_ERR_BADARG;
	}
	if (!((stream == USBH_UAC_PLAYBACK) ? usbh_uac_is_playback_supported() : usbh_uac_is_record_supported())) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}
	chan = (stream == USBH_UAC_RECORD) ? &uac_record_ctx : &uac_playback_ctx;

	/* Shell context, i.e. a thread of its own: excluded from a concurrent teardown like the workers */
	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	/* A step starts from the volume the device holds, not from one assumed at attach: a device keeps its own
	   volume, e.g. 0 dB, and stepping from an assumed 50% would drop it at once. The last value the device
	   accepted when it can not be read. Saturated at both ends */
	if (step != 0U) {
		ret = usbh_uac_get_volume_percent(stream, &percent);
		if (ret == RTK_SUCCESS) {
			chan->cur_volume = percent;
		}
	}
	if (step == 1U) {
		val = (chan->cur_volume > (100U - USBH_UAC_VOL_STEP)) ? 100U : (chan->cur_volume + USBH_UAC_VOL_STEP);
	} else if (step == 2U) {
		val = (chan->cur_volume < USBH_UAC_VOL_STEP) ? 0U : (chan->cur_volume - USBH_UAC_VOL_STEP);
	}
	ret = usbh_uac_set_volume(stream, (u8)val);
	if (ret == RTK_SUCCESS) {
		chan->cur_volume = (u8)val;
	}
	composite_unlock(composite_ctrl_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Vol fail %d\n", ret);
		return -RTK_ERR_IO;
	}

	composite_verify_volume(stream, (u8)val);
	RTK_LOGS(TAG, RTK_LOG_INFO, "%s vol %u\n", (stream == USBH_UAC_RECORD) ? "Record" : "Play", val);
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHUVCUAC=mute[,<0|1|on|off>][,<play|record>]: set or toggle the mute and read it back
  * @param  argc: Token count, the subcommand included
  * @param  argv: Tokens
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_cmd_mute(u16 argc, u8 *argv[])
{
	uac_chan_ctx_t *chan;
	u8 stream = USBH_UAC_PLAYBACK;
	u8 toggle = 0U;
	u8 val = 0U;
	u8 cur;
	int ret = RTK_SUCCESS;

	/* A bool second token is the value, else it must be the stream; with both the order is fixed */
	if (argc == 1U) {
		toggle = 1U;
	} else if (argc == 2U) {
		if (composite_parse_bool(argv[1], &val) != RTK_SUCCESS) {
			toggle = 1U;
			ret = composite_parse_stream(argv[1], &stream);
		}
	} else if ((argc != 3U) || (composite_parse_bool(argv[1], &val) != RTK_SUCCESS)) {
		ret = -RTK_ERR_BADARG;
	} else {
		ret = composite_parse_stream(argv[2], &stream);
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUVCUAC=mute[,<0|1|on|off>][,<play|record>]\n");
		return -RTK_ERR_BADARG;
	}
	if (!((stream == USBH_UAC_PLAYBACK) ? usbh_uac_is_playback_supported() : usbh_uac_is_record_supported())) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}
	chan = (stream == USBH_UAC_RECORD) ? &uac_record_ctx : &uac_playback_ctx;

	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	if (toggle != 0U) {
		/* Toggle the device state on the master channel; the last one set when it can not be read */
		ret = usbh_uac_get_mute(stream, 0U, &cur);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Get mute fail %d, use local\n", ret);
			cur = chan->mute;
		}
		val = (cur != 0U) ? 0U : 1U;
	}
	ret = usbh_uac_set_mute(stream, val);
	if (ret == RTK_SUCCESS) {
		chan->mute = val;
	}
	composite_unlock(composite_ctrl_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Mute fail %d\n", ret);
		return -RTK_ERR_IO;
	}

	composite_verify_mute(stream, val);
	RTK_LOGS(TAG, RTK_LOG_INFO, "%s mute %s\n", (stream == USBH_UAC_RECORD) ? "Record" : "Play", (val != 0U) ? "on" : "off");
	return RTK_SUCCESS;
}

/**
  * @brief  Refresh the volume and mute of one stream from the device
  * @note   Under the ctrl lock. A stream or control the device lacks, or a read that fails, keeps the last value.
  *         The mute is read on the master channel, as the mute key toggles it.
  * @param  chan:   Stream state
  * @param  stream: USBH_UAC_PLAYBACK or USBH_UAC_RECORD
  * @retval None
  */
static void composite_sync_ctrl(uac_chan_ctx_t *chan, u8 stream)
{
	u8 val;
	int ret;

	ret = usbh_uac_get_volume_percent(stream, &val);
	if (ret == RTK_SUCCESS) {
		chan->cur_volume = val;
	}
	ret = usbh_uac_get_mute(stream, 0U, &val);
	if (ret == RTK_SUCCESS) {
		chan->mute = (val != 0U) ? 1U : 0U;
	}
}

/**
  * @brief  AT+USBHUVCUAC=status: print the state, also without a device
  * @note   The volume and mute are read from an attached device, a device keeps its own across an attach
  * @retval RTK_SUCCESS
  */
static int composite_cmd_status(void)
{
	if ((uvc_uac_is_ready != 0) && (composite_lock(composite_ctrl_mutex) == RTK_SUCCESS)) {
		composite_sync_ctrl(&uac_playback_ctx, USBH_UAC_PLAYBACK);
		composite_sync_ctrl(&uac_record_ctx, USBH_UAC_RECORD);
		composite_unlock(composite_ctrl_mutex);
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "attached: %s\n", (uvc_uac_is_ready != 0) ? "yes" : "no");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play: %s\n", (uac_playback_ctx.on != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: %s\n", (uac_record_ctx.on != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play mute: %s\n", (uac_playback_ctx.mute != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play vol: %d\n", uac_playback_ctx.cur_volume);
	RTK_LOGS(TAG, RTK_LOG_INFO, "record mute: %s\n", (uac_record_ctx.mute != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "record vol: %d\n", uac_record_ctx.cur_volume);
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHUVCUAC dispatcher
  * @param  argc: Token count
  * @param  argv: Tokens, argv[0] is the subcommand
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_cmd(u16 argc, u8 *argv[])
{
	const char *cmd = (argc != 0U) ? (const char *)argv[0] : NULL;

	if (cmd == NULL) {
		composite_cmd_usage();
		return -RTK_ERR_BADARG;
	}
	if ((_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		composite_cmd_usage();
		return RTK_SUCCESS;
	}

	/* Refused while the app is not running, a hotplug reinit is fine */
	if (composite_app.state != USB_APP_STATE_RUNNING) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not running\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "status") == 0) {
		return composite_cmd_status();
	}
	if ((_stricmp(cmd, "play") != 0) && (_stricmp(cmd, "record") != 0) && (_stricmp(cmd, "vol") != 0) && (_stricmp(cmd, "mute") != 0)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBHUVCUAC=help\n", cmd);
		return -RTK_ERR_BADARG;
	}
	if (uvc_uac_is_ready == 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "play") == 0) {
		return composite_cmd_switch(&uac_playback_ctx, (argc == 2U) ? argv[1] : NULL);
	}
	if (_stricmp(cmd, "record") == 0) {
		return composite_cmd_switch(&uac_record_ctx, (argc == 2U) ? argv[1] : NULL);
	}
	if (_stricmp(cmd, "vol") == 0) {
		return composite_cmd_vol(argc, argv);
	}
	return composite_cmd_mute(argc, argv);
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void composite_atcmd(u16 argc, char **argv)
{
	int ret = composite_cmd((argc != 0U) ? (argc - 1U) : 0U, (u8 **)&argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/**
  * @brief  Join the workers already created by a failed start, then free the semas
  * @param  workers: Number of workers alive, 0 if the semas may not all exist yet
  * @param  status: The start error
  * @retval The start error, or -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
static int composite_start_rollback(u32 workers, int status)
{
	composite_app.quit = 1U;
	if (workers != 0U) {
		composite_wake_workers();
	}
	if (usb_app_ctx_join(&composite_app, workers) != RTK_SUCCESS) {
		/* A worker may still touch the semas: keep them, the app stays not idle */
		composite_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}
	composite_free_sema();
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH UVC+UAC comp demo aborted\n");
	usb_app_ctx_end(&composite_app);

	return status;
}

/**
  * @brief  Demo bring up.
  *
  *         Spawns the resident UVC stream, UAC playback and UAC record workers,
  *         brings up the USB host core and registers the two standard class
  *         drivers (UVC + UAC) - the composite behaviour comes purely from
  *         registering both, there is no composite class layer. On any setup
  *         failure everything already created is rolled back.
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the first error
  */
static int composite_start(void)
{
	u32 workers = 0U;
	int status;
	u8 i;

	status = usb_app_ctx_begin(&composite_app);
	if (status != RTK_SUCCESS) {
		return status;
	}
	uvc_uac_is_ready = 0;

	/* Created by the first start and never deleted, see the declarations */
	if (composite_video_mutex == NULL) {
		status = rtos_mutex_create(&composite_video_mutex);
		if (status != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create video mutex fail\n");
			return composite_start_rollback(0U, status);
		}
	}
	if (composite_playback_mutex == NULL) {
		status = rtos_mutex_create(&composite_playback_mutex);
		if (status != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play mutex fail\n");
			return composite_start_rollback(0U, status);
		}
	}
	if (composite_record_mutex == NULL) {
		status = rtos_mutex_create(&composite_record_mutex);
		if (status != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record mutex fail\n");
			return composite_start_rollback(0U, status);
		}
	}
	if (composite_ctrl_mutex == NULL) {
		status = rtos_mutex_create(&composite_ctrl_mutex);
		if (status != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ctrl mutex fail\n");
			return composite_start_rollback(0U, status);
		}
	}

	/* On failure only the handles already created are released, the rest are still NULL */
	for (i = 0U; i < (u8)(sizeof(composite_sema) / sizeof(composite_sema[0])); i++) {
		status = rtos_sema_create(composite_sema[i], 0U, 1U);
		if (status != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
			return composite_start_rollback(0U, status);
		}
	}

	/* Create UVC/UAC ctrl setup thread */
	status = rtos_task_create(&uvc_ctrl_task, "usbh_uvc_uac_ctrl", uvc_uac_ctrl_thread,
							  NULL, USBH_UVC_CTRL_THREAD_STACK_SIZE, USBH_UVC_CTRL_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ctrl thread fail\n");
		return composite_start_rollback(workers, status);
	}
	workers++;

	/* Create UVC frame data thread */
	status = rtos_task_create(&uvc_stream_task, "usbh_uvc_stream", uvc_stream_thread,
							  NULL, USBH_UVC_STREAM_THREAD_STACK_SIZE, USBH_UVC_STREAM_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create UVC stream thread fail\n");
		return composite_start_rollback(workers, status);
	}
	workers++;

	/* Create resident playback thread */
	status = rtos_task_create(&uac_playback_task, "usbh_composite_uac_play_thread", uac_playback_thread,
							  NULL, USBH_UAC_PLAYBACK_THREAD_STACK_SIZE, USBH_UAC_PLAYBACK_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play thread fail\n");
		return composite_start_rollback(workers, status);
	}
	workers++;

	/* Create the record task. The selected USB rate, channels and bit depth size the
	 * monitoring playback buffers, not the task stack; recheck the stack when the
	 * format uses different conversion or local playback paths. */
	/* 2048 words, not 1536: the static analyzer reports the record thread already
	   overflows a 1536-word stack by ~330 bytes before this change, and the added
	   lock bookkeeping makes it marginally worse. Raised to clear both. */
	status = rtos_task_create(&uac_record_task, "usbh_composite_uac_record_thread", uac_record_thread,
							  NULL, USBH_UAC_RECORD_THREAD_STACK_SIZE, USBH_UAC_RECORD_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record thread fail\n");
		return composite_start_rollback(workers, status);
	}
	workers++;

	/* Initialize USB host stack */
	status = composite_init_stack();
	if (status != RTK_SUCCESS) {
		return composite_start_rollback(workers, status);
	}

	/* Create hot-plug monitor thread. Created last: it owns the stack once running, so nothing after it can fail. */
#if USBH_UVC_UAC_HOT_PLUG_TEST
	status = rtos_task_create(&uvc_uac_hotplug_task, "usbh_composite_hotplug_thread", uvc_uac_hotplug_thread,
							  NULL, USBH_UVC_UAC_HOTPLUG_THREAD_STACK_SIZE, USBH_UVC_UAC_HOTPLUG_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create hotplug thread fail\n");
		composite_deinit_stack();
		return composite_start_rollback(workers, status);
	}
#endif

	return RTK_SUCCESS;
}

/**
  * @brief  Standalone entry thread: brings the demo up and leaves
  * @param  param: Unused.
  * @retval None
  */
static void example_usbh_uac_uvc_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbh_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	if (composite_start() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Start fail\n");
	}
	rtos_task_delete(NULL);
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the UVC + UAC host, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_composite_uvc_uac_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UVC+UAC comp demo start\n");

	return composite_start();
}

/**
  * @brief  Stop the UVC + UAC host and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbh_composite_uvc_uac_stop(void)
{
	u32 workers = 4U;

	if (usb_app_ctx_claim_stop(&composite_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&composite_app);
	}

	/* Workers: parked on a start sema, in a bounded ctrl wait, or failing fast on the closed gate */
	composite_wake_workers();
#if USBH_UVC_UAC_HOT_PLUG_TEST
	/* Hotplug thread: parked on detach, or inside a rebuild that checks quit */
	rtos_sema_give(uvc_uac_detach_sema);
	workers++;
#endif
	if (usb_app_ctx_join(&composite_app, workers) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* No worker is left. The stack is down already if the hotplug thread left mid-rebuild. */
	if (composite_stack_ready != 0U) {
		composite_deinit_stack();
	}
	composite_free_sema();
	usb_app_ctx_end(&composite_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UVC+UAC comp demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Entry point for the USB host composite UVC + UAC demo.
  * @retval None
  */
void example_usbh_composite_uvc_uac(void)
{
	int status;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UVC+UAC comp demo start\n");

	status = rtos_task_create(&task, "usbh_composite_main_thread", example_usbh_uac_uvc_thread, NULL, USBH_UVC_UAC_INIT_THREAD_STACK_SIZE, 2U);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH UVC+UAC comp thread fail\n");
	}
}

/*
uach init record/playback
uach mute 1/0     # set mute, then sync GET_CUR(MUTE) to verify the device accepted it
uach vol down/up  # adjust volume, then sync GET_CUR(VOLUME) to verify
*/
