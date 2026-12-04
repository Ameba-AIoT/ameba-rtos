/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "usbd_hid.h"
#include "usbd_uac.h"
#include "usbd_composite.h"
#include "os_wrapper.h"
#include "ameba_soc.h"
#include "platform_stdlib.h"
#include "basic_types.h"
#include "atcmd_service.h"
#include "usb_app.h"
#include "example_usbd_composite_hid_uac.h"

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

/* The HID function is the button interface of a Type-C headset, refer to README.md */
#ifndef CONFIG_USBD_HID_HEADSET
#error "usbd_composite_hid_uac needs the HID device type Headset buttons (CONFIG_USBD_HID_HEADSET)"
#endif

/* HID endpoint address: the headset buttons only report to the host */
#if defined(CONFIG_AMEBAGREEN2) || defined(CONFIG_RLE1509)
#define COMP_HID_INTR_IN_EP                           0x82U
#else
#define COMP_HID_INTR_IN_EP                           0x81U
#endif

/* UAC endpoint addresses */
#if defined(CONFIG_AMEBAGREEN2) || defined(CONFIG_RLE1509)
#define COMP_UAC_RECORD_EP                            0x84U
#define COMP_UAC_PLAY_EP                              0x05U
#define COMP_UAC_PLAY_FEEDBACK_EP                     0x83U
#else
/* A shared DFIFO SoC builds the record or the playback feedback, never both, refer to usbd_uac.h */
#define COMP_UAC_RECORD_EP                            0x83U
#define COMP_UAC_PLAY_EP                              0x04U
#define COMP_UAC_PLAY_FEEDBACK_EP                     0x83U
#endif

/* HID EP tx buffer size: one max packet, the key report is a single byte */
#define HID_INTR_IN_XFER_SIZE                         64U

/* Longest wait for the previous key report to complete: a few bIntervals */
#define COMP_HID_KEY_REPORT_TIMEOUT_MS                100U

/* The board plays 2 channels: a host stream of more channels (4/6/8) is cut down to its front
   left and right channels, a stereo or mono stream is played as is */
#define COMP_UAC_DEMUX_CH_DEBUG                       1
#define COMP_UAC_PLAY_MAX_TRACK_CHANNEL               2U

/* Without an audio framework the playback thread only counts the data, printed once per interval */
#define COMP_UAC_PLAY_LOG_INTERVAL_MS                 10000U

/* Mic recording, built with the class record path: CONFIG USB > UAC > Enable record (microphone) */
#ifdef CONFIG_USBD_UAC_RECORD
#define COMP_UAC_ENABLE_RECORD                        1
#else
#define COMP_UAC_ENABLE_RECORD                        0
#endif

// This configuration is used to enable a thread to check hotplug event
// and reset USB stack to avoid memory leak, only for example.
#define COMP_HOTPLUG                                  1

// Thread priorities
#define COMP_INIT_THREAD_PRIORITY                     5U
#define COMP_UAC_THREAD_PRIORITY                      4U
#define COMP_HOTPLUG_THREAD_PRIORITY                  8U
#define COMP_UAC_STATE_THREAD_PRIORITY                1U
// Thread stack sizes
#define COMP_INIT_THREAD_STACK_SIZE                   1024U
#define COMP_UAC_THREAD_STACK_SIZE                    (1024U * 16)
#define COMP_HOTPLUG_THREAD_STACK_SIZE                1024U
#define COMP_UAC_STATE_THREAD_STACK_SIZE              1024U

#if COMP_UAC_ENABLE_RECORD
/* Mic loopback record thread, switched by the "AT+USBDHIDUAC=record" command */
#define COMP_UAC_RECORD_THREAD_PRIORITY               4U
#define COMP_UAC_RECORD_THREAD_STACK_SIZE             (1024U * 4)
/* 1 ms of the 16kHz/2ch/16bit record format */
#define COMP_UAC_RECORD_CHUNK_LEN                     64U
#define COMP_UAC_RECORD_CHUNK_DELAY_MS                1U
#include "example_usbd_composite_hid_uac_record_audio_data.h"

/* The clip and COMP_UAC_RECORD_CHUNK_LEN are 16kHz/2ch/16bit, the format the mic reports shall match */
#if (USBD_UAC_RECORD_SAMPLING_FREQ != USBD_UAC_SAMPLING_FREQ_16K) || (USBD_UAC_RECORD_CHANNEL_COUNT != USBD_UAC_CHANNEL_COUNT_2) || \
	(USBD_UAC_RECORD_BYTE_WIDTH != USBD_UAC_BYTE_WIDTH_2)
#error "The built-in record clip is 16 kHz, 2 channels, 16-bit: select this record format in menuconfig, or replace the clip"
#endif

/* The record thread reads the table in whole chunks, refer to example_usbd_composite_hid_uac_record_thread() */
_Static_assert((sizeof(uac_record_audio_data) % COMP_UAC_RECORD_CHUNK_LEN) == 0U, "UAC record data len");
#endif

/* Private types -------------------------------------------------------------*/

/* AT subcommand of a headset button, and the parameter it needs, NULL for none */
typedef struct {
	const char *cmd;
	const char *arg;
	u8 key;
} composite_hid_key_t;

/* Playback format selected by the host, refer to composite_uac_cb_format_changed() */
typedef struct {
	u32 sampling_freq;
	u8 byte_width;
	u8 channel_count;
} composite_uac_play_format_t;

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

/* UAC user callbacks */
static int composite_uac_cb_set_config(void);
static void composite_uac_cb_mute_changed(u8 mute);
static void composite_uac_cb_volume_changed(u8 volume);
static void composite_print_volume(const char *prefix);
static void composite_uac_cb_format_changed(u32 sampling_freq, u8 channel_count, u8 byte_width);
#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
static u32 composite_uac_cb_get_play_feedback(void);
#endif
#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
static void uac_track_write(struct AudioTrack *track, const u8 *buf, u32 len);
#endif
#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
static void uac_play_level_start(u32 frame_bytes, u32 sampling_freq, u32 buf_bytes);
#endif

static void composite_cmd_usage(void);
static int composite_cmd(u16 argc, char *argv[]);
static void composite_atcmd(u16 argc, char **argv);

static int composite_init_stack(void);
#if COMP_HOTPLUG
static void composite_cb_status_changed(u8 old_status, u8 status);
#endif
static int composite_stop_workers(u32 count);
static void composite_release_stack(void);
static void composite_release_semas(void);
static void example_audio_track_play(void);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "COMP";

static const usbd_config_t composite_cfg = {
	.info = {
		.prod_str = "Realtek HID+UAC Composite Device",
	},
	/* MIDDLE not HIGHEST: USB ISR at INT_PRI_HIGHEST would preempt audio
	 * hardware (sport/GDMA use INT_PRI_MIDDLE) — starving I2S DMA completion
	 * breaks UAC playback, and starving HID intr-out completion delays volup.
	 * Matches acm_uac / standalone hid / standalone uac which all use MIDDLE. */
	.isr_priority = INT_PRI_MIDDLE,
	/* Enlarge this value if composite configuration descriptor is larger than 512B */
	/* .ctrl_xfer_buf_len = 512U, */
#if COMP_UAC_ENABLE_RECORD || defined(CONFIG_USBD_UAC_PLAY_FEEDBACK)
	/* The SOF paces the ISOC IN streams: the record packets and the playback feedback */
	.ext_intr_enable = USBD_SOF_INTR,
#endif
#if defined (CONFIG_AMEBASMART)
	.nptx_max_epmis_cnt = 100U,
#elif defined(CONFIG_AMEBAGREEN2)
	/* TxFIFO2 HID, TxFIFO3 feedback, TxFIFO4 record */
	.rx_fifo_depth = 436U,
	.ptx_fifo_depth = {0U, 256U, 32U, 256U, },
#elif defined(CONFIG_RLE1509)
	.rx_fifo_depth = 400U,
	.ptx_fifo_depth = {0U, 256U, 32U, 256U, },
#elif defined (CONFIG_AMEBAPRO3)
	/*DFIFO total 2232 DWORD, resv 8 DWORD for DMA addr and EP0 fixed 256 DWORD*/
	.rx_fifo_depth = 1424U,
	.ptx_fifo_depth = {256U, 32U, 256U, },
#endif
};

/* HID endpoint configuration */
static const usbd_hid_config_t hid_class_cfg = {
	.intr_in_xfer_size = HID_INTR_IN_XFER_SIZE,
	.intr_in_addr  = COMP_HID_INTR_IN_EP,
};

/* UAC endpoint configuration */
static const usbd_uac_config_t uac_class_cfg = {
	.play_ep_addr = COMP_UAC_PLAY_EP,
	.record_ep_addr = COMP_UAC_RECORD_EP,
	.play_feedback_ep_addr = COMP_UAC_PLAY_FEEDBACK_EP,
};

/* HID user callbacks */
static void composite_hid_cb_init(void) { }
static void composite_hid_cb_deinit(void) { }
static const usbd_hid_cb_t composite_hid_usr_cb = {
	.init = composite_hid_cb_init,
	.deinit = composite_hid_cb_deinit,
	.setup = NULL,
	.transmitted = NULL,
};

/* Headset buttons clicked by the AT subcommands */
static const composite_hid_key_t composite_hid_keys[] = {
	{"play", NULL, USBD_HID_HEADSET_KEY_PLAY_PAUSE},
	{"vol", "up", USBD_HID_HEADSET_KEY_VOLUME_UP},
	{"vol", "down", USBD_HID_HEADSET_KEY_VOLUME_DOWN},
	{"mute", NULL, USBD_HID_HEADSET_KEY_MUTE},
	{"voice", NULL, USBD_HID_HEADSET_KEY_VOICE_COMMAND},
};

static usbd_uac_cb_t composite_uac_cb = {
	.init = NULL,
	.deinit = NULL,
	.setup = NULL,
	.set_config = composite_uac_cb_set_config,
	.status_changed = NULL,
	.mute_changed = composite_uac_cb_mute_changed,
	.volume_changed = composite_uac_cb_volume_changed,
	.format_changed = composite_uac_cb_format_changed,
	.sof = NULL,
#ifdef CONFIG_USBD_UAC_PLAY_FEEDBACK
	.get_play_feedback = composite_uac_cb_get_play_feedback,
#endif
};

/* UAC mute/volume state: updated by ISR callbacks, dumped by the state thread,
   possibly on another core. COMP_UAC_STATE_UNSET until the host sets it. The volume
   only flags that the host set one, it is printed in dB, refer to composite_print_volume() */
#define COMP_UAC_STATE_UNSET                          0xFFU
static volatile u8 uac_cur_mute = COMP_UAC_STATE_UNSET;
static volatile u8 uac_cur_volume = COMP_UAC_STATE_UNSET;
static rtos_sema_t uac_state_sema;
/* 1 from the SET_CONFIGURATION of the host to the next detach, refer to composite_uac_cb_set_config() */
static volatile u8 composite_host_configured;

/* UAC audio data buffers and play control */
#define COMP_USBD_AUDIO_MS_BUF_SIZE               1024U
#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
static u8 play_buf[COMP_USBD_AUDIO_MS_BUF_SIZE];
#endif
static u8 recv_buf[COMP_USBD_AUDIO_MS_BUF_SIZE * 2];

static rtos_sema_t uac_ready_sema;
static volatile u8 audio_task_stop;

/* Serialize the composite stack bring up/tear down against everything that calls into
 * it: the playback thread holds composite_play_lock for a session, the key subcommands hold
 * composite_hid_lock around its usbd_hid_* calls, the record thread holds
 * composite_record_lock for a session, and the hotplug thread takes them all before it
 * touches the stack. One lock per path rather than a single one, so that playback,
 * record and HID still run at the same time.
 * Created once and never deleted: the HID commands run on the shell thread, which lives
 * as long as the firmware and can not be joined by the example, so there is no point in
 * time at which these mutexes are provably unreferenced. composite_stack_ready is the
 * gate that keeps callers off the stack instead. */
static rtos_mutex_t composite_play_lock = NULL;
static rtos_mutex_t composite_hid_lock = NULL;
#if COMP_UAC_ENABLE_RECORD
static rtos_mutex_t composite_record_lock = NULL;
#endif
/* 1: the whole composite stack is up, the class APIs may be called. Cleared before any
 * tear down, so a non-zero value also implies the locks are valid.
 * usbd_uac_deinit()/usbd_hid_deinit() free the ring buffers, semaphores and TX buffer that
 * usbd_uac_read(), usbd_uac_write() and usbd_hid_send_report() dereference; the bounded wait this replaces only covered playback, and could time out
 * anyway, which is what happens on SMP where the workers run on the other core. */
static volatile u8 composite_stack_ready;
/* Raised before the hotplug thread asks for the locks, so every worker session loop
 * leaves and releases its lock: unlike composite_app.quit it is cleared again once the
 * stack is back up, so a detach does not end the worker threads for good. */
static volatile u8 composite_teardown;

/* Start/stop state: every worker leaves its loop on composite_app.quit and is joined, never
   deleted from outside; example_usbd_composite_hid_uac_stop() or the hotplug thread after a
   failed reinit owns the teardown */
static usb_app_ctx_t composite_app;
/* Number of worker threads of the current run, all joined by the teardown owner */
static u32 composite_worker_cnt;

#if COMP_HOTPLUG
static rtos_sema_t composite_attach_status_changed_sema;
/* Written by the ISR, read by the hotplug thread, possibly on another core */
static volatile u8 composite_attach_status;

/* Composite-level callback: forwarded the aggregated attach status by the
   composite framework, used to drive the hotplug thread. */
static const usbd_composite_cb_t composite_usr_cb = {
	.status_changed = composite_cb_status_changed,
};
#define COMP_CB (&composite_usr_cb)
#else
#define COMP_CB NULL
#endif

/* UAC format info updated by format_changed callback */
static composite_uac_play_format_t uac_play_format = {
	.sampling_freq = USBD_UAC_SAMPLING_FREQ_48K,
	.byte_width = USBD_UAC_BYTE_WIDTH_2,
	.channel_count = USBD_UAC_CHANNEL_COUNT_2,
};

#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
static uac_play_level_t uac_play_level;
#endif

#if COMP_UAC_ENABLE_RECORD
static rtos_sema_t uac_record_start_sema;
/* Record switch of AT+USBDHIDUAC=record: set by the shell thread, cleared by the record thread when a
   session ends on a detach or a stop, under RTOS_CRITICAL_USB */
static volatile u8 composite_record_on;
#endif

/* Exported variables --------------------------------------------------------*/

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not */
ATCMD_TABLE_DATA_SECTION
const log_item_t usbd_composite_hid_uac_cmd_table[] = {
	{"+USBDHIDUAC", composite_atcmd},
};

/* Private functions ---------------------------------------------------------*/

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
static u32 composite_uac_cb_get_play_feedback(void)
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

	return (u32)((s32)nominal + (s32)(((s64)max_delta * diff) / target_us));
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
}
#endif

/**
  * @brief  Audio format change notification from the USB host
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  sampling_freq: New sampling frequency
  * @param  channel_count: New channel count
  * @param  byte_width: New sample byte width
  * @retval void
  */
static void composite_uac_cb_format_changed(u32 sampling_freq, u8 channel_count, u8 byte_width)
{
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
	rtos_critical_exit(RTOS_CRITICAL_USB);

	if (sampling_freq && channel_count && byte_width) {
		/* Stop the current stream so usbd_uac_read returns at once (next_xfer=0) and the
		 * player thread restarts with the new format, re-arming the ISOC OUT EP. Without
		 * this the read loop live-locks on stale data after a mid-stream rate change. */
		audio_task_stop = 1;
		usbd_uac_stop_playback();
		rtos_sema_give(uac_ready_sema);
	}
}

/**
  * @brief  SET_CONFIGURATION of the host
  * @note   ISR context
  * @retval RTK_SUCCESS
  */
static int composite_uac_cb_set_config(void)
{
	composite_host_configured = 1U;
	return RTK_SUCCESS;
}

/**
  * @brief  Mute state change notification from the USB host
  * @note   This function is called within an ISR context; only lightweight state
  *         updates are permitted.
  * @param  mute: 1 if muted, 0 otherwise
  * @retval void
  */
static void composite_uac_cb_mute_changed(u8 mute)
{
	uac_cur_mute = mute;
	rtos_sema_give(uac_state_sema);
}

/**
  * @brief  Volume change notification from the USB host
  * @note   This function is called within an ISR context; only lightweight state
  *         updates are permitted.
  * @param  volume: New volume level
  * @retval void
  */
static void composite_uac_cb_volume_changed(u8 volume)
{
	uac_cur_volume = volume;
	rtos_sema_give(uac_state_sema);
}

/* UAC mute/volume state-dump thread */
static void example_usbd_composite_hid_uac_state_thread(void *param)
{
	u8 mute;
	u8 volume;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		if (rtos_sema_take(uac_state_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			break;
		}
		if (composite_app.quit != 0U) {
			break;
		}
		/* Only what the host has set so far, an unset item stays out of the line */
		mute = uac_cur_mute;
		volume = uac_cur_volume;
		if ((mute != COMP_UAC_STATE_UNSET) && (volume != COMP_UAC_STATE_UNSET)) {
			composite_print_volume((mute != 0U) ? "Mute:1 vol:" : "Mute:0 vol:");
		} else if (mute != COMP_UAC_STATE_UNSET) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Mute:%d\n", mute);
		} else if (volume != COMP_UAC_STATE_UNSET) {
			composite_print_volume("Vol:");
		} else {
			/* Nothing set yet */
		}
	}

	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/* playback , USB OUT */
static void example_audio_track_play(void)
{
#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
	composite_uac_play_format_t play_format;
#endif
	u32 read_dat_len = 0;
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_MIXER) && CONFIG_AUDIO_MIXER
	/* Gain set on the AudioTrack, refer to usbd_uac_get_play_gain() */
	u32 play_gain = USBD_UAC_GAIN_UNITY;
	u32 gain;
	int32_t vol_ret;
#endif
#ifndef CONFIG_SUPPORT_AUDIO_FOR_USB
	u32 total_len = 0;
	u32 log_ms = 0U;
#endif

	RTK_LOGS(TAG, RTK_LOG_INFO, "Audio track demo begin\n");

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
	/* One consistent snapshot: format_changed() rewrites the fields from the ISR */
	rtos_critical_enter(RTOS_CRITICAL_USB);
	play_format = uac_play_format;
	rtos_critical_exit(RTOS_CRITICAL_USB);
#endif

	/* Sizes the ISOC OUT ring buffer and arms the endpoint. Required on every build: without
	   it no OUT packet is ever received, so it must not depend on the audio framework. */
	while (usbd_uac_start_playback() != RTK_SUCCESS) {
		if (audio_task_stop || composite_teardown || composite_app.quit) {
			return;
		}
		rtos_time_delay_ms(5);
	}

#ifdef CONFIG_SUPPORT_AUDIO_FOR_USB
	{
		struct AudioTrack *audio_track;
		uint32_t format;
		int32_t track_buf_size;

		uint32_t g_track_rate = play_format.sampling_freq;
		uint32_t g_track_channel = play_format.channel_count;
		uint32_t g_track_format = play_format.byte_width * 8;

		uint32_t play_track_channel = g_track_channel;

#if COMP_UAC_DEMUX_CH_DEBUG
		uint32_t idx = 0, off = 0;
		/* Keep the front left and right channels of a multichannel stream */
		play_track_channel = MIN(g_track_channel, COMP_UAC_PLAY_MAX_TRACK_CHANNEL);
		uint32_t play_data_size;
		const uint32_t audio_src_step = g_track_channel * g_track_format / 8;
		const uint32_t audio_dst_step = play_track_channel * g_track_format / 8;
#endif

		//user should set sdk/component/soc/**/usrcfg/include/ameba_audio_hw_usrcfg.h's AUDIO_HW_AMPLIFIER_PIN to make sure amp is enabled.
		AudioService_Init();

		RTK_LOGS(TAG, RTK_LOG_INFO, "Audio ch:%u,rate:%u,bits=%u\n", g_track_channel, g_track_rate, g_track_format);

		switch (g_track_format) {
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

		track_buf_size = AudioTrack_GetMinBufferBytes(audio_track, AUDIO_CATEGORY_MEDIA, g_track_rate, format, play_track_channel) * 4;
		if (track_buf_size == 0) {
			track_buf_size = g_track_rate * g_track_format / 8 * play_track_channel / 1000 * 100;
			RTK_LOGS(TAG, RTK_LOG_INFO, "Track buf resize to %d\n", track_buf_size);
		} else {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Track buf size:%d\n", track_buf_size);
		}
		AudioTrackConfig  track_config;
		track_config.category_type = AUDIO_CATEGORY_MEDIA;
		track_config.sample_rate = g_track_rate;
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

		RTK_LOGS(TAG, RTK_LOG_INFO, "UAC stop %d\n", audio_task_stop);
#if defined(CONFIG_USBD_UAC_PLAY_FEEDBACK) && defined(CONFIG_SUPPORT_AUDIO_FOR_USB)
		uac_play_level_start(play_track_channel * g_track_format / 8U, g_track_rate, (u32)track_buf_size);
#endif

		/* quit and composite_teardown too: the thread clears audio_task_stop after its wake up,
		   possibly after a stop or a detach raised it */
		while (!audio_task_stop && !composite_teardown && !composite_app.quit) {
			read_dat_len = usbd_uac_read(recv_buf, COMP_USBD_AUDIO_MS_BUF_SIZE * 2, 500, NULL);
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
#if COMP_UAC_DEMUX_CH_DEBUG
				if (play_track_channel == g_track_channel) {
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
	}
#else
	/* No audio framework on this SoC: keep draining the ISOC OUT stream so the host
	   still sees a working speaker endpoint, and report the throughput instead. */
	log_ms = rtos_time_get_current_system_time_ms();
	while (!audio_task_stop && !composite_teardown && !composite_app.quit) {
		read_dat_len = usbd_uac_read(recv_buf, COMP_USBD_AUDIO_MS_BUF_SIZE * 2, 500, NULL);
		if (read_dat_len > 0) {
			total_len += read_dat_len;
			/* At most one line per interval: a read returns about 1 ms of audio */
			if ((rtos_time_get_current_system_time_ms() - log_ms) >= COMP_UAC_PLAY_LOG_INTERVAL_MS) {
				log_ms = rtos_time_get_current_system_time_ms();
				RTK_LOGS(TAG, RTK_LOG_INFO, "Audio track get %d %d\n", read_dat_len, total_len);
			}
		} else {
			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Audio read timeout\n");
			rtos_time_delay_ms(1);
		}
	}

	usbd_uac_stop_playback();
#endif
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "Audio track demo stop\n\n\n");
}

/* Audio track thread */
static void example_usbd_composite_hid_uac_audio_track_thread(void *param)
{
	UNUSED(param);

	while (composite_app.quit == 0U) {
		if (rtos_sema_take(uac_ready_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			break;
		}
		if (composite_app.quit != 0U) {
			break;
		}
		audio_task_stop = 0;
		/* Hold the lock for the whole playback session: it keeps a pending teardown
		   out of the class APIs this thread is inside. The hotplug thread raises
		   audio_task_stop before it asks for the lock, so the loop inside always
		   leaves and the wait is bounded. */
		rtos_mutex_take(composite_play_lock, RTOS_MAX_TIMEOUT);
		if (composite_stack_ready != 0U) {
			example_audio_track_play();
		}
		rtos_mutex_give(composite_play_lock);
	}

	/* uac_ready_sema is owned by the teardown owner: the format_changed
	   callback gives it from ISR context, so this thread must never free it. */
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Send one headset key report, waiting for the previous one to complete
  * @note   The class keeps one IN transfer in flight and copies the report into its own TX
  *         buffer, so a busy endpoint only needs a few bIntervals. Called with composite_hid_lock held.
  * @param  report: Key bitmap, USBD_HID_HEADSET_KEY_* or 0 for all released
  * @retval Status
  */
static int composite_hid_send_key_report(u8 report)
{
	u32 wait_ms = 0U;
	int ret;

	for (;;) {
		ret = usbd_hid_send_report(&report, USBD_HID_HEADSET_REPORT_LEN);
		if ((ret != -RTK_ERR_BUSY) || (wait_ms >= COMP_HID_KEY_REPORT_TIMEOUT_MS)) {
			break;
		}
		rtos_time_delay_ms(1U);
		wait_ms++;
	}

	return ret;
}

/**
  * @brief  Click a headset button: report it pressed, then released
  * @note   Excluded from a pending stack teardown by composite_hid_lock
  * @param  key: One of USBD_HID_HEADSET_KEY_*
  * @retval Status
  */
static int composite_hid_key_click(u8 key)
{
	int ret;

	/* Gate on composite_stack_ready BEFORE touching the mutex: it is still NULL if
	   the example never got far enough to create it, and it is deliberately never
	   deleted, so a non-zero gate means the handle is valid. */
	if (composite_stack_ready == 0U) {
		return -RTK_ERR_IO;
	}
	/* Never enter the gated section, nor give, without the mutex */
	ret = rtos_mutex_take(composite_hid_lock, RTOS_MAX_TIMEOUT);
	if (ret != RTK_SUCCESS) {
		return -RTK_ERR_BUSY;
	}
	ret = -RTK_ERR_IO;
	if (composite_stack_ready != 0U) {
		ret = composite_hid_send_key_report(key);
		if (ret == RTK_SUCCESS) {
			/* All buttons released, else the host keeps the key held and repeats it */
			ret = composite_hid_send_key_report(0U);
		}
	}
	rtos_mutex_give(composite_hid_lock);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Key fail %d\n", ret);
		return -RTK_ERR_IO;
	}

	return RTK_SUCCESS;
}

#if COMP_UAC_ENABLE_RECORD
/* Mic loopback record: replays uac_record_audio_data[] as the mic input, once triggered */
static void example_usbd_composite_hid_uac_record_thread(void *param)
{
	u32 offset;
	u32 tx_fail_cnt;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		if (rtos_sema_take(uac_record_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			break;
		}
		if (composite_app.quit != 0U) {
			break;
		}

		/* Hold the lock for the whole record session: it keeps a pending teardown out
		   of the class APIs this thread is inside. composite_teardown is raised before
		   the lock is asked for, so the loop below always leaves. */
		rtos_mutex_take(composite_record_lock, RTOS_MAX_TIMEOUT);
		/* Switched off again before this session started */
		if ((composite_stack_ready == 0U) || (composite_record_on == 0U)) {
			rtos_mutex_give(composite_record_lock);
			continue;
		}

		/* Fails before the host has configured the device: the record ring would stay unsized */
		if (usbd_uac_start_record() != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC start record fail\n");
			composite_record_on = 0U;
			rtos_mutex_give(composite_record_lock);
			continue;
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "UAC record start\n");
		offset = 0U;
		tx_fail_cnt = 0U;
		while ((composite_record_on != 0U) && (composite_app.quit == 0U) && (composite_teardown == 0U)) {
			/* One ms of audio per call, the class cuts it into per-(micro)frame packets. A live
			   stream tolerates a lost chunk, so keep the 1 ms pace and only report the first
			   failure of a run, to stay off the console at 1 kHz. */
			if (usbd_uac_write(&uac_record_audio_data[offset], COMP_UAC_RECORD_CHUNK_LEN) < 0) {
				if (tx_fail_cnt == 0U) {
					RTK_LOGS(TAG, RTK_LOG_WARN, "UAC record tx fail\n");
				}
				tx_fail_cnt++;
			} else {
				tx_fail_cnt = 0U;
			}
			offset += COMP_UAC_RECORD_CHUNK_LEN;
			if (offset >= uac_record_data_len) {
				offset = 0U;
			}
			rtos_time_delay_ms(COMP_UAC_RECORD_CHUNK_DELAY_MS);
		}
		usbd_uac_stop_record();
		/* A detach or a stop ends the session for good: the switch reads off until the next record,1 */
		rtos_critical_enter(RTOS_CRITICAL_USB);
		if ((composite_app.quit != 0U) || (composite_teardown != 0U)) {
			composite_record_on = 0U;
		}
		rtos_critical_exit(RTOS_CRITICAL_USB);
		RTK_LOGS(TAG, RTK_LOG_INFO, "UAC record stop\n");
		rtos_mutex_give(composite_record_lock);
	}

	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}
#endif /* COMP_UAC_ENABLE_RECORD */

/**
  * @brief  Parse a switch parameter
  * @param  arg: Parameter, 0|1|on|off, case-insensitive
  * @param  val: Result, 0 or 1
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG for anything else
  */
static int composite_parse_bool(const char *arg, u8 *val)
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
  * @brief  Print the AT+USBDHIDUAC usage
  * @retval None
  */
static void composite_cmd_usage(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBDHIDUAC=<cmd>[,<args>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  play                   Click the HID Play/Pause key\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  vol,<up|down>          Click the HID Volume Up/Down key, the host adjusts its volume\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  mute                   Click the HID Mute key, the host toggles its mute\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  voice                  Click the HID Voice Command key\n");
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
static void composite_print_volume(const char *prefix)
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
  * @brief  Print the AT+USBDHIDUAC=status lines
  * @retval None
  */
static void composite_cmd_status(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "host: %s\n", (composite_host_configured != 0U) ? "configured" : "not configured");
	if (uac_cur_mute == COMP_UAC_STATE_UNSET) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "mute: -\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_INFO, "mute: %s\n", (uac_cur_mute != 0U) ? "on" : "off");
	}
	if (uac_cur_volume == COMP_UAC_STATE_UNSET) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "vol: -\n");
	} else {
		composite_print_volume("vol: ");
	}
#if COMP_UAC_ENABLE_RECORD
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: %s\n", (composite_record_on != 0U) ? "on" : "off");
#else
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: not support\n");
#endif
}

/**
  * @brief  AT+USBDHIDUAC=record[,<0|1|on|off>]
  * @note   Shell thread. Switching on wakes the record thread, which streams until record,0, a detach or a
  *         stop; switching it on again while on, or off while off, changes nothing.
  * @param  argc: Parameter count, the subcommand included
  * @param  argv: Parameters
  * @retval Status
  */
static int composite_cmd_record(u16 argc, char *argv[])
{
#if COMP_UAC_ENABLE_RECORD
	u8 on = 1U;
	u8 was;

	if ((argc > 2U) || ((argc == 2U) && (composite_parse_bool(argv[1], &on) != RTK_SUCCESS))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDHIDUAC=record[,<0|1|on|off>]\n");
		return -RTK_ERR_BADARG;
	}

	rtos_critical_enter(RTOS_CRITICAL_USB);
	was = composite_record_on;
	composite_record_on = on;
	rtos_critical_exit(RTOS_CRITICAL_USB);
	/* NULL only if the example never created it; once created it is never deleted, refer to
	   composite_release_semas(), so the handle cannot be freed under this shell thread */
	if ((on != 0U) && (was == 0U)) {
		if ((uac_record_start_sema == NULL) || (rtos_sema_give(uac_record_start_sema) != RTK_SUCCESS)) {
			composite_record_on = 0U;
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
  * @brief  AT+USBDHIDUAC dispatcher
  * @param  argc: Parameter count, the subcommand included
  * @param  argv: Parameters, argv[0] the subcommand
  * @retval Status
  */
static int composite_cmd(u16 argc, char *argv[])
{
	const char *cmd = (argc != 0U) ? argv[0] : NULL;
	const composite_hid_key_t *key = NULL;
	u8 known = 0U;
	u32 i;

	if ((cmd == NULL) || (_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		composite_cmd_usage();
		return (cmd == NULL) ? -RTK_ERR_BADARG : RTK_SUCCESS;
	}

	/* Refused while the app is not running, a hotplug reinit is fine */
	if (composite_app.state != USB_APP_STATE_RUNNING) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not running\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "status") == 0) {
		if (argc != 1U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDHIDUAC=status\n");
			return -RTK_ERR_BADARG;
		}
		composite_cmd_status();
		return RTK_SUCCESS;
	}

	for (i = 0U; i < (sizeof(composite_hid_keys) / sizeof(composite_hid_keys[0])); i++) {
		if (_stricmp(cmd, composite_hid_keys[i].cmd) == 0) {
			known = 1U;
			if ((composite_hid_keys[i].arg == NULL) ? (argc == 1U) : ((argc == 2U) && (_stricmp(argv[1], composite_hid_keys[i].arg) == 0))) {
				key = &composite_hid_keys[i];
				break;
			}
		}
	}
	if ((known == 0U) && (_stricmp(cmd, "record") != 0)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBDHIDUAC=help\n", cmd);
		return -RTK_ERR_BADARG;
	}

	if (composite_host_configured == 0U) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Host not connected\n");
		return -RTK_ERR_IO;
	}

	if (known == 0U) {
		return composite_cmd_record(argc, argv);
	}
	if (key == NULL) {
		if (_stricmp(cmd, "vol") == 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDHIDUAC=vol,<up|down>\n");
		} else {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDHIDUAC=%s\n", cmd);
		}
		return -RTK_ERR_BADARG;
	}
	if (composite_hid_key_click(key->key) != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Key %s%s%s\n", key->cmd, (key->arg != NULL) ? " " : "", (key->arg != NULL) ? key->arg : "");

	return RTK_SUCCESS;
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void composite_atcmd(u16 argc, char **argv)
{
	int ret = composite_cmd((argc != 0U) ? (u16)(argc - 1U) : 0U, &argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/**
  * @brief  Bring up the whole composite stack (core + each class + framework).
  * @note   Reused by both the initial start-up and the hotplug re-init path.
  * @retval RTK_SUCCESS on success, other HAL_Status code on failure (all partial resources rolled back)
  */
static int composite_init_stack(void)
{
	int ret;

	ret = usbd_init(&composite_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USB init fail\n");
		return ret;
	}

	/* Registered in interface order: UAC first and the HID buttons last, the layout of a Type-C
	   headset, so the audio interfaces keep the numbers they have in the standalone UAC device */
	ret = usbd_composite_uac_init(&composite_uac_cb, &uac_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC init fail\n");
		goto exit_usbd_init;
	}

	ret = usbd_composite_hid_init(&composite_hid_usr_cb, &hid_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "HID init fail\n");
		goto exit_uac_init;
	}

	ret = usbd_composite_init(COMP_CB);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Composite init fail\n");
		goto exit_hid_init;
	}

	return RTK_SUCCESS;

exit_hid_init:
	usbd_hid_deinit();
exit_uac_init:
	usbd_uac_deinit();
exit_usbd_init:
	usbd_deinit();
	return ret;
}

/**
  * @brief  Tear down the whole composite stack, in the reverse order of composite_init_stack():
  *         framework -> classes -> core.
  * @note   The playback loop must already be stopped (composite_stop_workers() or the
  *         hotplug thread does that) so the UAC class can be torn down safely.
  *         No return value: a teardown failure has no recoverable path, so the
  *         only sequence of release calls in this example lives here.
  * @retval None
  */
static void composite_deinit_stack(void)
{
	int ret;

	/* Refused only from interrupt context: the classes stay registered and their deinit would
	   refuse as well, so stop here rather than pull the core from under the composite device */
	ret = usbd_composite_deinit();
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Comp deinit fail %d\n", ret);
		return;
	}
	usbd_hid_deinit();
	usbd_uac_deinit();
	usbd_deinit();
}

#if COMP_HOTPLUG
/**
  * @brief  Take every lock that guards a call into the stack
  * @note   Always in this order, the only place more than one is held at a time
  * @retval None
  */
static void composite_state_lock_all(void)
{
	/* Tells the worker session loops to leave so they release their locks. */
	composite_teardown = 1;
	rtos_mutex_take(composite_play_lock, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(composite_hid_lock, RTOS_MAX_TIMEOUT);
#if COMP_UAC_ENABLE_RECORD
	rtos_mutex_take(composite_record_lock, RTOS_MAX_TIMEOUT);
#endif
}

/**
  * @brief  Release the locks taken by composite_state_lock_all()
  * @retval None
  */
static void composite_state_unlock_all(void)
{
	composite_teardown = 0;
#if COMP_UAC_ENABLE_RECORD
	rtos_mutex_give(composite_record_lock);
#endif
	rtos_mutex_give(composite_hid_lock);
	rtos_mutex_give(composite_play_lock);
}

/**
  * @brief  Composite attach-status change notification (ISR context).
  * @note   time-consuming operations are not permitted here.
  */
static void composite_cb_status_changed(u8 old_status, u8 status)
{
	UNUSED(old_status);
	if (status == USBD_ATTACH_STATUS_DETACHED) {
		composite_host_configured = 0U;
	}
	composite_attach_status = status;
	rtos_sema_give(composite_attach_status_changed_sema);
}

/* Tear down and re-init the whole composite stack on cable detach, to avoid
   memory leak across repeated plug/unplug. The audio playback loop is stopped
   first so the UAC class can be torn down safely. */
static void example_usbd_composite_hotplug_thread(void *param)
{
	u8 fatal = 0U;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* C-2: the USB OTG ISR is delivered on CPU0 (GIC ITARGETSR pins every SPI to core 0).
	   Pinning the threads that touch the device stack to CPU0 makes task<->ISR access
	   single-core, so deinit's local interrupt disable is meaningful again under SMP.
	   The worker threads stay unaffined: a pending deinit is excluded from them by
	   composite_play_lock / composite_hid_lock / composite_record_lock, not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	while (composite_app.quit == 0U) {
		if (rtos_sema_take(composite_attach_status_changed_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (composite_app.quit != 0U) {
				/* Stop requested: the stop owner tears the stack down */
				break;
			}
			if (composite_attach_status == USBD_ATTACH_STATUS_DETACHED) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "DETACHED\n");
				/* Ask the workers to leave their loops first: usbd_uac_stop_playback()/stop_record()
				   unblock a pending usbd_uac_read(), the flags end the loops. Both must
				   run while the stack is still up, so before the locks. */
				audio_task_stop = 1;
				usbd_uac_stop_playback();
				/* Each path holds its lock for as long as it is inside the class APIs,
				   so taking them all here waits until none of them is: unlike a bounded
				   wait, this can not time out and deinit under a caller that is still
				   running, which matters on SMP where it runs on the other core. */
				composite_state_lock_all();
				composite_stack_ready = 0;
				composite_deinit_stack();
				RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());
				if (composite_init_stack() != RTK_SUCCESS) {
					composite_state_unlock_all();
					fatal = 1U;
					break;
				}
				composite_stack_ready = 1;
				composite_state_unlock_all();
			} else if (composite_attach_status == USBD_ATTACH_STATUS_ATTACHED) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACHED\n");
			} else {
				RTK_LOGS(TAG, RTK_LOG_INFO, "INIT\n");
			}
		}
	}

	if (fatal != 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exited\n");
		/* composite_init_stack() rolled back everything it had brought up and left
		   composite_stack_ready cleared, so the stack is fully deinited and no ISR
		   callback can give a sema any more. */
		if (usb_app_ctx_claim_stop(&composite_app) != 0U) {
			/* No stop is in flight: join the other workers, then free the semaphores as the last owner */
			if (composite_stop_workers(composite_worker_cnt - 1U) != RTK_SUCCESS) {
				/* A worker may still use the semaphores: leak them, the app stays STOPPING */
				rtos_task_delete(NULL);
			}
			composite_release_semas();
			usb_app_ctx_end(&composite_app);
			rtos_task_delete(NULL);
		}
	}

	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}
#endif // COMP_HOTPLUG

/**
  * @brief  Wake every worker thread of a run whose quit flag is already raised, then join them
  * @note   Must run before composite_release_semas(): the workers block on those semaphores.
  *         A worker is never deleted from outside: it may be inside the class APIs or hold a
  *         lock. The playback loop needs the longest: usbd_uac_read() has a 500ms timeout and
  *         the AudioTrack teardown follows.
  * @param  count: Number of workers to join
  * @retval RTK_SUCCESS, or -RTK_ERR_TIMEOUT if one did not leave in time
  */
static int composite_stop_workers(u32 count)
{
	audio_task_stop = 1;
	usbd_uac_stop_playback();

	rtos_sema_give(uac_ready_sema);
#if COMP_UAC_ENABLE_RECORD
	rtos_sema_give(uac_record_start_sema);
#endif
	rtos_sema_give(uac_state_sema);
#if COMP_HOTPLUG
	rtos_sema_give(composite_attach_status_changed_sema);
#endif

	return usb_app_ctx_join(&composite_app, count);
}

/**
  * @brief  Tear the stack down if still up
  * @note   Only called once every worker is joined. The shell thread may be inside the HID
  *         class API: take its lock, exactly as the hotplug thread does.
  * @retval None
  */
static void composite_release_stack(void)
{
	rtos_mutex_take(composite_hid_lock, RTOS_MAX_TIMEOUT);
	if (composite_stack_ready != 0U) {
		composite_stack_ready = 0;
		composite_deinit_stack();
	}
	rtos_mutex_give(composite_hid_lock);
}

/**
  * @brief  Release the semaphores created by composite_start().
  * @note   The only place these handles are deleted. Call it after
  *         composite_stop_workers() and with the stack down only: an ISR callback
  *         (format_changed / mute_changed / volume_changed / status_changed) gives
  *         them, so no worker thread is allowed to free one on its own.
  * @retval None
  */
static void composite_release_semas(void)
{
#if COMP_HOTPLUG
	rtos_sema_delete(composite_attach_status_changed_sema);
	composite_attach_status_changed_sema = NULL;
#endif
	/* uac_record_start_sema is not deleted: the AT+USBDHIDUAC=record command gives it from the
	   shell thread, which can not be joined, as for the locks. A left over count is harmless:
	   at worst it starts one record session, which gates itself on composite_stack_ready. */
	rtos_sema_delete(uac_state_sema);
	uac_state_sema = NULL;
	rtos_sema_delete(uac_ready_sema);
	uac_ready_sema = NULL;
}

/**
  * @brief  Bring the composite stack and the worker threads up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int composite_start(void)
{
	int ret;
	rtos_task_t task;

	ret = usb_app_ctx_begin(&composite_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}
	composite_worker_cnt = 0U;

	/* Created once and never deleted, see their declaration. */
	if (composite_play_lock == NULL) {
		ret = rtos_mutex_create(&composite_play_lock);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create lock fail\n");
			goto exit;
		}
	}
	if (composite_hid_lock == NULL) {
		ret = rtos_mutex_create(&composite_hid_lock);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create lock fail\n");
			goto exit;
		}
	}
#if COMP_UAC_ENABLE_RECORD
	if (composite_record_lock == NULL) {
		ret = rtos_mutex_create(&composite_record_lock);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create lock fail\n");
			goto exit;
		}
	}
#endif

	ret = rtos_sema_create(&uac_ready_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
		goto exit;
	}

	ret = rtos_sema_create(&uac_state_sema, 0U, RTOS_SEMA_MAX_COUNT);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
		goto exit_release_sema;
	}
	/* Raised by composite_stop_workers() of a previous run, the new workers would leave at once */
	audio_task_stop = 0;
	composite_teardown = 0;
	composite_host_configured = 0U;
	uac_cur_mute = COMP_UAC_STATE_UNSET;
	uac_cur_volume = COMP_UAC_STATE_UNSET;
#if COMP_UAC_ENABLE_RECORD
	composite_record_on = 0U;
#endif

#if COMP_UAC_ENABLE_RECORD
	/* Created once and never deleted, refer to composite_release_semas() */
	if (uac_record_start_sema == NULL) {
		ret = rtos_sema_create(&uac_record_start_sema, 0U, RTOS_SEMA_MAX_COUNT);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
			goto exit_release_sema;
		}
	}
	/* Drop the wake up given by the stop of a previous run, it would start an unrequested session */
	while (rtos_sema_take(uac_record_start_sema, 0U) == RTK_SUCCESS) {
	}
#endif

#if COMP_HOTPLUG
	ret = rtos_sema_create(&composite_attach_status_changed_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
		goto exit_release_sema;
	}
#endif

	ret = composite_init_stack();
	if (ret != RTK_SUCCESS) {
		goto exit_release_sema;
	}
	composite_stack_ready = 1;

	/* Created here (after the init thread's own CPU1-bring-up delay has already
	 * elapsed) rather than from example_usbd_composite_hid_uac(), because a task's
	 * first blocking wait (sema_take/mutex/delay) hitting the same narrow
	 * boot window corrupts the FreeRTOS blocked-list bookkeeping. */
	/* Counted first: the new thread may preempt this one and need the count, refer to the hotplug thread */
	composite_worker_cnt++;
	ret = rtos_task_create(&task, "usbd_composite_playback_thread", example_usbd_composite_hid_uac_audio_track_thread, NULL, COMP_UAC_THREAD_STACK_SIZE,
						   COMP_UAC_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		composite_worker_cnt--;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create playback thread fail\n");
		goto exit_stop_workers;
	}

	/* Counted first: the new thread may preempt this one and need the count, refer to the hotplug thread */
	composite_worker_cnt++;
	ret = rtos_task_create(&task, "usbd_composite_state_thread", example_usbd_composite_hid_uac_state_thread, NULL, COMP_UAC_STATE_THREAD_STACK_SIZE,
						   COMP_UAC_STATE_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		composite_worker_cnt--;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create state thread fail\n");
		goto exit_stop_workers;
	}

#if COMP_UAC_ENABLE_RECORD
	/* Counted first: the new thread may preempt this one and need the count, refer to the hotplug thread */
	composite_worker_cnt++;
	ret = rtos_task_create(&task, "usbd_composite_record_thread", example_usbd_composite_hid_uac_record_thread, NULL, COMP_UAC_RECORD_THREAD_STACK_SIZE,
						   COMP_UAC_RECORD_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		composite_worker_cnt--;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record thread fail\n");
		goto exit_stop_workers;
	}
#endif

#if COMP_HOTPLUG
	/* Created last: the hotplug thread is the only one that tears the stack down on its
	   own, so once it runs nothing is left to unwind here */
	/* Counted first: the new thread may preempt this one and need the count, refer to the hotplug thread */
	composite_worker_cnt++;
	ret = rtos_task_create(&task, "usbd_composite_hotplug_thread", example_usbd_composite_hotplug_thread, NULL, COMP_HOTPLUG_THREAD_STACK_SIZE,
						   COMP_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		composite_worker_cnt--;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create hotplug thread fail\n");
		goto exit_stop_workers;
	}
#endif

	return RTK_SUCCESS;

	/* Failure unwind, strictly one-way: workers first (they block on the
	   semaphores and touch the UAC class), then the USB stack, then the
	   semaphores themselves. */
exit_stop_workers:
	composite_app.quit = 1U;
	if (composite_stop_workers(composite_worker_cnt) != RTK_SUCCESS) {
		/* A worker may still run on the stack: keep it, the app stays not idle */
		composite_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}
	composite_release_stack();

exit_release_sema:
	composite_release_semas();
exit:
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBD HID+UAC comp demo aborted\n");
	usb_app_ctx_end(&composite_app);

	return ret;
}

/* Init thread: bring up the composite stack and its workers, then leave */
static void example_usbd_composite_hid_uac_init_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbd_deinit(), which waits for no ISR on another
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
  * @brief  Start the HID+UAC composite device, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbd_composite_hid_uac_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD HID+UAC comp demo start\n");

	return composite_start();
}

/**
  * @brief  Stop the HID+UAC composite device and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbd_composite_hid_uac_stop(void)
{
	if (usb_app_ctx_claim_stop(&composite_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&composite_app);
	}

	/* The stack is still up, so usbd_uac_stop_playback() in there unblocks a pending usbd_uac_read() */
	if (composite_stop_workers(composite_worker_cnt) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone: only the shell thread may still reach the stack, through the lock.
	   A hotplug thread that lost the claim after a failed reinit left composite_stack_ready
	   cleared, so the stack is not deinited twice. */
	composite_release_stack();
	composite_release_semas();
	usb_app_ctx_end(&composite_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD HID+UAC comp demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Example entry: composite HID + UAC device, started from its own thread
  * @param  None
  * @retval None
  */
void example_usbd_composite_hid_uac(void)
{
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD HID+UAC comp demo start\n");

	ret = rtos_task_create(&task, "usbd_composite_init_thread",
						   example_usbd_composite_hid_uac_init_thread, NULL,
						   COMP_INIT_THREAD_STACK_SIZE,
						   COMP_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create init thread fail\n");
	}
}
