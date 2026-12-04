/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "ameba_soc.h"
#include "os_wrapper.h"
#include "platform_stdlib.h"
#include "basic_types.h"
#include "usbd_uac.h"
#include "atcmd_service.h"
#include "usb_app.h"
#include "example_usbd_uac.h"

/* This used to check the USB issue */
/*
	Note:
	If EVB is AMEBAGREEN2 and CONFIG_SUPPORT_AUDIO_FOR_USB=1, then OS needs to be configured as FREERTOS(default is FREERTOS_ROM)
*/

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
#include "audio/audio_control.h"
#include "audio/audio_equalizer.h"
#include "audio/audio_track.h"
#include "audio/audio_service.h"
#include "common/audio_errnos.h"
#endif

/* Private defines -----------------------------------------------------------*/

// Endpoint address. A shared DFIFO SoC (RTL8730E, RTL8721Dx) supports one ISOC IN endpoint only and
// builds the record or the playback feedback, never both, refer to usbd_uac.h: they share EP1 there.
#if defined(CONFIG_AMEBAGREEN2) || defined(CONFIG_RLE1509)
#define USBD_UAC_RECORD_EP                       0x84U
#define USBD_UAC_PLAY_EP                         0x02U
#define USBD_UAC_PLAY_FEEDBACK_EP                0x83U
#else
#define USBD_UAC_RECORD_EP                       0x81U
#define USBD_UAC_PLAY_EP                         0x02U
#define USBD_UAC_PLAY_FEEDBACK_EP                0x81U
#endif

// This configuration is used to enable a thread to check hotplug event
// and reset USB stack to avoid memory leak, only for example.
#define USBD_UAC_HOTPLUG                          1

// The board plays 2 channels: a host stream of more channels (4/6/8) is cut down to its front
// left and right channels, a stereo or mono stream is played as is
#define USBD_UAC_DEMUX_CH_DEBUG                   1
#define USBD_UAC_PLAY_MAX_TRACK_CHANNEL           2U

// Without an audio framework the playback thread only counts the data, printed once per interval
#define USBD_UAC_PLAY_LOG_INTERVAL_MS             10000U

// Print a summary of the playback feedback once per interval: the min and max value sent and the
// average water level. Debug only, CONFIG_USBD_UAC_PLAY_FEEDBACK with an audio track
#define USBD_UAC_PLAY_FEEDBACK_DEBUG              0
#define USBD_UAC_PLAY_FEEDBACK_DEBUG_INTERVAL_MS  1000U

// Thread priorities
#define USBD_UAC_INIT_THREAD_PRIORITY             6
#define USBD_UAC_HOTPLUG_THREAD_PRIORITY          8
#define USBD_UAC_PLAYER_THREAD_PRIORITY           6

// Thread stack sizes
#define USBD_UAC_INIT_THREAD_STACK_SIZE           1024U
#define USBD_UAC_HOTPLUG_THREAD_STACK_SIZE        1024U
#define USBD_UAC_PLAYER_THREAD_STACK_SIZE         2300U

// Microphone (USB IN / record) demo, built with the class record path: CONFIG USB > UAC > Enable record (microphone)
#ifdef CONFIG_USBD_UAC_RECORD
#define USBD_UAC_ENABLE_RECORD                    1
#else
#define USBD_UAC_ENABLE_RECORD                    0
#endif

#if USBD_UAC_ENABLE_RECORD
#define USBD_UAC_RECORD_THREAD_PRIORITY           4
#define USBD_UAC_RECORD_THREAD_STACK_SIZE         (1024U * 4)
/* 1 ms of the 16kHz/2ch/16bit record format. usbd_uac_write() cuts it into per-bInterval
 * packets itself, so this is only the feeding granularity */
#define USBD_UAC_RECORD_CHUNK_LEN                 64U
#define USBD_UAC_RECORD_CHUNK_DELAY_MS            1U
/* "Realtek" clip replayed as the mic input, refer to example_usbd_uac_record_thread() */
#include "example_usbd_uac_record_audio_data.h"

/* The clip and USBD_UAC_RECORD_CHUNK_LEN are 16kHz/2ch/16bit, the format the mic reports shall match */
#if (USBD_UAC_RECORD_SAMPLING_FREQ != USBD_UAC_SAMPLING_FREQ_16K) || (USBD_UAC_RECORD_CHANNEL_COUNT != USBD_UAC_CHANNEL_COUNT_2) || \
	(USBD_UAC_RECORD_BYTE_WIDTH != USBD_UAC_BYTE_WIDTH_2)
#error "The built-in record clip is 16 kHz, 2 channels, 16-bit: select this record format in menuconfig, or replace the clip"
#endif

/* The record thread reads the table in whole chunks */
_Static_assert((sizeof(uac_record_audio_data) % USBD_UAC_RECORD_CHUNK_LEN) == 0U, "UAC record data len");
#endif

/* Data worker threads joined by a stop: the player, plus the record thread */
#define USBD_UAC_WORKER_CNT                       (1U + USBD_UAC_ENABLE_RECORD)

#define AUDIO_BYTE_WIDTH_SIZE                   USBD_UAC_PLAY_BYTE_WIDTH
#define AUDIO_SAMPLING_FREQ                     USBD_UAC_SAMPLING_FREQ_48K
#define AUDIO_CHANNEL_NUM                       USBD_UAC_PLAY_MAX_CHANNEL_COUNT

/* ms */
#ifdef CONFIG_SUPPORT_USB_FS_ONLY
#define USB_AUDIO_MS_BUF_SIZE               1023U
#else
/* the buffer size maybe need to be changed if format( AUDIO_BYTE_WIDTH_SIZE * AUDIO_CHANNEL_NUM num * AUDIO_SAMPLING_FREQ) changes */
//#define USB_AUDIO_MS_BUF_SIZE             ((AUDIO_BYTE_WIDTH_SIZE) * (AUDIO_CHANNEL_NUM) * (AUDIO_SAMPLING_FREQ) / 1000)
#define USB_AUDIO_MS_BUF_SIZE               4000U
#endif
#define USB_AUDIO_BUF_SIZE                  ((USB_AUDIO_MS_BUF_SIZE) * 3U)

/* Private types -------------------------------------------------------------*/

/* Playback format selected by the host, refer to uac_cb_format_changed() */
typedef struct {
	u32 sampling_freq;
	u8 byte_width;
	u8 channel_count;
} uac_play_format_t;

#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
/* Audio held by the AudioTrack, the water level of the playback feedback: written by the player,
   read by the feedback callback in ISR context */
typedef struct {
	u32 written_frames;      /* Frames written to the track, wraps like the mixer position */
	u32 frame_bytes;
	u32 sampling_freq;
	u32 last_us;             /* Previous raw level, for the two sample average */
	__IO u32 queued_us;      /* Audio the track holds, averaged over two writes */
	__IO u32 target_us;      /* Half of the track buffer, 0 while no track runs */
} uac_play_level_t;
#endif

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static void uac_cmd_usage(void);
static int uac_cmd(u16 argc, char *argv[]);
static void uac_atcmd(u16 argc, char **argv);

static int uac_cb_init(void);
static int uac_cb_deinit(void);
static int uac_cb_setup(usb_setup_req_t *req, u8 *buf);
static int uac_cb_set_config(void);

static void uac_cb_status_changed(u8 old_status, u8 status);
static void uac_cb_mute_changed(u8 mute);
static void uac_cb_volume_changed(u8 volume);
static void uac_cb_format_changed(u32 sampling_freq, u8 channel_count, u8 byte_width);
#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
static u32 uac_cb_get_play_feedback(void);
#endif
#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
static void uac_track_write(struct AudioTrack *track, const u8 *buf, u32 len);
#endif
#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
static void uac_play_level_start(u32 frame_bytes, u32 sampling_freq, u32 buf_bytes);
#endif

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UAC";

#if USBD_UAC_HOTPLUG
static rtos_sema_t uac_attach_status_changed_sema;
/* Written by the ISR, read by the hotplug thread, possibly on another core */
static __IO u8 uac_attach_status;
/* Set by the hotplug thread while the stack is torn down, so that a stop racing a failed
   reinit does not deinit it twice */
static __IO u8 uac_stack_down;
#endif
/* Start/stop state: example_usbd_uac_stop() raises quit, wakes every worker and joins them,
   the workers leave their loops on quit */
static usb_app_ctx_t uac_app;
static rtos_sema_t uac_ready_sema;
static __IO u8 uac_task_exiting = 0;
static __IO u8 uac_player_stop = 0;
/* 1 from the SET_CONFIGURATION of the host to the next detach, refer to uac_cb_set_config() */
static __IO u8 uac_host_configured = 0U;
/* Last mute the host set and whether it set a volume, USBD_UAC_STATE_UNSET until it sets one. The
   volume itself is read in dB, refer to uac_print_volume() */
#define USBD_UAC_STATE_UNSET                      0xFFU
static __IO u8 uac_host_mute = USBD_UAC_STATE_UNSET;
static __IO u8 uac_host_volume = USBD_UAC_STATE_UNSET;

/* Serialize the USB stack bring up/tear down against the worker threads: the player
 * thread holds uac_play_lock for a playback session, the record thread holds
 * uac_record_lock for a record session, and the hotplug thread takes both before it
 * touches the stack. One lock per direction rather than a single one, so that
 * playback and record still run at the same time.
 * Created once and never deleted, like uac_record_start_sema: the example may be
 * started again, and uac_stack_ready is the gate that keeps callers off the stack. */
static rtos_mutex_t uac_play_lock = NULL;
#if USBD_UAC_ENABLE_RECORD
static rtos_mutex_t uac_record_lock = NULL;
#endif
/* 1: usbd_init() and usbd_uac_init() both done, the class APIs may be called. Cleared
 * before any tear down, so a non-zero value also implies the locks are valid.
 * usbd_uac_deinit() frees the isoc ring buffers and their semaphores, which
 * usbd_uac_read()/usbd_uac_write() dereference; the bounded wait this replaces
 * could time out and deinit under a worker still inside the stack, so under SMP the
 * workers must be excluded from the whole teardown, not just raced against. */
static __IO u8 uac_stack_ready = 0;

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
/*
	the buffer which will write to the audio track
	the basic length is USB_AUDIO_BUF_SIZE
*/
static u8 play_buf[USB_AUDIO_BUF_SIZE];
#endif

/*
	uac isoc rx buffer, used to save the audio data that received from the host
	the recv_buffer length is 2*USB_AUDIO_BUF_SIZE
	the play task will write the USB_AUDIO_BUF_SIZE length data to audiotack once, it switchs like a ping pang ball
*/
static u8 recv_buf[USB_AUDIO_BUF_SIZE * 2];

static const usbd_config_t uac_cfg = {
	.info = {
#ifdef CONFIG_USBD_UAC1
		.prod_str = "Realtek UAC1.0 Device",
#else
		.prod_str = "Realtek UAC2.0 Device",
#endif
		/* High Speed, clamped to Full Speed by the core on an FS-only SoC */
		.speed = USB_SPEED_HIGH,
	},
	.isr_priority = INT_PRI_MIDDLE,
#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
	/* The SOF sends the playback feedback once per ms */
	.ext_intr_enable = USBD_SOF_INTR,
#endif
#if defined(CONFIG_AMEBAGREEN2) && defined(CONFIG_USBD_UAC_PLAY_FEEDBACK)
	/* TxFIFO3 for the feedback EP, TxFIFO4 for the record EP */
	.rx_fifo_depth = 708U,
	.ptx_fifo_depth = {0U, 0U, 16U, 256U, },
#elif defined(CONFIG_AMEBAGREEN2)
	.rx_fifo_depth = 724U,
	.ptx_fifo_depth = {0U, 0U, 0U, 256U, },
#elif defined(CONFIG_RLE1509) && defined(CONFIG_USBD_UAC_PLAY_FEEDBACK)
	.rx_fifo_depth = 672U,
	.ptx_fifo_depth = {0U, 0U, 16U, 256U, },
#elif defined(CONFIG_RLE1509)
	.rx_fifo_depth = 688U,
	.ptx_fifo_depth = {0U, 0U, 0U, 256U, },
#elif defined (CONFIG_AMEBAPRO3)
	/*DFIFO total 2232 DWORD, resv 8 DWORD for DMA addr and EP0 fixed 256 DWORD*/
	.rx_fifo_depth = 1680U,
	.ptx_fifo_depth = {16U, 256U, 16U, },
#endif
};

/* Handed to the class, which keeps the pointer: never written afterwards, refer to uac_play_format */
static const usbd_uac_config_t uac_class_cfg = {
	.play_ep_addr = USBD_UAC_PLAY_EP,
	.record_ep_addr = USBD_UAC_RECORD_EP,
	.play_feedback_ep_addr = USBD_UAC_PLAY_FEEDBACK_EP,
};

/* Current playback format: rewritten by format_changed() in ISR context, possibly on another
   core, and snapshot by the player under the same lock */
static uac_play_format_t uac_play_format = {
	.sampling_freq = AUDIO_SAMPLING_FREQ,
	.byte_width = AUDIO_BYTE_WIDTH_SIZE,
	.channel_count = AUDIO_CHANNEL_NUM,
};

#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
static uac_play_level_t uac_play_level;
#if USBD_UAC_PLAY_FEEDBACK_DEBUG
/* Last feedback and the level it came from: written by the feedback callback, printed by the player */
static __IO u32 uac_fb_debug_value;
static __IO s32 uac_fb_debug_level_us;
static __IO s32 uac_fb_debug_target_us;
/* Summary of one print interval, owned by the player and reset with each track */
static struct {
	u32 last_ms;
	u32 fb_min;
	u32 fb_max;
	s32 lvl_sum;
	u32 cnt;
} uac_fb_debug_stat;
#endif
#endif

static usbd_uac_cb_t uac_cb = {
	.init = uac_cb_init,
	.deinit = uac_cb_deinit,
	.setup = uac_cb_setup,
	.set_config = uac_cb_set_config,
	.status_changed = uac_cb_status_changed,
	.mute_changed = uac_cb_mute_changed,
	.volume_changed = uac_cb_volume_changed,
	.format_changed = uac_cb_format_changed,
	.sof = NULL,
#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
	.get_play_feedback = uac_cb_get_play_feedback,
#endif
};

#if USBD_UAC_ENABLE_RECORD
static rtos_sema_t uac_record_start_sema;
/* Record switch of AT+USBDUAC=record: set by the shell thread, cleared by the record thread when a
   session ends on a detach or a stop, under RTOS_CRITICAL_USB */
static __IO u8 uac_record_on = 0U;
#endif

/* Exported variables --------------------------------------------------------*/

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not */
ATCMD_TABLE_DATA_SECTION
const log_item_t usbd_uac_cmd_table[] = {
	{"+USBDUAC", uac_atcmd},
};

/* Private functions ---------------------------------------------------------*/

#if USBD_UAC_HOTPLUG
/**
  * @brief  Release the locks taken around the stack tear down/bring up
  * @retval None
  */
static void uac_state_unlock(void)
{
#if USBD_UAC_ENABLE_RECORD
	rtos_mutex_give(uac_record_lock);
#endif
	rtos_mutex_give(uac_play_lock);
}
#endif

/**
  * @brief  Free the objects shared by the example threads
  * @note   Only called by the stop owner, after every worker has left and after the USB stack
  *         is fully deinited, so that neither a worker nor an ISR callback can touch them
  * @retval None
  */
static void uac_free_resource(void)
{
	rtos_sema_delete(uac_ready_sema);
	uac_ready_sema = NULL;
	/* uac_record_start_sema is kept: the console command gives it from the shell thread,
	   which the example can not join, so it is never provably unreferenced */
#if USBD_UAC_HOTPLUG
	rtos_sema_delete(uac_attach_status_changed_sema);
	uac_attach_status_changed_sema = NULL;
#endif
}

/**
  * @brief  Wake the worker threads so that they see quit and leave
  * @note   Called with uac_app.quit already raised. A worker is never deleted from outside:
  *         it may be inside the class APIs or hold a lock, it is joined instead.
  * @retval None
  */
static void uac_wake_workers(void)
{
	uac_stack_ready = 0;
	uac_task_exiting = 1;
	usbd_uac_stop_playback();
#if USBD_UAC_ENABLE_RECORD
	usbd_uac_stop_record();
	rtos_sema_give(uac_record_start_sema);
#endif
	rtos_sema_give(uac_ready_sema);
}

/**
  * @brief  Handle the uac class control requests
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  cmd: Command code
  * @param  buf: Buffer containing command data (request parameters)
  * @param  len: Number of data to be sent (in bytes)
  * @param  value: Value for the command code
  * @retval Status
  */
static int uac_cb_setup(usb_setup_req_t *req, u8 *buf)
{
	UNUSED(req);
	UNUSED(buf);

	/* No vendor request is implemented by this example, reject so that the class
	   driver makes the core STALL EP0 instead of ACKing an unsupported request */
	return -RTK_ERR_BADARG;
}

/**
  * @brief  Initializes uac application layer
  * @param  None
  * @retval Status
  */
static int uac_cb_init(void)
{
	return RTK_SUCCESS;
}

/**
  * @brief  DeInitializes uac application layer
  * @param  None
  * @retval Status
  */
static int uac_cb_deinit(void)
{
	return RTK_SUCCESS;
}

/**
  * @brief  Set config callback
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  None
  * @retval Status
  */
static int uac_cb_set_config(void)
{
	uac_host_configured = 1U;
	return RTK_SUCCESS;
}

/**
  * @brief  Handle UAC attach status change notifications from the USB stack
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  old_status: Previous attach status
  * @param  status: New attach status
  * @retval None
  */
static void uac_cb_status_changed(u8 old_status, u8 status)
{
	UNUSED(old_status);

	if (status == USBD_ATTACH_STATUS_DETACHED) {
		uac_host_configured = 0U;
	}
#if USBD_UAC_HOTPLUG
	uac_attach_status = status;
	rtos_sema_give(uac_attach_status_changed_sema);
#else
	UNUSED(status);
#endif
}

#if USBD_UAC_HOTPLUG
static void example_usbd_uac_hotplug_thread(void *param)
{
	int ret = 0;
	u8 fatal = 0U;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* C-2: the USB OTG ISR is delivered on CPU0 (GIC ITARGETSR pins every SPI to core 0).
	   Pinning the hotplug/deinit thread to CPU0 puts it on the same core as the ISR,
	   so deinit's local interrupt disable is meaningful again under SMP. The player /
	   record data threads stay unaffined: a pending deinit is excluded from them by
	   uac_play_lock / uac_record_lock, not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		if (rtos_sema_take(uac_attach_status_changed_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (uac_app.quit != 0U) {
				/* Stop requested: the stack is left as it is, the stop entry tears it down */
				break;
			}
			if (uac_attach_status == USBD_ATTACH_STATUS_DETACHED) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "DETACHED\n");
				/* Ask the workers to leave their loops first: usbd_uac_stop_playback()/stop_record()
				   unblock a pending usbd_uac_read(), uac_task_exiting ends the loops.
				   Both must run while the stack is still up, so before the lock. */
				usbd_uac_stop_playback();
#if USBD_UAC_ENABLE_RECORD
				usbd_uac_stop_record();
#endif
				uac_task_exiting = 1;

				/* Each worker holds its lock for as long as it is inside the class
				   APIs, so taking both here waits until neither of them is: unlike a
				   bounded wait, this can not time out and deinit under a worker that is
				   still running, which matters on SMP where a worker keeps running on
				   the other core. */
				rtos_mutex_take(uac_play_lock, RTOS_MAX_TIMEOUT);
#if USBD_UAC_ENABLE_RECORD
				rtos_mutex_take(uac_record_lock, RTOS_MAX_TIMEOUT);
#endif
				uac_stack_ready = 0;

				usbd_uac_deinit();
				usbd_deinit();
				uac_stack_down = 1U;
				if (uac_app.quit != 0U) {
					/* Stop requested while the stack is down: skip the re-init, the stop sees uac_stack_down */
					uac_state_unlock();
					break;
				}
				uac_task_exiting = 0;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());
				ret = usbd_init(&uac_cfg);
				if (ret != 0) {
					uac_state_unlock();
					fatal = 1U;
					break;
				}
				ret = usbd_uac_init(&uac_cb, &uac_class_cfg);
				if (ret != 0) {
					usbd_deinit();
					uac_state_unlock();
					fatal = 1U;
					break;
				}
				uac_stack_down = 0U;
				uac_stack_ready = 1;
				uac_state_unlock();
			} else if (uac_attach_status == USBD_ATTACH_STATUS_ATTACHED) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACHED\n");
			} else {
				RTK_LOGS(TAG, RTK_LOG_INFO, "INIT\n");
			}
		}
	}
	if (fatal != 0U) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Hotplug thread fail\n");
		/* The stack is fully deinited here, no more ISR callback */
		if (usb_app_ctx_claim_stop(&uac_app) != 0U) {
			/* No stop is in flight: stop the workers blocked on the semaphores, then free
			   the shared objects as the last thread standing */
			uac_wake_workers();
			if (usb_app_ctx_join(&uac_app, USBD_UAC_WORKER_CNT) != RTK_SUCCESS) {
				/* A worker may still touch the shared objects: leak them */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Wait worker exit timeout\n");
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
#endif // USBD_UAC_HOTPLUG

/**
  * @brief  Handle UAC mute control changes from the host
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  mute: New mute state
  * @retval None
  */
static void uac_cb_mute_changed(u8 mute)
{
	uac_host_mute = mute;
}

/**
  * @brief  Handle UAC volume control changes from the host
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  volume: New volume value
  * @retval None
  */
static void uac_cb_volume_changed(u8 volume)
{
	uac_host_volume = volume;
}

#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
/**
  * @brief  Report the playback rate the device consumes, sent to the host once per ms
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  *         A water level control within 0.1% of the nominal rate: a fuller buffer asks the host
  *         for less, an emptier one for more. While a track runs the level is the audio the
  *         AudioTrack holds plus the OUT ring, kept at half the track buffer: the player drains
  *         the ring at once and blocks in AudioTrack_Write(). Without a track (no audio
  *         framework) the OUT ring alone is kept half full.
  *         A proportional control only: when the device clock differs from the nominal rate the
  *         level settles off the target, by the share of the 0.1% range the clock error takes
  *         (e.g. 30 ms above it for a clock 170 ppm slow). An application that needs the level
  *         on the target adds an integral term, the accumulated level error, to the formula.
  * @retval Frames per ms in 16.16 fixed point
  */
static u32 uac_cb_get_play_feedback(void)
{
	/* 1/1024 of the nominal rate, about 0.1% */
	u32 nominal = (u32)(((u64)uac_play_format.sampling_freq << USBD_UAC_PLAY_FEEDBACK_FRACTION_BITS) / 1000U);
	s32 max_delta = (s32)(nominal >> 10);
	s32 target_us = (s32)(USBD_UAC_DEFAULT_PLAY_BUF_COUNT * 1000U / 2U);
	s32 level_us = (s32)usbd_uac_get_read_frame_time_us();
	s32 diff;

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
	if (uac_play_level.target_us != 0U) {
		target_us = (s32)uac_play_level.target_us;
		level_us += (s32)uac_play_level.queued_us;
	}
#endif

	diff = target_us - level_us;
	if (diff > target_us) {
		diff = target_us;
	} else if (diff < -target_us) {
		diff = -target_us;
	}

	nominal = (u32)((s32)nominal + (s32)(((s64)max_delta * diff) / target_us));
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && USBD_UAC_PLAY_FEEDBACK_DEBUG
	uac_fb_debug_value = nominal;
	uac_fb_debug_level_us = level_us;
	uac_fb_debug_target_us = target_us;
#endif

	return nominal;
}
#endif

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
/**
  * @brief  Write audio to the track, and with the playback feedback publish the audio it holds
  * @param  track: Audio track
  * @param  buf: Audio data
  * @param  len: Length in bytes
  * @retval None
  */
static void uac_track_write(struct AudioTrack *track, const u8 *buf, u32 len)
{
#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
	int32_t ret;
	uint64_t pos = 0;

	ret = AudioTrack_Write(track, buf, len, true);
	if (ret > 0) {
		uac_play_level.written_frames += (u32)ret / uac_play_level.frame_bytes;
	}
	/* The frames the track consumed, the rest is still queued */
	ret = AudioTrack_GetPosition(track, &pos);
	if (ret == AUDIO_OK) {
		/* The mixer position moves in blocks: average two samples to smooth the steps out */
		u32 us = (u32)(((u64)(uac_play_level.written_frames - (u32)pos) * 1000000U) / uac_play_level.sampling_freq);
		uac_play_level.queued_us = (us + uac_play_level.last_us) / 2U;
		uac_play_level.last_us = us;
	}
#if USBD_UAC_PLAY_FEEDBACK_DEBUG
	{
		/* Task context: the callback runs in the ISR, where no log is allowed. Sampled at every
		   write, the feedback only changes with the level the writes move */
		u32 value = uac_fb_debug_value;
		u32 now = rtos_time_get_current_system_time_ms();

		uac_fb_debug_stat.fb_min = MIN(uac_fb_debug_stat.fb_min, value);
		uac_fb_debug_stat.fb_max = MAX(uac_fb_debug_stat.fb_max, value);
		uac_fb_debug_stat.lvl_sum += uac_fb_debug_level_us;
		uac_fb_debug_stat.cnt++;
		if ((now - uac_fb_debug_stat.last_ms) >= USBD_UAC_PLAY_FEEDBACK_DEBUG_INTERVAL_MS) {
			/* 16.16 frames per ms; level/target in us */
			RTK_LOGS(TAG, RTK_LOG_INFO, "FB %08x-%08x lvl %d tgt %d\n", uac_fb_debug_stat.fb_min, uac_fb_debug_stat.fb_max,
					 uac_fb_debug_stat.lvl_sum / (s32)uac_fb_debug_stat.cnt, uac_fb_debug_target_us);
			memset(&uac_fb_debug_stat, 0, sizeof(uac_fb_debug_stat));
			uac_fb_debug_stat.last_ms = now;
			uac_fb_debug_stat.fb_min = 0xFFFFFFFFU;
		}
	}
#endif
#else
	AudioTrack_Write(track, buf, len, true);
#endif
}
#endif

#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
/**
  * @brief  Start publishing the audio held by a new track for the playback feedback
  * @param  frame_bytes: Bytes per frame written to the track
  * @param  sampling_freq: Sampling frequency of the track
  * @param  buf_bytes: Size of the track buffer
  * @retval None
  */
static void uac_play_level_start(u32 frame_bytes, u32 sampling_freq, u32 buf_bytes)
{
	uac_play_level.written_frames = 0U;
	uac_play_level.frame_bytes = frame_bytes;
	uac_play_level.sampling_freq = sampling_freq;
	uac_play_level.last_us = 0U;
	uac_play_level.queued_us = 0U;
	uac_play_level.target_us = (u32)(((u64)(buf_bytes / frame_bytes) * 1000000U) / sampling_freq / 2U);
#if USBD_UAC_PLAY_FEEDBACK_DEBUG
	/* Drop what the previous track left, it prints its first line one interval from now */
	memset(&uac_fb_debug_stat, 0, sizeof(uac_fb_debug_stat));
	uac_fb_debug_stat.last_ms = rtos_time_get_current_system_time_ms();
	uac_fb_debug_stat.fb_min = 0xFFFFFFFFU;
#endif
}
#endif

/**
  * @brief  Handle UAC stream format (sampling rate / channel count / sample width) changes from the host
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  sampling_freq: New sampling frequency in Hz (0 means unchanged)
  * @param  channel_count: New channel count (0 means unchanged)
  * @param  byte_width: New sample byte width (0 means unchanged)
  * @retval None
  */
static void uac_cb_format_changed(u32 sampling_freq, u8 channel_count, u8 byte_width)
{
	uac_play_format_t play_format;

	/* The player thread snapshots the format under the same lock, refer to example_audio_track_play() */
	rtos_critical_enter(RTOS_CRITICAL_USB);
	if (sampling_freq != 0U) {
		uac_play_format.sampling_freq = sampling_freq;
	}
	if (channel_count != 0U) {
		uac_play_format.channel_count = channel_count;
	}
	if (byte_width != 0U) {
		uac_play_format.byte_width = byte_width;
	}
	play_format = uac_play_format;
	rtos_critical_exit(RTOS_CRITICAL_USB);

	if ((play_format.sampling_freq != 0U) && (play_format.byte_width != 0U) && (play_format.channel_count != 0U)) {
		uac_player_stop = 1;
		usbd_uac_stop_playback();
		rtos_sema_give(uac_ready_sema);
		//RTK_LOGS(TAG, RTK_LOG_INFO, "USBD set sampling_freq %d set channel_count %d\n", sampling_freq, channel_count);
	}
}
/* playback , USB OUT */
static void example_audio_track_play(void)
{
#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
	AudioTrackConfig track_config;
	struct AudioTrack *audio_track;
	u32 format;
	int track_buf_size;
	u32 track_rate;
	u32 track_channel;
	u32 track_format;
	u32 play_track_channel;
#if USBD_UAC_DEMUX_CH_DEBUG
	u32 idx = 0;
	u32 off = 0;
	u32 play_data_size;
	u32 audio_src_step;
	u32 audio_dst_step;
#endif
	uac_play_format_t play_format;
#else
	u32 total_len = 0;
	u32 log_ms = 0U;
#endif
	u32 read_dat_len = 0;
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_MIXER) && CONFIG_AUDIO_MIXER
	/* Gain set on the AudioTrack, refer to usbd_uac_get_play_gain() */
	u32 play_gain = USBD_UAC_GAIN_UNITY;
	u32 gain;
	int32_t vol_ret;
#endif

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
	/* One consistent snapshot: format_changed() rewrites the fields from the ISR */
	rtos_critical_enter(RTOS_CRITICAL_USB);
	play_format = uac_play_format;
	rtos_critical_exit(RTOS_CRITICAL_USB);
#endif

	/* usbd_uac_start_playback() fails until the host has configured the device, and keeps failing once the
	   stack is torn down: leave on any stop request instead of retrying forever. Nothing to
	   unwind here, no AudioTrack has been created yet. */
	while (usbd_uac_start_playback() != RTK_SUCCESS) {
		if ((uac_task_exiting != 0) || (uac_player_stop != 0) || (uac_app.quit != 0U)) {
			return;
		}
		rtos_time_delay_ms(5);
	}

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB

	/* audio trace config params */
	track_rate = play_format.sampling_freq;
	track_channel = play_format.channel_count;
	track_format = play_format.byte_width * 8;

	play_track_channel = track_channel;

#if USBD_UAC_DEMUX_CH_DEBUG
	/* Keep the front left and right channels of a multichannel stream */
	play_track_channel = MIN(track_channel, USBD_UAC_PLAY_MAX_TRACK_CHANNEL);
	audio_src_step = track_channel * track_format / 8;
	audio_dst_step = play_track_channel * track_format / 8;
#endif

	RTK_LOGS(TAG, RTK_LOG_INFO, "Audio track demo begin\n");

	//user should set sdk/component/soc/**/usrcfg/include/ameba_audio_hw_usrcfg.h's AUDIO_HW_AMPLIFIER_PIN to make sure amp is enabled.
	AudioService_Init();

	RTK_LOGS(TAG, RTK_LOG_INFO, "Audio ch:%d,rate:%d,bits=%d\n", track_channel, track_rate, track_format);

	switch (track_format) {
	case 16:
		format = AUDIO_FORMAT_PCM_16_BIT;
		break;
	case 24:
		format = AUDIO_FORMAT_PCM_24_BIT;
		break;
	case 32:
		format = AUDIO_FORMAT_PCM_32_BIT;
		break;
	default:
		format = AUDIO_FORMAT_PCM_16_BIT;
		break;
	}

	/* Every failure below stops the ISOC OUT stream armed above and frees the track, so a
	   failed session leaves nothing running or allocated */
	audio_track = AudioTrack_Create();
	if (!audio_track) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create AudioTrack fail\n");
		usbd_uac_stop_playback();
		return;
	}

	track_buf_size = AudioTrack_GetMinBufferBytes(audio_track, AUDIO_CATEGORY_MEDIA, track_rate, format, play_track_channel) * 4;
	if (track_buf_size == 0) {
		track_buf_size = track_rate * track_format / 8 * play_track_channel / 1000 * 100;
		RTK_LOGS(TAG, RTK_LOG_INFO, "Track buf resize to %d\n", track_buf_size);
	}

	track_config.category_type = AUDIO_CATEGORY_MEDIA;
	track_config.sample_rate = track_rate;
	track_config.format = format;
	track_config.channel_count = play_track_channel;
	track_config.buffer_bytes = track_buf_size;
	if (AudioTrack_Init(audio_track, &track_config, AUDIO_OUTPUT_FLAG_NONE) != AUDIO_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Audio track init fail\n");
		usbd_uac_stop_playback();
		AudioTrack_Destroy(audio_track);
		return;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Track buf size:%d\n", track_buf_size);

	/*for mixer version, this mean sw volume, for passthrough version, sw volume is not supported*/
	AudioTrack_SetVolume(audio_track, 1.0, 1.0);
	AudioTrack_SetStartThresholdBytes(audio_track, track_buf_size);

	if (AudioTrack_Start(audio_track) != AUDIO_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Audio track start fail\n");
		usbd_uac_stop_playback();
		AudioTrack_Destroy(audio_track);
		return;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC stop %d\n", uac_player_stop);
#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
	uac_play_level_start(play_track_channel * track_format / 8U, track_rate, (u32)track_buf_size);
#endif

	while ((uac_task_exiting != 1) && (uac_player_stop != 1) && (uac_app.quit == 0U)) {
		read_dat_len = usbd_uac_read(recv_buf, USB_AUDIO_BUF_SIZE * 2, 500, NULL);
		if (read_dat_len > 0) {
			/* The host mutes and sets the volume on the Feature Unit and keeps streaming: the mixer
			   applies it as the track volume, the passthrough version (no track volume) scales the data */
#if defined(CONFIG_AUDIO_MIXER) && CONFIG_AUDIO_MIXER
			gain = usbd_uac_get_play_gain();
			if (gain != play_gain) {
				vol_ret = AudioTrack_SetVolume(audio_track, (float)gain / (float)USBD_UAC_GAIN_UNITY, (float)gain / (float)USBD_UAC_GAIN_UNITY);
				/* Retried on the next read when refused */
				if (vol_ret == AUDIO_OK) {
					play_gain = gain;
				}
			}
#else
			usbd_uac_apply_play_ctrl(recv_buf, read_dat_len);
#endif
#if USBD_UAC_DEMUX_CH_DEBUG
			if (play_track_channel == track_channel) {
				uac_track_write(audio_track, recv_buf, read_dat_len);
				continue;
			}
			play_data_size = 0;
			//get the 2 channel data from the 4 channel
			/* Whole frames only, and never past play_buf: a short ISOC packet may end mid-frame */
			for (idx = 0, off = 0; ((idx + audio_src_step) <= read_dat_len) && ((off + audio_dst_step) <= sizeof(play_buf));
				 idx += audio_src_step, off += audio_dst_step) {
				// ch0 ch1 ch2 ch3 ch0 ch1 ch2 ch3 ch0 ch1 ch2 ch3
				// 24  24  24  24  24  24  24  24  24  24  24  24
				memcpy((void *)(play_buf + off), (const void *)(recv_buf + idx), audio_dst_step);
				play_data_size += audio_dst_step;
			}

			uac_track_write(audio_track, play_buf, play_data_size);
			//RTK_LOGS(TAG, RTK_LOG_INFO, "Audio track start %d-%d\n",read_dat_len,play_data_size);
#else
			uac_track_write(audio_track, recv_buf, read_dat_len);
#endif
		}
	}

	usbd_uac_stop_playback();

#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
	/* Back to the OUT ring level */
	uac_play_level.target_us = 0U;
#endif
	AudioTrack_Pause(audio_track);
	AudioTrack_Flush(audio_track);
	AudioTrack_Stop(audio_track);
	AudioTrack_Destroy(audio_track);

	audio_track = NULL;
#else
	total_len = 0;
	log_ms = rtos_time_get_current_system_time_ms();
	while ((uac_task_exiting != 1) && (uac_player_stop != 1) && (uac_app.quit == 0U)) {
		read_dat_len = usbd_uac_read(recv_buf, USB_AUDIO_BUF_SIZE * 2, 500, NULL);
		if (read_dat_len > 0) {
			total_len += read_dat_len;
			/* At most one line per interval: a read returns about 1 ms of audio */
			if ((rtos_time_get_current_system_time_ms() - log_ms) >= USBD_UAC_PLAY_LOG_INTERVAL_MS) {
				log_ms = rtos_time_get_current_system_time_ms();
				RTK_LOGS(TAG, RTK_LOG_INFO, "Audio track get %d %d\n", read_dat_len, total_len);
			}
		} else {
			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Audio Read Timeout\n");
			rtos_time_delay_ms(1);
		}
	}

	usbd_uac_stop_playback();
#endif

	RTK_LOGS(TAG, RTK_LOG_INFO, "Audio track demo stop\n\n\n");
}

static void example_usbd_uac_audio_track_thread(void *param)
{
	UNUSED(param);

	//should wait usb init success
	do {
		if (rtos_sema_take(uac_ready_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			break;
		}
		if (uac_app.quit != 0U) {
			break;
		}
		if (uac_task_exiting != 0) {
			break;
		}
		uac_player_stop = 0;
		/* Hold the lock for the whole playback session: it keeps a pending teardown
		   out of the class APIs this thread is inside. The hotplug thread sets
		   uac_task_exiting before it asks for the lock, so the loop below always
		   leaves and the wait is bounded. */
		rtos_mutex_take(uac_play_lock, RTOS_MAX_TIMEOUT);
		if ((uac_stack_ready != 0U) && (uac_app.quit == 0U)) {
			example_audio_track_play();
		}
		rtos_mutex_give(uac_play_lock);
	} while (1);

	/* Never deinits the stack: the stop owner does, once every worker is gone */
	usb_app_ctx_leave(&uac_app);
	rtos_task_delete(NULL);
}

#if USBD_UAC_ENABLE_RECORD
/* Replays the built-in clip as the microphone (USB IN) source while AT+USBDUAC=record is on */
static void example_usbd_uac_record_thread(void *param)
{
	u32 offset;
	u32 tx_fail_cnt;

	UNUSED(param);

	while (1) {
		if (rtos_sema_take(uac_record_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			break;
		}
		if (uac_app.quit != 0U) {
			break;
		}

		/* Hold the lock for the whole record session: it keeps a pending teardown out
		   of the class APIs this thread is inside. The hotplug thread sets
		   uac_task_exiting before it asks for the lock, so the loop below always
		   leaves and the wait is bounded. */
		rtos_mutex_take(uac_record_lock, RTOS_MAX_TIMEOUT);
		/* Switched off again before this session started */
		if ((uac_stack_ready == 0U) || (uac_record_on == 0U)) {
			rtos_mutex_give(uac_record_lock);
			continue;
		}

		/* Fails before the host has configured the device: the record ring would stay unsized */
		if (usbd_uac_start_record() != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC start record fail\n");
			uac_record_on = 0U;
			rtos_mutex_give(uac_record_lock);
			continue;
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "UAC record start\n");
		offset = 0U;
		tx_fail_cnt = 0U;
		while ((uac_record_on != 0U) && (uac_task_exiting == 0) && (uac_app.quit == 0U)) {
			/* One ms of audio per call, the clip loops. A live stream tolerates a lost chunk, so
			   keep the 1 ms pace and only report the first failure of a run, to stay off the
			   console at 1 kHz. */
			if (usbd_uac_write(&uac_record_audio_data[offset], USBD_UAC_RECORD_CHUNK_LEN) < 0) {
				if (tx_fail_cnt == 0U) {
					RTK_LOGS(TAG, RTK_LOG_WARN, "UAC record tx fail\n");
				}
				tx_fail_cnt++;
			} else {
				tx_fail_cnt = 0U;
			}
			offset += USBD_UAC_RECORD_CHUNK_LEN;
			if (offset >= uac_record_data_len) {
				offset = 0U;
			}
			rtos_time_delay_ms(USBD_UAC_RECORD_CHUNK_DELAY_MS);
		}
		usbd_uac_stop_record();
		/* A detach or a stop ends the session for good: the switch reads off until the next record,1 */
		rtos_critical_enter(RTOS_CRITICAL_USB);
		if ((uac_task_exiting != 0) || (uac_app.quit != 0U)) {
			uac_record_on = 0U;
		}
		rtos_critical_exit(RTOS_CRITICAL_USB);
		RTK_LOGS(TAG, RTK_LOG_INFO, "UAC record stop\n");
		rtos_mutex_give(uac_record_lock);
	}

	/* Never deinits the stack: the stop owner does, once every worker is gone */
	usb_app_ctx_leave(&uac_app);
	rtos_task_delete(NULL);
}

#endif /* USBD_UAC_ENABLE_RECORD */

/**
  * @brief  Parse a switch parameter
  * @param  arg: Parameter, 0|1|on|off, case-insensitive
  * @param  val: Result, 0 or 1
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG for anything else
  */
static int uac_parse_bool(const char *arg, u8 *val)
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
  * @brief  Print the AT+USBDUAC usage
  * @retval None
  */
static void uac_cmd_usage(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBDUAC=<cmd>[,<args>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  record[,<0|1|on|off>]  Loop the built-in clip on the mic (USB IN) stream, or stop it; default 1\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  status                 Print the host, mute, volume and record state\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  help                   Print this help\n");
}

/**
  * @brief  Print the playback volume the host set, in whole dB
  * @note   The host sends dB, its slider percent maps to dB by a curve of its own, so dB is what both
  *         sides agree on, refer to usbd_uac_get_play_volume()
  * @param  prefix: Text before the value
  * @retval None
  */
static void uac_print_volume(const char *prefix)
{
	s16 volume = usbd_uac_get_play_volume();
	s32 db;

	if ((u16)volume == USBD_UAC_VOLUME_SILENCE) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "%s-inf dB\n", prefix);
		return;
	}

	/* 1/256 dB, rounded to the nearest dB */
	db = ((s32)volume + ((volume < 0) ? -128 : 128)) / 256;
	RTK_LOGS(TAG, RTK_LOG_INFO, "%s%d dB\n", prefix, (int)db);
}

/**
  * @brief  Print the AT+USBDUAC=status lines
  * @retval None
  */
static void uac_cmd_status(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "host: %s\n", (uac_host_configured != 0U) ? "configured" : "not configured");
	if (uac_host_mute == USBD_UAC_STATE_UNSET) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "mute: -\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_INFO, "mute: %s\n", (uac_host_mute != 0U) ? "on" : "off");
	}
	if (uac_host_volume == USBD_UAC_STATE_UNSET) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "vol: -\n");
	} else {
		uac_print_volume("vol: ");
	}
#if USBD_UAC_ENABLE_RECORD
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: %s\n", (uac_record_on != 0U) ? "on" : "off");
#else
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: not support\n");
#endif
}

/**
  * @brief  AT+USBDUAC=record[,<0|1|on|off>]
  * @note   Shell thread. Switching on wakes the record thread, which streams until record,0, a detach or a
  *         stop; switching it on again while on, or off while off, changes nothing.
  * @param  argc: Parameter count, the subcommand included
  * @param  argv: Parameters
  * @retval Status
  */
static int uac_cmd_record(u16 argc, char *argv[])
{
#if USBD_UAC_ENABLE_RECORD
	u8 on = 1U;
	u8 was;

	if (uac_host_configured == 0U) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Host not connected\n");
		return -RTK_ERR_IO;
	}
	if ((argc > 2U) || ((argc == 2U) && (uac_parse_bool(argv[1], &on) != RTK_SUCCESS))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDUAC=record[,<0|1|on|off>]\n");
		return -RTK_ERR_BADARG;
	}

	rtos_critical_enter(RTOS_CRITICAL_USB);
	was = uac_record_on;
	uac_record_on = on;
	rtos_critical_exit(RTOS_CRITICAL_USB);
	/* NULL only if the example never created it; once created it is never deleted, refer to
	   uac_free_resource(), so the handle cannot be freed under this shell thread */
	if ((on != 0U) && (was == 0U)) {
		if ((uac_record_start_sema == NULL) || (rtos_sema_give(uac_record_start_sema) != RTK_SUCCESS)) {
			uac_record_on = 0U;
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Record fail %d\n", -RTK_ERR_IO);
			return -RTK_ERR_IO;
		}
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Record %s\n", (on != 0U) ? "on" : "off");

	return RTK_SUCCESS;
#else
	UNUSED(argc);
	UNUSED(argv);
	RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  AT+USBDUAC dispatcher
  * @param  argc: Parameter count, the subcommand included
  * @param  argv: Parameters, argv[0] the subcommand
  * @retval Status
  */
static int uac_cmd(u16 argc, char *argv[])
{
	const char *cmd = (argc != 0U) ? argv[0] : NULL;

	if ((cmd == NULL) || (_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		uac_cmd_usage();
		return (cmd == NULL) ? -RTK_ERR_BADARG : RTK_SUCCESS;
	}

	/* A hotplug reinit is fine: the app still runs */
	if (uac_app.state != USB_APP_STATE_RUNNING) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not running\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "status") == 0) {
		if (argc != 1U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDUAC=status\n");
			return -RTK_ERR_BADARG;
		}
		uac_cmd_status();
		return RTK_SUCCESS;
	}

	if (_stricmp(cmd, "record") == 0) {
		return uac_cmd_record(argc, argv);
	}

	RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBDUAC=help\n", cmd);
	return -RTK_ERR_BADARG;
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void uac_atcmd(u16 argc, char **argv)
{
	int ret = uac_cmd((argc != 0U) ? (u16)(argc - 1U) : 0U, &argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/**
  * @brief  Bring the stack and the worker threads up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int uac_start(void)
{
	int ret;
	u32 workers = 0U;
	rtos_task_t task;

	ret = usb_app_ctx_begin(&uac_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* Created before anything else and never deleted, see their declaration. */
	if (uac_play_lock == NULL) {
		ret = rtos_mutex_create(&uac_play_lock);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play lock fail\n");
			goto exit;
		}
	}
#if USBD_UAC_ENABLE_RECORD
	if (uac_record_lock == NULL) {
		ret = rtos_mutex_create(&uac_record_lock);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record lock fail\n");
			goto exit;
		}
	}
#endif

	ret = rtos_sema_create(&uac_ready_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ready sema fail\n");
		goto exit;
	}

#if USBD_UAC_ENABLE_RECORD
	/* Created once and never deleted, refer to uac_free_resource() */
	if (uac_record_start_sema == NULL) {
		ret = rtos_sema_create(&uac_record_start_sema, 0U, RTOS_SEMA_MAX_COUNT);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record sema fail\n");
			goto exit;
		}
	} else {
		/* Drop the sessions left queued by the previous run and its stop */
		while (rtos_sema_take(uac_record_start_sema, 0U) == RTK_SUCCESS) {
			/* drain */
		}
	}
#endif

#if USBD_UAC_HOTPLUG
	ret = rtos_sema_create(&uac_attach_status_changed_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create detach sema fail\n");
		goto exit;
	}
	uac_stack_down = 0U;
#endif

	/* A previous run ended in uac_wake_workers(), which leaves it raised */
	uac_task_exiting = 0;
	uac_host_configured = 0U;
	uac_host_mute = USBD_UAC_STATE_UNSET;
	uac_host_volume = USBD_UAC_STATE_UNSET;
#if USBD_UAC_ENABLE_RECORD
	uac_record_on = 0U;
#endif

	ret = usbd_init(&uac_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USB init fail\n");
		goto exit;
	}

	ret = usbd_uac_init(&uac_cb, &uac_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC init fail\n");
		goto clear_usb_driver_exit;
	}
	uac_stack_ready = 1;

	/* Workers first and the hotplug thread last: the hotplug thread is the only one that
	   tears the stack down on its own, so once it runs nothing is left to unwind here */
	ret = rtos_task_create(&task, "usbd_uac_audio_track_thread",
						   example_usbd_uac_audio_track_thread, NULL,
						   USBD_UAC_PLAYER_THREAD_STACK_SIZE, USBD_UAC_PLAYER_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create audio track fail\n");
		goto clear_workers_exit;
	}
	workers++;

#if USBD_UAC_ENABLE_RECORD
	ret = rtos_task_create(&task, "usbd_uac_record_thread",
						   example_usbd_uac_record_thread, NULL,
						   USBD_UAC_RECORD_THREAD_STACK_SIZE, USBD_UAC_RECORD_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record thread fail\n");
		goto clear_workers_exit;
	}
	workers++;
#endif

#if USBD_UAC_HOTPLUG
	ret = rtos_task_create(&task, "usbd_uac_hotplug_thread",
						   example_usbd_uac_hotplug_thread, NULL,
						   USBD_UAC_HOTPLUG_THREAD_STACK_SIZE, USBD_UAC_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create hotplug task fail\n");
		goto clear_workers_exit;
	}
#endif // USBD_UAC_HOTPLUG

	return RTK_SUCCESS;

	/* Failure unwind, strictly one-way: the workers leave first (they block on the
	   semaphores and call into the class), then the class, the core and the semaphores. */
clear_workers_exit:
	uac_app.quit = 1U;
	uac_wake_workers();
	if (usb_app_ctx_join(&uac_app, workers) != RTK_SUCCESS) {
		/* A worker may still run on the stack: keep it, the app stays not idle */
		uac_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}
	usbd_uac_deinit();

clear_usb_driver_exit:
	usbd_deinit();

exit:
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBD UAC demo aborted\n");
	uac_free_resource();
	usb_app_ctx_end(&uac_app);

	return ret;
}

static void example_usbd_uac_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbd_deinit(), which waits for no ISR on another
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

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the UAC device, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbd_uac_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD UAC demo start\n");

	return uac_start();
}

/**
  * @brief  Stop the UAC device and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbd_uac_stop(void)
{
	u32 workers = USBD_UAC_WORKER_CNT;

	if (usb_app_ctx_claim_stop(&uac_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&uac_app);
	}

	/* The playback loop needs the longest: usbd_uac_read() has a 500ms timeout and the
	   AudioTrack teardown follows */
	uac_wake_workers();
#if USBD_UAC_HOTPLUG
	rtos_sema_give(uac_attach_status_changed_sema);
	workers++;
#endif
	if (usb_app_ctx_join(&uac_app, workers) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone: this caller is the only one left on the stack. A hotplug
	   reinit racing the stop may have reopened the gate, close it again. */
	uac_stack_ready = 0;
#if USBD_UAC_HOTPLUG
	/* The hotplug thread lost the claim after a failed reinit: the stack is already down */
	if (uac_stack_down == 0U)
#endif
	{
		usbd_uac_deinit();
		usbd_deinit();
	}
	uac_free_resource();
	usb_app_ctx_end(&uac_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD UAC demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Example entry: start the UAC device from its own thread
  * @retval None
  */
void example_usbd_uac(void)
{
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD UAC demo start\n");

	ret = rtos_task_create(&task, "usbd_uac_thread", example_usbd_uac_thread, NULL,
						   USBD_UAC_INIT_THREAD_STACK_SIZE, USBD_UAC_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBD UAC thread fail\n");
	}
}
