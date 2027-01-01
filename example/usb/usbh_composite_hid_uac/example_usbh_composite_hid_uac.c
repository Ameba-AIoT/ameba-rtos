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
#include "usbh_hid.h"
#include "usbh_uac.h"
#include "atcmd_service.h"
#include "usb_app.h"
#include "usb_audio_adapter.h"
#include "example_usbh_composite_hid_uac.h"


/* Private defines -----------------------------------------------------------*/

/**
 * @brief Enable hot-plug support for memory leak testing
 * When enabled, the system will automatically reinitialize after device removal
 */
#define USBH_COMP_HID_UAC_HOTPLUG                     1

/* Volume step of vol,up|down and of the HID volume keys, in percent */
#define USBH_UAC_VOL_STEP                                   10U
/* composite_vol_change() modes */
#define USBH_COMP_VOL_UP                                    0U
#define USBH_COMP_VOL_DOWN                                  1U
#define USBH_COMP_VOL_SET                                   2U
/* Volume in percent a stream starts from while the device volume can not be read, matching the other UAC host examples */
#define USBH_UAC_VOL_INIT                                   50U

/**
 * @brief Enable GPIO-driven power control for the attached USB device
 * When enabled, a GPIO pin (USB_DEV_PWR_CTRL_GPIO) is wired to the device's power switch
 * and registered as usbh_cb_t::set_vbus: the host core then owns VBUS and power cycles a device that
 * no longer answers a port reset. AT+USBHHIDUAC=hotplug requests such a power cycle.
 * This is distinct from USBH_COMP_HID_UAC_HOTPLUG, which only re-initializes the
 * host stack in software after a detach event.
 */
#define USBH_COMP_HID_UAC_GPIO_POWER_CTRL                   0

/**
 * @brief Statistics print interval in milliseconds
 * Play/record threads log their loop counters once per this period
 */
#define USBH_COMP_HID_UAC_DEBUG_TRACE_STEP                  10000U

/**
 * @brief Minimum interval in milliseconds between statistics prints triggered by a changed error counter
 */
#define USBH_COMP_HID_UAC_DEBUG_TRACE_ERR_STEP              1000U
/* Back-off (ms) before a stream that failed on an attached device is set up and started again */
#define USBH_COMP_HID_UAC_RECOVER_DELAY_MS                  500U

/**
 * @brief Time to wait after a set_mute/set_volume before the GET_CUR read-back,
 *        giving the device time to apply the new value before it is queried.
 */
#define USBH_COMP_HID_UAC_VERIFY_SETTLE_MS                  50

/**
 * @brief Number of frames for ISOC transfer buffer
 * Affects latency and buffer size for audio streaming
 */
#define USBH_COMP_HID_UAC_FRAME_CNT                         20

/**
 * @brief Record buffer size for audio capture
 */
#define USBH_COMP_HID_UAC_RECORD_BUFFER_SIZE                1024

/*
	Audio format configuration - Playback
	The PCM data obtained from the header file has the following format.
	It is necessary to ensure that the current UAC device supports this format; otherwise, it will result in no sound.
*/
#define USBH_COMP_HID_UAC_PLAYBACK_CHANNELS                     2       /* Stereo audio */
#define USBH_COMP_HID_UAC_PLAYBACK_BITWIDTH                     16      /* 16-bit audio samples */
#define USBH_COMP_HID_UAC_PLAYBACK_SAMPLING_FREQ                48000   /* 48kHz sample rate */

/* Thread priority definitions (higher number = higher priority) */
#define USBH_COMP_HID_UAC_INIT_THREAD_PRIORITY                  2       /* USB host init thread */
#define USBH_COMP_HID_UAC_MAIN_THREAD_PRIORITY                  5       /* USB host main thread */
#define USBH_COMP_HID_UAC_HOTPLUG_THREAD_PRIORITY               6       /* Hot-plug detection thread */
#define USBH_COMP_HID_UAC_PLAYBACK_THREAD_PRIORITY              4       /* Audio playback thread */
#define USBH_COMP_HID_UAC_KEY_THREAD_PRIORITY                   4       /* HID key actions */
#define USBH_COMP_HID_UAC_RECORD_THREAD_PRIORITY                4       /* Audio record thread */
/* Thread stack sizes */
#define USBH_COMP_HID_UAC_INIT_THREAD_STACK_SIZE                  900U
#define USBH_COMP_HID_UAC_MAIN_TASK_STACK_SIZE                    1024U
#define USBH_COMP_HID_UAC_HOTPLUG_THREAD_STACK_SIZE               768U
#define USBH_COMP_HID_UAC_PLAYBACK_THREAD_STACK_SIZE              1024U
#define USBH_COMP_HID_UAC_KEY_THREAD_STACK_SIZE                   1024U   /* Runs the volume/mute control requests of usbh_uac_set_xxx() */
/* Local monitoring opens playback with the selected USB device rate, channels and bit depth.
 * These set the PCM buffer size, not the task stack size. Recheck stack high-water marks
 * when a new format changes the conversion path or the local audio backend. */
#define USBH_COMP_HID_UAC_RECORD_THREAD_STACK_SIZE                2200U   /* Runs usbh_uac_set_format() and the local playback */

/**
 * @brief Enable data validation check
 * When enabled, fills audio buffer with test pattern for debugging
 */
#define USBH_COMP_HID_UAC_XFER_CHECK                        0

/* HID key presses queued for the key thread; a burst beyond this is dropped */
#define USBH_COMP_HID_UAC_KEY_QUEUE_DEPTH                   4U

/* Media keys decoded from the HID interface, Consumer Page usages, Ref HID Usage Tables 1.4 chapter 15 */
#define USBH_COMP_KEY_NONE                                  0U
#define USBH_COMP_KEY_VOLUME_UP                             1U
#define USBH_COMP_KEY_VOLUME_DOWN                           2U
#define USBH_COMP_KEY_MUTE                                  3U
#define USBH_COMP_KEY_PLAY_PAUSE                            4U
#define USBH_COMP_KEY_STOP                                  5U
#define USBH_COMP_KEY_CNT                                   5U

/* Poll period of the playback thread while paused */
#define USBH_COMP_HID_UAC_PAUSE_POLL_MS                     20U

/* Worker threads joined by a stop: play, record and key, plus hotplug */
#if USBH_COMP_HID_UAC_HOTPLUG
#define USBH_COMP_HID_UAC_WORKER_NUM                        4U
#else
#define USBH_COMP_HID_UAC_WORKER_NUM                        3U
#endif

#if !USBH_COMP_HID_UAC_XFER_CHECK
#include "example_usbh_composite_hid_uac_audio_data.h"
#endif

/* Private types -------------------------------------------------------------*/

/**
 * @brief Common channel state shared by playback and record.
 *
 * Both the play and record pipes track their own thread handle, error
 * counts, audio loop counters, and volume - this type avoids duplicating
 * the field list.
 */
typedef struct {
	rtos_task_t task;				/*!< Resident worker handle */
	int err_count;					/*!< Transfer error count */
	u32 count;						/*!< Total loops completed */
	u8 cur_volume;					/*!< Current volume [0..100] */
	u8 mute;						/*!< Last mute state set on the device, 1: muted */
	__IO u8 on;						/*!< Stream switch of AT+USBHHIDUAC=play|record: play on, record off after attach */
} uac_chan_ctx_t;

/**
 * @brief Application-level context structure for USB host composite HID + UAC demo.
 *
 * Groups all module state synchronization primitives, thread handles, status
 * flags, statistical counters, audio control state into a single object so
 * that the code is easier to read, reset, and (in future) instantiate.
 */
typedef struct {
	/* ---- Audio record state ---- */
	uac_chan_ctx_t record;

	/* ---- Audio playback state ---- */
	uac_chan_ctx_t playback;

	/* ---- Synchronization primitives ---- */
	rtos_sema_t detach_sema;			/*!< Signaled when device is detached */
	rtos_sema_t playback_start_sema;		/*!< Signaled when playback setup is complete */
	rtos_sema_t record_start_sema;		/*!< Signaled when record setup is complete */
	rtos_queue_t key_queue;				/*!< HID key presses, USBH_COMP_KEY_xxx each */
	rtos_task_t key_task;				/*!< HID key action thread handle */

#if USBH_COMP_HID_UAC_HOTPLUG
	rtos_task_t hotplug_task;			/*!< Hot-plug monitoring thread handle */
#endif

	__IO u8 is_ready;					/*!< Device enumerated and configured */
	/* Set by the key thread, acted on by the playback thread, which owns the stream */
	__IO u8 play_pause;					/*!< 1: playback paused */
	__IO u8 play_rewind;				/*!< 1: restart from the beginning on resume */
} uac_host_ctx_t;

/* One media key and where the HID interface reports it */
typedef struct {
	usbh_hid_field_t field;				/*!< Field declaring the key */
	const char *name;					/*!< Printed on a press */
	u16 usage;							/*!< Consumer usage */
	u8 found;							/*!< The device declares the key */
} usbh_comp_key_t;

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int composite_hid_cmd(u16 argc, u8 *argv[]);
static void composite_hid_atcmd(u16 argc, char **argv);
static int composite_vol_change(u8 mode, u8 val, u8 stream, u8 *vol);

static void hid_cb_attached(void);
static u8 hid_cb_setup(u8 idx, const usbh_hid_itf_info_t *info);
static void hid_cb_report(u8 idx, const u8 *buf, u32 len);
static int uac_cb_init(void);
static void uac_cb_deinit(void);
static void uac_cb_attached(void);
static void uac_cb_detached(void);
static void uac_cb_setup(void);
static void uac_cb_process(usb_host_t *host, u8 msg);
#if USBH_COMP_HID_UAC_GPIO_POWER_CTRL
static int composite_set_vbus(usb_host_t *host, u8 on);
#endif

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "COMP";

#if USBH_COMP_HID_UAC_XFER_CHECK
/** Fixed-pattern playback buffer used only by the data validation path. */
static u32 uac_audio_data_2ch_len = 1200;
static unsigned char uac_audio_data_2ch[1200] = {0,};
#endif

/** Single application context instance - all module state lives here. */
static uac_host_ctx_t uac_ctx = {
	.record = {
		.cur_volume = USBH_UAC_VOL_INIT,
	},
	.playback = {
		.cur_volume = USBH_UAC_VOL_INIT,
	},
};

/**
 * @brief Global record buffer for audio capture.
 * Defined separately from uac_chan_ctx_t because its size (1024 bytes)
 * would make the channel struct unnecessarily large if embedded.
 */
static u8 uac_record_buffer[USBH_COMP_HID_UAC_RECORD_BUFFER_SIZE];

/* Serializes the USB stack bring up / tear down against the class API callers.
   usbh_uac_deinit() frees the ISOC ring buffers and the per-direction format
   tables that usbh_uac_playback_queue()/_read()/_set_alt_setting() dereference,
   usbh_hid_deinit() frees the HID control buffer and report ring, and
   usbh_deinit() memset()s the whole host handle. Each class API only checks its
   own ready state on entry, so under SMP a worker on core 1 can be past that check
   while core 0 frees what it walks. The callers must be excluded by lock, not by
   core.
   Split per direction, plus one for the control requests the shell commands issue,
   so full-duplex playback and capture still run concurrently - a single lock would
   serialize them against each other for no reason. The hotplug thread takes all
   three before tearing down, always in the order play, record, ctrl.
   Created by the first start and never deleted: the shell can not be joined by
   the example, so there is no point in time at which these mutexes are provably
   unreferenced. composite_stack_ready is the gate that keeps callers off the
   stack instead. */
static rtos_mutex_t composite_playback_mutex = NULL;
static rtos_mutex_t composite_record_mutex = NULL;
static rtos_mutex_t composite_ctrl_mutex = NULL;

/* 1: the whole stack is up and the class APIs may be called. Cleared before any
   tear down, so a non-zero value also implies the three mutexes are valid. Left 0
   by a failed hotplug rebuild, which tells a stop the stack is down already. */
static volatile u8 composite_stack_ready = 0;

/* Set by the hotplug thread BEFORE it takes the locks, so a worker inside a
   playback or capture loop gives up its round instead of re-taking a lock between
   its own buffers and starving the teardown out. */
static volatile u8 composite_teardown = 0;

#if USBH_COMP_HID_UAC_HOTPLUG
/* 1 from USBH_EVENT_RESET / USBH_EVENT_POWER_CYCLE / USBH_EVENT_ERROR until the hotplug thread takes the
   detach it causes: the core brings the device back itself or waits for a replug, so the stack is
   kept, not rebuilt. A rebuild would cut VBUS again and renew the core reset budgets. Cleared by
   USBH_EVENT_DISCONNECTED, a real unplug. Written by the host task, read by the hotplug thread. */
static volatile u8 composite_keep_stack = 0;
#endif

/* Start/stop state: example_usbh_composite_hid_uac_stop(), or the hotplug thread when the
   stack can not be rebuilt, sets quit, wakes the play, record, key and hotplug threads and
   joins them */
static usb_app_ctx_t composite_app;

/* Media keys, indexed by USBH_COMP_KEY_xxx - 1. Located in the HID setup callback, before the reports flow,
   read by the HID report thread. */
static usbh_comp_key_t composite_keys[USBH_COMP_KEY_CNT] = {
	{.usage = 0xE9U, .name = "Volume Up"},
	{.usage = 0xEAU, .name = "Volume Down"},
	{.usage = 0xE2U, .name = "Mute"},
	{.usage = 0xCDU, .name = "Play/Pause"},
	{.usage = 0xB7U, .name = "Stop"},
};
/* HID interface carrying the media keys, 0xFF while none */
static volatile u8 composite_key_itf = 0xFFU;
/* Keys held in the previous report, bit n for composite_keys[n], for press-edge detection. Written by the HID
   report thread, cleared on HID attach: a device unplugged while a key is held never reports the release, and
   that stale key would swallow the first press of the same key on the next device. */
static u8 composite_key_held;

static const usbh_config_t usbh_cfg = {
	.speed = USB_SPEED_HIGH,
	.ext_intr_enable = USBH_SOF_INTR,
	.isr_priority = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_COMP_HID_UAC_MAIN_TASK_STACK_SIZE,
	.main_task_priority = USBH_COMP_HID_UAC_MAIN_THREAD_PRIORITY,
	.tick_source = USBH_SOF_TICK,
	.class_num = 2U,   /* HID + UAC */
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
	.init = uac_cb_init,
	.deinit = uac_cb_deinit,
	.attached = uac_cb_attached,
	.detached = uac_cb_detached,
	.setup = uac_cb_setup,
};

static const usbh_uac_config_t uac_class_cfg = {
	.isoc_in_frm_cnt = USBH_COMP_HID_UAC_FRAME_CNT,
	.isoc_out_frm_cnt = USBH_COMP_HID_UAC_FRAME_CNT,
};

static const usbh_hid_cb_t hid_cfg = {
	.attached = hid_cb_attached,
	.setup = hid_cb_setup,
	.report = hid_cb_report,
};

static const usbh_cb_t usbh_usr_cb = {
	.event = uac_cb_process,
#if USBH_COMP_HID_UAC_GPIO_POWER_CTRL
	.set_vbus = composite_set_vbus,
#endif
};

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not. Static and used:
   the section, kept by the linker, is the only user, and the name stays local in a usb_drd image */
ATCMD_TABLE_DATA_SECTION
__attribute__((used)) static const log_item_t usbh_composite_hid_uac_cmd_table[] = {
	{"+USBHHIDUAC", composite_hid_atcmd},
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Take one of the per-direction stack locks if the class API may be used
  * @note   Gates on composite_stack_ready BEFORE touching the mutex: the handle is
  *         still NULL if the example never started, and the flag is already cleared
  *         if a teardown is pending. A hotplug right after this check is harmless,
  *         the mutex stays valid and the re-check under it catches the loss.
  * @param  lock: One of composite_playback_mutex / _record_mutex / _ctrl_mutex
  * @retval RTK_SUCCESS when the lock is held and the stack is usable, -RTK_ERR_IO when
  *         the caller must give up without unlocking
  */
static int composite_lock(rtos_mutex_t lock)
{
	if ((composite_stack_ready == 0U) || (composite_teardown != 0U) || (composite_app.quit != 0U)) {
		return -RTK_ERR_IO;
	}

	/* An infinite wait from task context does not fail */
	rtos_mutex_take(lock, RTOS_MAX_TIMEOUT);

	if ((composite_stack_ready == 0U) || (composite_teardown != 0U) || (composite_app.quit != 0U)) {
		/* Lost the race against a teardown */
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

#if USBH_COMP_HID_UAC_GPIO_POWER_CTRL
#define USB_DEV_PWR_CTRL_GPIO  _PA_3

/**
  * @brief  Configure the device power-control GPIO as a push-pull output.
  * @param  GPIO_Pin: Pin wired to the USB device power switch (USB_DEV_PWR_CTRL_GPIO).
  * @retval None
  */
static void gpio_power_init(uint32_t GPIO_Pin)
{
	GPIO_InitTypeDef gpio_initstruct_temp;
	gpio_initstruct_temp.GPIO_Pin = GPIO_Pin;
	gpio_initstruct_temp.GPIO_Mode = GPIO_Mode_OUT;
	GPIO_Init(&gpio_initstruct_temp);
}

/**
  * @brief  Drive the device power-control GPIO. Only the LSB is used:
  *         0 cuts power to the device, 1 restores it.
  * @param  level: Output level to write; masked to BIT0 (0 = off, 1 = on).
  * @retval None
  */
static void gpio_power_trigger(u8 level)
{
	level = (u8)(level & 0x01U);
	GPIO_WriteBit(USB_DEV_PWR_CTRL_GPIO, level);
}

/**
  * @brief  One-time init of the power-control GPIO, with the device unpowered.
  *         VBUS is switched on by usbh_start() through composite_set_vbus(),
  *         so the device always starts from a power-on reset. Guarded by a static
  *         flag so repeated calls are no-ops.
  * @retval None
  */
static void gpio_init(void)
{
	static int init_ok = 0;
	if (init_ok == 0) {
		init_ok = 1;
		RTK_LOGS(TAG, RTK_LOG_INFO, "GPIO init\n");
		gpio_power_init(USB_DEV_PWR_CTRL_GPIO);
		gpio_power_trigger(0);
	}
}

/**
  * @brief  VBUS switch of the host core, see usbh_cb_t::set_vbus
  * @param  host: USB host handle
  * @param  on: 1 to power the device, 0 to cut its power
  * @retval RTK_SUCCESS
  */
static int composite_set_vbus(usb_host_t *host, u8 on)
{
	UNUSED(host);

	RTK_LOGS(TAG, RTK_LOG_INFO, "VBUS %d\n", on);
	gpio_power_trigger(on);

	return RTK_SUCCESS;
}
#endif

/**
  * @brief  HID attach callback: start the press-edge detection afresh
  * @retval None
  */
static void hid_cb_attached(void)
{
	composite_key_itf = 0xFFU;
	composite_key_held = 0U;
}

/**
  * @brief  HID setup callback: use the first HID interface declaring a media key
  * @note   Host task: no blocking call
  * @param  idx: Interface index
  * @param  info: Interface
  * @retval Protocol the interface shall run
  */
static u8 hid_cb_setup(u8 idx, const usbh_hid_itf_info_t *info)
{
	u8 found = 0U;

	if ((composite_key_itf != 0xFFU) || (info->report_desc == NULL)) {
		return USBH_HID_PROTOCOL_REPORT;
	}

	for (u8 i = 0U; i < USBH_COMP_KEY_CNT; i++) {
		composite_keys[i].found = (usbh_hid_find_field(info->report_desc, info->report_desc_len, USBH_HID_MAIN_ITEM_TAG_INPUT,
								   USBH_HID_UP_CONSUMER, composite_keys[i].usage, &(composite_keys[i].field)) == RTK_SUCCESS) ? 1U : 0U;
		found |= composite_keys[i].found;
	}
	if (found != 0U) {
		composite_key_itf = idx;
	}

	return USBH_HID_PROTOCOL_REPORT;
}

/**
  * @brief  HID report callback: queue the media keys pressed in a report of the media key interface
  * @param  idx: Interface index
  * @param  buf: Report
  * @param  len: Report length
  */
static void hid_cb_report(u8 idx, const u8 *buf, u32 len)
{
	const usbh_comp_key_t *k;
	u8 held = 0U;
	u8 key;

	if (idx != composite_key_itf) {
		return;
	}

	for (u8 i = 0U; i < USBH_COMP_KEY_CNT; i++) {
		k = &(composite_keys[i]);
		/* A report of another Report ID leaves the key as it was */
		if ((k->found == 0U) || ((k->field.report_id != 0U) && ((len == 0U) || (buf[0] != k->field.report_id)))) {
			held |= (u8)(composite_key_held & (1U << i));
			continue;
		}
		if (!usbh_hid_is_usage_active(buf, len, &(k->field))) {
			continue;
		}
		held |= (u8)(1U << i);
		/* Every INTR IN report is delivered, a held key included: act on the press edge only */
		if ((composite_key_held & (1U << i)) != 0U) {
			continue;
		}
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "%s\n", k->name);

		/* Runs on the HID report thread, which usbh_hid_deinit() waits for while the
		   teardown holds the stack locks: never block or call the class API here,
		   hand the key to the key thread instead. */
		if (uac_ctx.key_queue != NULL) {
			key = (u8)(i + 1U);
			if (rtos_queue_send(uac_ctx.key_queue, &key, 0U) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Key drop\n");
			}
		}
	}
	composite_key_held = held;
}

/**
  * @brief  Toggle the playback mute on a HID key press
  * @retval None
  */
static void composite_key_mute(void)
{
	uac_chan_ctx_t *chan;
	u8 stream;
	u8 mute;
	int ret;

	/* The whole toggle runs under the lock the AT mute command takes, so the two
	   can not toggle from a state the other one is about to change */
	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return;
	}
	/* The media keys of a headset act on its playback */
	stream = USBH_UAC_PLAYBACK;
	chan = &uac_ctx.playback;
	/* Toggle from what the device reports on the master channel: a device can keep
	   its mute across a re-attach. Fall back to the last state set when it can not
	   be read, e.g. no master mute control. */
	if (usbh_uac_get_mute(stream, 0U, &mute) == RTK_SUCCESS) {
		chan->mute = (mute != 0U) ? 1U : 0U;
	}
	mute = (chan->mute != 0U) ? 0U : 1U;
	ret = usbh_uac_set_mute(stream, mute);
	if (ret == RTK_SUCCESS) {
		chan->mute = mute;
	}
	composite_unlock(composite_ctrl_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Mute fail %d\n", ret);
		return;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Play mute %s\n", (mute != 0U) ? "on" : "off");
}

/**
  * @brief  HID key action thread
  * @note   Resident until stopped, woken by a stop through the queue. Volume and mute are control requests
  *         issued here under the ctrl lock; pause and stop only set flags, the
  *         playback thread stops and restarts the stream itself under its own lock.
  * @param  param: Unused.
  * @retval None
  */
static void example_usbh_composite_key_thread(void *param)
{
	u8 key;
	u8 vol;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		if (rtos_queue_receive(uac_ctx.key_queue, &key, RTOS_MAX_TIMEOUT) != RTK_SUCCESS) {
			continue;
		}
		if ((composite_app.quit != 0U) || (uac_ctx.is_ready == 0U)) {
			continue;
		}

		switch (key) {
		case USBH_COMP_KEY_VOLUME_UP:
			if (composite_vol_change(USBH_COMP_VOL_UP, 0U, USBH_UAC_PLAYBACK, &vol) == RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "Play vol %d\n", vol);
			}
			break;
		case USBH_COMP_KEY_VOLUME_DOWN:
			if (composite_vol_change(USBH_COMP_VOL_DOWN, 0U, USBH_UAC_PLAYBACK, &vol) == RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "Play vol %d\n", vol);
			}
			break;
		case USBH_COMP_KEY_MUTE:
			composite_key_mute();
			break;
		case USBH_COMP_KEY_PLAY_PAUSE:
			uac_ctx.play_pause = (uac_ctx.play_pause != 0U) ? 0U : 1U;
			break;
		case USBH_COMP_KEY_STOP:
			uac_ctx.play_rewind = 1U;
			uac_ctx.play_pause = 1U;
			break;
		default:
			break;
		}
	}

	uac_ctx.key_task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  UAC class init callback, invoked once when the composite UAC
  *         class driver is registered to the USB host stack.
  * @retval Status
  */
static int uac_cb_init(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "INIT\n");
	return RTK_SUCCESS;
}

/**
  * @brief  UAC class deinit callback, invoked when the class driver is
  *         unregistered (typically on `usbh_composite_deinit`).
  */
static void uac_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DEINIT\n");
}

/**
  * @brief  UAC attach callback, fired when a UAC-capable device is plugged
  *         in. Resets the per-connection statistics counters.
  */
static void uac_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACH\n");

	/* Reset per-connection counters */
	uac_ctx.playback.count = 0;
	uac_ctx.record.count = 0;
	uac_ctx.playback.err_count = 0;
	uac_ctx.record.err_count = 0;

	/* A new device starts playing, record off, unmuted as far as this demo knows */
	uac_ctx.play_pause = 0U;
	uac_ctx.play_rewind = 0U;
	uac_ctx.playback.mute = 0U;
	uac_ctx.record.mute = 0U;
	uac_ctx.playback.on = 1U;
	uac_ctx.record.on = 0U;
	uac_ctx.playback.cur_volume = USBH_UAC_VOL_INIT;
	uac_ctx.record.cur_volume = USBH_UAC_VOL_INIT;
}

/**
  * @brief  UAC detach callback, fired when the device is unplugged. Stops
  *         playback / capture pipelines and (in hot-plug test mode) signals
  *         the hot-plug worker to re-initialize the host stack.
  */
static void uac_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DETACH played=%d rec=%d\n",
			 uac_ctx.playback.count, uac_ctx.record.count);

	/* Clear ready flag - this will stop playback loop */
	uac_ctx.is_ready = 0;

	/* Immediately stop audio/record to prevent noise.
	   Deliberately NOT under the play/record locks: this callback runs on the USB
	   main task, and composite_deinit_stack() calls usbh_uac_deinit() while
	   holding them, which reaches this same callback - taking them here would
	   self-deadlock. The workers are kept off the stack by is_ready and the gate. */
	usbh_uac_playback_stop();
	usbh_uac_record_stop();

#if USBH_COMP_HID_UAC_HOTPLUG
	/* Signal hot-plug thread to reinitialize */
	rtos_sema_give(uac_ctx.detach_sema);
#endif
}

/**
  * @brief  UAC setup callback, fired after device enumeration and class
  *         setup completes. Marks the device ready and wakes the playback
  *         and record worker threads.
  */
static void uac_cb_setup(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "SETUP\n");

	/* Mark device as ready */
	uac_ctx.is_ready = 1;

	/* Signal playback thread that setup is complete */
	rtos_sema_give(uac_ctx.playback_start_sema);
	rtos_sema_give(uac_ctx.record_start_sema);
}

/**
  * @brief  Generic USB host process callback, used to react to top-level
  *         events such as connect / disconnect / probe failure.
  * @param  host: USB host handle (unused).
  * @param  msg:  Event identifier dispatched by the host core.
  * @retval Status
  */
static void uac_cb_process(usb_host_t *host, u8 msg)
{
	UNUSED(host);

	switch (msg) {
#if USBH_COMP_HID_UAC_HOTPLUG
	case USBH_EVENT_RESET:
	case USBH_EVENT_POWER_CYCLE:
	case USBH_EVENT_ERROR:
		/* Reported before the class detach it causes, see composite_keep_stack */
		composite_keep_stack = 1U;
		break;
#endif
	case USBH_EVENT_DISCONNECTED:
#if USBH_COMP_HID_UAC_HOTPLUG
		composite_keep_stack = 0U;
#endif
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
  * @brief  Hold the playback while paused by a HID key
  * @note   The stream is stopped for the pause, so no ISOC OUT bandwidth is used,
  *         and restarted on resume. Queued ring data plays first after a resume.
  * @param  offset: Playback position, reset to 0 when a Stop key asked for it
  * @retval RTK_SUCCESS to go on playing, -RTK_ERR_IO when the session has to end
  */
static int composite_play_pause(u32 *offset)
{
	if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	usbh_uac_playback_stop();
	composite_unlock(composite_playback_mutex);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Play paused\n");

	while ((uac_ctx.play_pause != 0U) && (uac_ctx.is_ready != 0U) && (composite_app.quit == 0U)
		   && (composite_teardown == 0U) && (uac_ctx.playback.on != 0U)) {
		rtos_time_delay_ms(USBH_COMP_HID_UAC_PAUSE_POLL_MS);
	}
	if ((uac_ctx.play_pause != 0U) || (uac_ctx.playback.on == 0U)) {
		/* Left for a detach, a teardown or play,0, not a resume */
		return -RTK_ERR_IO;
	}

	if (uac_ctx.play_rewind != 0U) {
		uac_ctx.play_rewind = 0U;
		*offset = 0U;
	}

	if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	usbh_uac_playback_start();
	composite_unlock(composite_playback_mutex);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Play resumed\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Set a stream that failed on a device still attached up again
  * @note   Waits the back-off, then wakes its worker as the setup callback does. Nothing to do if the
  *         device is gone, the next setup wakes it, or if the stream was switched off meanwhile.
  * @param  start_sema: Start sema of the stream worker
  * @param  chan: Stream state
  * @retval None
  */
static void composite_uac_recover(rtos_sema_t start_sema, const uac_chan_ctx_t *chan)
{
	rtos_time_delay_ms(USBH_COMP_HID_UAC_RECOVER_DELAY_MS);
	if ((uac_ctx.is_ready != 0U) && (composite_teardown == 0U) && (composite_app.quit == 0U) && (chan->on != 0U)) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Stream recover\n");
		rtos_sema_give(start_sema);
	}
}

/**
  * @brief  Audio playback worker thread.
  *
  *         Resident thread that lives until stopped. Each iteration:
  *           1. Blocks on `uac_ctx.playback_start_sema` until a device is set up.
  *           2. Queries and prints the OUT alt-settings advertised by the device.
  *           3. Selects the demo playback format (channels / bit-width / rate).
  *           4. Streams the embedded PCM buffer in randomly-sized chunks until
  *              the device disappears or the demo is shutting down.
  *           5. Stops the OUT pipeline and goes back to step 1.
  * @param  param: Unused.
  * @retval None
  */
static void example_usbh_composite_playback_thread(void *param)
{
	const u8 *uac_audio_data_2ch_handle = uac_audio_data_2ch;
	const usbh_uac_audio_fmt_t *fmt_info = NULL;
	const usbh_uac_audio_fmt_t *audio_fmt = NULL;
	const u8 *buffer = NULL;
	u32 audio_total_data_len = uac_audio_data_2ch_len;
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

	while (composite_app.quit == 0U) {
		/*
		 * PHASE 1: WAIT FOR DEVICE
		 **/
		/* Not again right after a device without this stream: the thread just keeps waiting */
		if (show_wait != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play wait setup\n");
		}
		show_wait = 1U;

		/* Block until device is attached */
		if (rtos_sema_take(uac_ctx.playback_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}

		/* Check if thread should exit */
		if (composite_app.quit != 0U) {
			break;
		}

		/* Check if device was removed during setup */
		if (uac_ctx.is_ready == 0) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Play not ready\n");
			continue;
		}

		if (uac_ctx.playback.on == 0U) {
			/* Switched off by AT+USBHHIDUAC=play,0: park here until play,1 gives the sema again */
			show_wait = 0U;
			continue;
		}

		if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
			continue;
		}

		if (!usbh_uac_is_playback_supported()) {
			composite_unlock(composite_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play not support\n");
			show_wait = 0U;
			continue;
		}

		/*
		 * PHASE 2: AUDIO FORMAT CONFIGURATION
		 **/

		/* Query available audio formats from device */
		fmt_info = usbh_uac_get_formats(USBH_UAC_PLAYBACK, &fmt_cnt);

		if ((fmt_info == NULL) || (fmt_cnt == 0)) {
			composite_unlock(composite_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Play get fmt fail\n");
			continue;
		}

		/* Log all available formats */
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

		/* Select matching audio format: the class matches a discrete rate or one within a continuous
		   range (FREQ=min-max above), and fails on a mismatch */
		if (usbh_uac_set_format(USBH_UAC_PLAYBACK, USBH_COMP_HID_UAC_PLAYBACK_CHANNELS,
								USBH_COMP_HID_UAC_PLAYBACK_BITWIDTH, USBH_COMP_HID_UAC_PLAYBACK_SAMPLING_FREQ) != RTK_SUCCESS) {
			composite_unlock(composite_playback_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Play set alt fail\n");
			continue;
		}

		/* Get frame size for selected format */
		frame_size = usbh_uac_get_frame_size(USBH_UAC_PLAYBACK);
		/* Release before the sleep and the playback loop below: the loop re-takes
		   the lock per buffer, so a teardown only waits for one usbh_uac_playback_queue()
		   rather than for the whole playback session. */
		composite_unlock(composite_playback_mutex);
		rtos_time_delay_ms(100);

		RTK_LOGS(TAG, RTK_LOG_INFO, "Play start, data=%d frame=%d\n", audio_total_data_len, frame_size);

#if USBH_COMP_HID_UAC_XFER_CHECK
		memset((void *)uac_audio_data_2ch, 0x00, uac_audio_data_2ch_len);
#endif

		/*
		 * PHASE 3: START AUDIO PLAYBACK
		 **/

		/* Start the audio stream */
		if (uac_ctx.is_ready != 0U) {
			if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
				continue;
			}
			usbh_uac_playback_start();
			composite_unlock(composite_playback_mutex);
			is_playing = 1;
			playback_loop_count = 0;
			last_err = uac_ctx.playback.err_count;
		}

		total_len = audio_total_data_len;

		/*
		 * PHASE 4: CONTINUOUS PLAYBACK LOOP
		 **/
		while (uac_ctx.is_ready && (composite_app.quit == 0U) && (uac_ctx.playback.on != 0U)) {
			/* Reset for new loop */
			offset = 0;
			playback_loop_count++;
			uac_ctx.playback.count++;

			RTK_LOGS(TAG, RTK_LOG_DEBUG, "Play loop %d total %d\n", playback_loop_count, uac_ctx.playback.count);

			/*
			 * SEND AUDIO DATA
			 **/

			while ((offset < total_len) && uac_ctx.is_ready && (composite_app.quit == 0U) && (uac_ctx.playback.on != 0U)) {
				if ((uac_ctx.play_pause != 0U) && (composite_play_pause(&offset) != RTK_SUCCESS)) {
					goto playback_stop;
				}

				send_len = 0;
				/* Generate random transfer length for testing */
				if (TRNG_get_random_bytes(&send_len, 2) != RTK_SUCCESS) {
					send_len = 0;
				}
				send_len = send_len & 0x0FFFU;

				/* A failed or zero draw falls back to one packet, so every round moves data
				   instead of spinning without a delay */
				if (send_len == 0) {
					send_len = (frame_size != 0U) ? frame_size : 1U;
				}

				/* Clamp to remaining data */
				if (offset + send_len > total_len) {
					send_len = total_len - offset;
				}

				buffer = uac_audio_data_2ch_handle + offset;

				/* Send audio data with timeout */
				if (composite_lock(composite_playback_mutex) != RTK_SUCCESS) {
					goto playback_stop;
				}
				ret = usbh_uac_playback_queue(buffer, send_len, 10);
				composite_unlock(composite_playback_mutex);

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

			/* Periodic statistics output, sooner once err moves */
			now = usb_os_get_timestamp_ms();
			if (((now - debug_time) >= USBH_COMP_HID_UAC_DEBUG_TRACE_STEP) ||
				((uac_ctx.playback.err_count != last_err) && ((now - debug_time) >= USBH_COMP_HID_UAC_DEBUG_TRACE_ERR_STEP))) {
				debug_time = now;
				last_err = uac_ctx.playback.err_count;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Play status loop=%d err=%d\n",
						 playback_loop_count, uac_ctx.playback.err_count);
			}
		}

		/*
		 * PHASE 5: STOP PLAYBACK AND CLEANUP FOR THIS SESSION
		 **/
playback_stop:
		if (is_playing != 0) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Play stop, loops=%d\n", playback_loop_count);
			/* Best effort: on a closed gate the stack is already down and the class
			   has stopped the stream itself in the detach callback. */
			if (composite_lock(composite_playback_mutex) == RTK_SUCCESS) {
				usbh_uac_playback_stop();
				composite_unlock(composite_playback_mutex);
			}
			is_playing = 0;
			rtos_time_delay_ms(50);
		}
		if (recover != 0U) {
			recover = 0U;
			composite_uac_recover(uac_ctx.playback_start_sema, &uac_ctx.playback);
		}
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Play exit\n");

	uac_ctx.playback.task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Audio record worker thread.
  *
  *         Resident thread that lives until stopped. Each iteration:
  *           1. Blocks on `uac_ctx.record_start_sema` until a device is set up.
  *           2. Queries the IN alt-settings and selects the first one advertised.
  *           3. Opens the local playback for monitoring, when the SDK has one.
  *           4. Pulls isochronous IN data into `uac_record_buffer` until the
  *              device disappears or the demo is shutting down.
  *           5. Tears down the IN pipeline / local playback and returns to step 1.
  * @param  param: Unused.
  * @retval None
  */
static void example_usbh_composite_record_thread(void *param)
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
	u32 g_track_rate = 0U;
	u32 g_track_channel = 0U;
	u32 g_track_format = 0U;
	u8 monitoring = 0U;

	UNUSED(param);

	while (composite_app.quit == 0U) {
		/* Not again right after a device without this stream: the thread just keeps waiting */
		if (show_wait != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec wait setup\n");
		}
		show_wait = 1U;

		if (rtos_sema_take(uac_ctx.record_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}

		if (composite_app.quit != 0U) {
			break;
		}

		if (uac_ctx.is_ready == 0) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Rec not ready\n");
			continue;
		}

		if (uac_ctx.record.on == 0U) {
			/* Off after attach and after AT+USBHHIDUAC=record,0: park here until record,1 gives the sema */
			show_wait = 0U;
			continue;
		}

		if (composite_lock(composite_record_mutex) != RTK_SUCCESS) {
			continue;
		}

		if (!usbh_uac_is_record_supported()) {
			composite_unlock(composite_record_mutex);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec not support\n");
			show_wait = 0U;
			continue;
		}

		fmt_info = usbh_uac_get_formats(USBH_UAC_RECORD, &fmt_cnt);

		if ((fmt_info == NULL) || (fmt_cnt == 0)) {
			composite_unlock(composite_record_mutex);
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

		if (usbh_uac_set_format(USBH_UAC_RECORD, fmt_info[0].ch_cnt,
								fmt_info[0].bit_width, fmt_info[0].sampling_freq) != RTK_SUCCESS) {
			composite_unlock(composite_record_mutex);
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Rec set alt fail\n");
			continue;
		}

		frame_size = usbh_uac_get_frame_size(USBH_UAC_RECORD);
		/* Copy the format fields out while still holding the lock: fmt_info points
		   into the class format table, which usbh_uac_deinit() frees once the lock
		   is released. Everything below uses only the copies. */
		g_track_rate = fmt_info[0].sampling_freq;
		g_track_channel = fmt_info[0].ch_cnt;
		g_track_format = fmt_info[0].bit_width;
		fmt_info = NULL;
		/* Release before the local playback setup and the capture loop: both can run for
		   a long time, and the loop re-takes the lock per read so a teardown only
		   waits for one usbh_uac_record_dequeue(). */
		composite_unlock(composite_record_mutex);
		rtos_time_delay_ms(100);

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec init ch=%d rate=%d bits=%d\n",
				 g_track_channel, g_track_rate, g_track_format);

		/* Local monitoring output is optional. On any failure below the capture still starts: the IN alt
		   setting is already selected, and the data is read and dropped instead. */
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

		RTK_LOGS(TAG, RTK_LOG_INFO, "Rec start, frame=%d\n", frame_size);

		if (uac_ctx.is_ready != 0U) {
			if (composite_lock(composite_record_mutex) == RTK_SUCCESS) {
				usbh_uac_record_start();
				composite_unlock(composite_record_mutex);
			}
			is_recording = 1;
			record_loop_count = 0;
			total_read = 0;
			last_read = 0;
			uac_ctx.record.err_count = 0;
			last_err = 0;
		}

		while (uac_ctx.is_ready && (composite_app.quit == 0U) && (uac_ctx.record.on != 0U)) {
			read_len = USBH_COMP_HID_UAC_RECORD_BUFFER_SIZE;
			if (composite_lock(composite_record_mutex) != RTK_SUCCESS) {
				/* Stack went away: leave the capture loop, the stop/cleanup below
				   runs on this path too. */
				break;
			}
			ret = usbh_uac_record_dequeue(uac_record_buffer, read_len, 1000);
			composite_unlock(composite_record_mutex);

			if (ret < 0) {
				/* Stream stopped or device gone: end this session, set up again as for play */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Rec read err %d\n", -ret);
				recover = 1U;
				break;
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

			/* Every TRACE_STEP, or at once when the stream stops: a first empty read after data.
			 * An idle stream, e.g. a device not recording yet, keeps the long period */
			now = usb_os_get_timestamp_ms();
			if (((now - debug_time) >= USBH_COMP_HID_UAC_DEBUG_TRACE_STEP) ||
				((uac_ctx.record.err_count != last_err) && (total_read != last_read) && ((now - debug_time) >= USBH_COMP_HID_UAC_DEBUG_TRACE_ERR_STEP))) {
				debug_time = now;
				last_err = uac_ctx.record.err_count;
				last_read = total_read;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Rec status loop=%d bytes=%d empty=%d\n",
						 record_loop_count, total_read, uac_ctx.record.err_count);
			}
		}

		if (is_recording != 0) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Rec stop, loops=%d bytes=%d\n",
					 record_loop_count, total_read);
			/* Best effort: on a closed gate the stack is already down and the class
			   has stopped the stream itself in the detach callback. */
			if (composite_lock(composite_record_mutex) == RTK_SUCCESS) {
				usbh_uac_record_stop();
				composite_unlock(composite_record_mutex);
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
			composite_uac_recover(uac_ctx.record_start_sema, &uac_ctx.record);
		}
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Rec exit\n");

	uac_ctx.record.task = NULL;
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Bring up the USB host stack: core -> each class -> TRX.
  * @note   Reused by both the initial start-up and the hotplug re-init path.
  *         usbh_start() is issued only after every class driver is registered,
  *         so the Phase-1 match sees both drivers and enumeration can proceed.
  * @retval RTK_SUCCESS on success, the error code of the failed step otherwise (all partial resources rolled back)
  */
static int composite_init_stack(void)
{
	int ret;

	ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH init fail: %d\n", ret);
		return ret;
	}

	ret = usbh_hid_init(&hid_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "HID init fail: %d\n", ret);
		goto exit_usbh_init;
	}

	ret = usbh_uac_init(&uac_cfg, &uac_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC init fail: %d\n", ret);
		goto exit_hid_init;
	}

	usbh_start();

	/* Open the gate as the very last step, so no caller runs against a half built
	   stack. This helper is reused by the hotplug thread, so the re-attach path
	   re-opens it here too; teardown is cleared alongside it because a caller that
	   saw neither flag would slip through. */
	composite_stack_ready = 1U;
	composite_teardown = 0U;

	return RTK_SUCCESS;

exit_hid_init:
	usbh_hid_deinit();
exit_usbh_init:
	usbh_deinit();
	return ret;
}

/**
  * @brief  Tear down the USB host stack, in the reverse order of
  *         composite_init_stack(): TRX -> classes -> core.
  * @note   The only sequence of release calls in this example lives here.
  * @retval None
  */
static void composite_deinit_stack(void)
{
	/* Announce the teardown BEFORE contending for the locks, so a worker inside a
	   playback or capture loop gives up its round instead of re-taking a lock
	   between buffers and starving this caller out. */
	composite_teardown = 1U;

	/* All three locks, always in this order (play, record, ctrl). The workers and
	   the shell each take exactly one, never two, so a fixed order here is enough
	   to rule out a cycle. An infinite wait from task context does not fail. */
	rtos_mutex_take(composite_playback_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(composite_record_mutex, RTOS_MAX_TIMEOUT);
	rtos_mutex_take(composite_ctrl_mutex, RTOS_MAX_TIMEOUT);
	/* Close the gate under the locks: no class API call is in flight here, and any
	   later one gives up on the cleared flag. */
	composite_stack_ready = 0U;

	usbh_stop();
	usbh_uac_deinit();
	usbh_hid_deinit();
	usbh_deinit();

	rtos_mutex_give(composite_ctrl_mutex);
	rtos_mutex_give(composite_record_mutex);
	rtos_mutex_give(composite_playback_mutex);
}

/**
  * @brief  Wake the play, record and key threads so they observe quit
  * @retval None
  */
static void composite_wake_workers(void)
{
	u8 key = USBH_COMP_KEY_NONE;

	rtos_sema_give(uac_ctx.playback_start_sema);
	rtos_sema_give(uac_ctx.record_start_sema);
	/* A full queue keeps the key thread running anyway */
	rtos_queue_send(uac_ctx.key_queue, &key, 0U);
}

/**
  * @brief  Free the semaphores and the key queue, the stack locks are kept
  * @note   Only called once no worker is left and the stack is down
  * @retval None
  */
static void composite_free_resource(void)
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
	if (uac_ctx.key_queue != NULL) {
		rtos_queue_delete(uac_ctx.key_queue);
		uac_ctx.key_queue = NULL;
	}
}

#if USBH_COMP_HID_UAC_HOTPLUG
/**
  * @brief  Hot-plug worker thread, used for memory-leak / re-enumeration
  *         soak testing.
  *
  *         Sleeps on `uac_ctx.detach_sema`. On each detach event it tears
  *         down the composite class driver and the host core, drains any
  *         pending start semaphores so the play / record threads do not
  *         re-enter with stale state, then re-initializes the host stack so
  *         a freshly plugged device can be re-enumerated.
  * @param  param: Unused.
  * @retval None
  */
static void example_usbh_composite_hotplug_thread(void *param)
{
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
		/* Block until device is detached */
		if (rtos_sema_take(uac_ctx.detach_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (composite_app.quit != 0U) {
				/* Stop requested: the stack is still up, the stop tears it down */
				break;
			}
			if (composite_keep_stack != 0U) {
				/* The core resets the device and enumerates it again, or waits for a replug: the
				   stack is kept, the UAC setup callback restarts play and record */
				composite_keep_stack = 0U;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Reset, stack kept\n");
				continue;
			}
			hotplug_count++;
			RTK_LOGS(TAG, RTK_LOG_INFO, "\n========== Hotplug #%d ==========\n", hotplug_count);

			rtos_time_delay_ms(200);

			/* Cleanup USB resources */
			composite_deinit_stack();

			rtos_time_delay_ms(100);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());

			/* Clear stale semaphores */
			while (rtos_sema_take(uac_ctx.playback_start_sema, 0) == RTK_SUCCESS) {
			}
			while (rtos_sema_take(uac_ctx.record_start_sema, 0) == RTK_SUCCESS) {
			}

			if (composite_app.quit != 0U) {
				/* Stop requested: leave the stack down, the stop sees composite_stack_ready = 0.
				   The drain above may have eaten the wakeups the stop gave the workers: give them again. */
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

	uac_ctx.hotplug_task = NULL;
	if (fatal != 0U) {
		/* A re-init failed, so the stack is gone for good (composite_stack_ready stays 0) */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exit\n");
		if (usb_app_ctx_claim_stop(&composite_app) != 0U) {
			/* No stop is in flight: wake the other workers through quit, join them and free on our own */
			composite_wake_workers();
			if (usb_app_ctx_join(&composite_app, USBH_COMP_HID_UAC_WORKER_NUM - 1U) != RTK_SUCCESS) {
				/* A worker may still touch the shared objects: leak them, the app stays STOPPING */
				rtos_task_delete(NULL);
			}
			composite_free_resource();
			usb_app_ctx_end(&composite_app);
			rtos_task_delete(NULL);
		}
	}
	usb_app_ctx_leave(&composite_app);
	rtos_task_delete(NULL);
}
#endif

/**
  * @brief  Bring the demo up
  *
  *         Allocates synchronization objects, spawns the resident playback,
  *         record and key workers, brings up the USB host core and the composite
  *         HID + UAC class driver, and (optionally) starts the hot-plug
  *         worker. On any setup failure it unwinds via labelled goto cleanup
  *         steps, joining the workers already created.
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int composite_start(void)
{
	u32 workers = 0U;
	int ret;

	ret = usb_app_ctx_begin(&composite_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	uac_ctx.is_ready = 0U;

	/* Create synchronization primitives. On failure, delete only the
	   semaphores already created (handles are still NULL otherwise). */
	/* Created by the first start and never deleted, see the declarations */
	if (composite_playback_mutex == NULL) {
		ret = rtos_mutex_create(&composite_playback_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play mutex fail\n");
			goto free_sema_exit;
		}
	}
	if (composite_record_mutex == NULL) {
		ret = rtos_mutex_create(&composite_record_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record mutex fail\n");
			goto free_sema_exit;
		}
	}
	if (composite_ctrl_mutex == NULL) {
		ret = rtos_mutex_create(&composite_ctrl_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create ctrl mutex fail\n");
			goto free_sema_exit;
		}
	}

	ret = rtos_sema_create(&uac_ctx.detach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create detach sema fail\n");
		uac_ctx.detach_sema = NULL;
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uac_ctx.playback_start_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play sema fail\n");
		uac_ctx.playback_start_sema = NULL;
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uac_ctx.record_start_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record sema fail\n");
		uac_ctx.record_start_sema = NULL;
		goto free_sema_exit;
	}

	ret = rtos_queue_create(&uac_ctx.key_queue, USBH_COMP_HID_UAC_KEY_QUEUE_DEPTH, sizeof(u8));
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create key queue fail\n");
		uac_ctx.key_queue = NULL;
		goto free_sema_exit;
	}

	/* Create resident playback thread */
	ret = rtos_task_create(&uac_ctx.playback.task, "usbh_composite_uac_play_thread",
						   example_usbh_composite_playback_thread, NULL,
						   USBH_COMP_HID_UAC_PLAYBACK_THREAD_STACK_SIZE, USBH_COMP_HID_UAC_PLAYBACK_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create play thread fail\n");
		uac_ctx.playback.task = NULL;
		goto free_sema_exit;
	}
	workers++;

	/* Create resident record thread */
	ret = rtos_task_create(&uac_ctx.record.task, "usbh_composite_uac_record_thread",
						   example_usbh_composite_record_thread, NULL,
						   USBH_COMP_HID_UAC_RECORD_THREAD_STACK_SIZE, USBH_COMP_HID_UAC_RECORD_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create record thread fail\n");
		uac_ctx.record.task = NULL;
		goto stop_workers_exit;
	}
	workers++;

	/* Create resident HID key action thread */
	ret = rtos_task_create(&uac_ctx.key_task, "usbh_composite_key_thread",
						   example_usbh_composite_key_thread, NULL,
						   USBH_COMP_HID_UAC_KEY_THREAD_STACK_SIZE, USBH_COMP_HID_UAC_KEY_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create key thread fail\n");
		uac_ctx.key_task = NULL;
		goto stop_workers_exit;
	}
	workers++;

#if USBH_COMP_HID_UAC_GPIO_POWER_CTRL
	gpio_init();
#endif

	/* Initialize USB host stack */
	ret = composite_init_stack();
	if (ret != RTK_SUCCESS) {
		goto stop_workers_exit;
	}

	/* Create hot-plug monitor thread. Created last: it owns the stack once running, so nothing after it can fail */
#if USBH_COMP_HID_UAC_HOTPLUG
	ret = rtos_task_create(&uac_ctx.hotplug_task, "usbh_composite_hotplug_thread",
						   example_usbh_composite_hotplug_thread, NULL,
						   USBH_COMP_HID_UAC_HOTPLUG_THREAD_STACK_SIZE, USBH_COMP_HID_UAC_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create hotplug thread fail\n");
		uac_ctx.hotplug_task = NULL;
		goto deinit_stack_exit;
	}
#endif

	return RTK_SUCCESS;

#if USBH_COMP_HID_UAC_HOTPLUG
deinit_stack_exit:
	composite_deinit_stack();
#endif

stop_workers_exit:
	/* Keep the workers off a stack that is going away for good, whichever path got
	   here, then wake and join them before their objects are freed */
	composite_app.quit = 1U;
	composite_wake_workers();
	if (usb_app_ctx_join(&composite_app, workers) != RTK_SUCCESS) {
		/* A worker may still run: keep everything, the app stays not idle */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Join workers timeout\n");
		composite_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}

free_sema_exit:
	composite_free_resource();
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH HID+UAC comp demo aborted\n");
	usb_app_ctx_end(&composite_app);

	return ret;
}

/**
  * @brief  Standalone entry thread: brings the demo up and leaves
  * @param  param: Unused.
  * @retval None
  */
static void example_usbh_composite_init_thread(void *param)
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

/**
  * @brief  Compute the expected raw dB value the driver would have written for a
  *         given percent, given the channel's own min/max range. Mirrors the
  *         logic in usbh_uac_volume_to_db() so each verified channel
  *         is compared against its own quantisation range.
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
  *         bitmap has USB_UAC1_CONTROL_MUTE set, querying each, and
  *         reporting OK / FAIL per channel plus a summary line. A mismatch
  *         is always an ERROR - mute has no quantisation, so the device
  *         must report exactly what was written.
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

	/* Let the device settle before reading back. Outside the lock, so a teardown is not held
	   up by it; the lock then re-checks the stack, and the reads are excluded from a teardown
	   like the set is. */
	rtos_time_delay_ms(USBH_COMP_HID_UAC_VERIFY_SETTLE_MS);

	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return;
	}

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
  *         bitmap has USB_UAC1_CONTROL_VOLUME set, querying each, and
  *         reporting OK / WARN per channel plus a summary line. Each
  *         channel is compared against its own min/max range because the
  *         driver re-computes the dB target per channel. A mismatch is
  *         WARN rather than ERROR since devices commonly quantise to a
  *         coarser step than what the host requested.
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

	/* Same settle and locking as composite_verify_mute() */
	rtos_time_delay_ms(USBH_COMP_HID_UAC_VERIFY_SETTLE_MS);

	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return;
	}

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
  * @brief  Change the volume of one stream.
  * @note   Shell or key thread: excluded from a concurrent teardown like the workers
  *         are, and from each other. The channel volume is read and written under the lock.
  * @param  mode:   USBH_COMP_VOL_UP / USBH_COMP_VOL_DOWN step by USBH_UAC_VOL_STEP,
  *               USBH_COMP_VOL_SET sets val.
  * @param  val:    New volume for USBH_COMP_VOL_SET, 0..100, ignored otherwise.
  * @param  stream: USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  vol:    New volume, written on success.
  * @retval RTK_SUCCESS on success, -RTK_ERR_IO when the stack is gone or the device refused it.
  */
static int composite_vol_change(u8 mode, u8 val, u8 stream, u8 *vol)
{
	uac_chan_ctx_t *chan = (stream == USBH_UAC_RECORD) ? &uac_ctx.record : &uac_ctx.playback;
	int ret;
	u8 cur_vol;

	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	/* A step starts from the volume the device holds, not from one assumed at attach: a device keeps its own
	   volume, e.g. 0 dB, and stepping from an assumed 50% would drop it at once. The last value the device
	   accepted when it can not be read */
	if (mode != USBH_COMP_VOL_SET) {
		ret = usbh_uac_get_volume_percent(stream, &cur_vol);
		if (ret == RTK_SUCCESS) {
			chan->cur_volume = cur_vol;
		}
	}
	cur_vol = chan->cur_volume;
	if (mode == USBH_COMP_VOL_UP) {
		cur_vol = (cur_vol > (100U - USBH_UAC_VOL_STEP)) ? 100U : (u8)(cur_vol + USBH_UAC_VOL_STEP);
	} else if (mode == USBH_COMP_VOL_DOWN) {
		cur_vol = (cur_vol < USBH_UAC_VOL_STEP) ? 0U : (u8)(cur_vol - USBH_UAC_VOL_STEP);
	} else {
		cur_vol = val;
	}
	ret = usbh_uac_set_volume(stream, cur_vol);
	if (ret == RTK_SUCCESS) {
		chan->cur_volume = cur_vol;
	}
	composite_unlock(composite_ctrl_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Vol fail %d\n", ret);
		return -RTK_ERR_IO;
	}

	*vol = cur_vol;
	return RTK_SUCCESS;
}

/**
  * @brief  Have the host core power-cycle the attached USB device through VBUS,
  *         the recovery it falls back on for a device no longer answering a port
  *         reset. The device drops off the bus and is enumerated again; the stack
  *         is kept, see composite_keep_stack.
  *         Only available when USBH_COMP_HID_UAC_GPIO_POWER_CTRL is enabled.
  * @retval RTK_SUCCESS if the power cycle was scheduled, an error otherwise
  */
static int composite_hotplug_test(void)
{
#if USBH_COMP_HID_UAC_GPIO_POWER_CTRL
	int ret;

	/* Under the ctrl lock, so a hotplug teardown can not deinit the core under this call */
	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	ret = usbh_dev_power_cycle();
	composite_unlock(composite_ctrl_mutex);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug fail %d\n", ret);
		return -RTK_ERR_IO;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Hotplug start\n");

	return RTK_SUCCESS;
#else
	RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");

	return -RTK_ERR_BADARG;
#endif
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
static void composite_hid_cmd_usage(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBHHIDUAC=<cmd>[,<args>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  play,<0|1|on|off>         Playback switch, on after attach\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  record,<0|1|on|off>       Record switch, off after attach\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  vol,<0..100|up|down>[,<play|record>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "                            Volume in percent, or step it by %u from the device volume\n", USBH_UAC_VOL_STEP);
	RTK_LOGS(TAG, RTK_LOG_INFO, "  mute[,<0|1|on|off>][,<play|record>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "                            Mute, toggle it when no value is given\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  status                    Print the state\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  hotplug                   Power-cycle the device via VBUS, needs GPIO power control\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  help                      Print this help\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play/record: a switch as the first token, the stream (default play) as the last one of vol/mute\n");
}

/**
  * @brief  AT+USBHHIDUAC=play|record,<0|1|on|off>: switch one stream
  * @note   The worker of the stream sees the flag between two buffers: off ends its session and stops the
  *         stream, on gives its start sema. Under the ctrl lock, so a teardown can not free the sema meanwhile.
  *         Not under the stream lock: the worker, of a higher priority, takes that one again right after each
  *         buffer, so a waiting shell would never get it.
  * @param  chan: Stream state
  * @param  sema: The start sema of the stream worker
  * @param  arg: Switch argument, NULL when missing
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_cmd_switch(uac_chan_ctx_t *chan, rtos_sema_t sema, const u8 *arg)
{
	u8 is_playback = (chan == &uac_ctx.playback) ? 1U : 0U;
	u8 supported;
	u8 val;

	if (composite_parse_bool(arg, &val) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHHIDUAC=%s,<0|1|on|off>\n", (is_playback != 0U) ? "play" : "record");
		return -RTK_ERR_BADARG;
	}

	if (composite_lock(composite_ctrl_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}
	supported = (is_playback != 0U) ? (u8)usbh_uac_is_playback_supported() : (u8)usbh_uac_is_record_supported();
	if (supported == 0U) {
		composite_unlock(composite_ctrl_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}
	chan->on = val;
	if (val != 0U) {
		/* Also restarts a session that ended on an error. A spare wakeup is harmless: the worker
		   re-checks is_ready and the switch after every take */
		rtos_sema_give(sema);
	}
	composite_unlock(composite_ctrl_mutex);

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s %s\n", (is_playback != 0U) ? "Play" : "Record", (val != 0U) ? "on" : "off");
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHHIDUAC=vol,<0..100|up|down>[,<play|record>]: set the volume and read it back
  * @param  argc: Token count, the subcommand included
  * @param  argv: Tokens
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_cmd_vol(u16 argc, u8 *argv[])
{
	u32 val = 0U;
	u8 stream = USBH_UAC_PLAYBACK;
	u8 mode = USBH_COMP_VOL_SET;
	u8 vol = 0U;
	int ret = RTK_SUCCESS;

	if ((argc < 2U) || (argc > 3U) || ((argc == 3U) && (composite_parse_stream(argv[2], &stream) != RTK_SUCCESS))) {
		ret = -RTK_ERR_BADARG;
	} else if (_stricmp((const char *)argv[1], "up") == 0) {
		mode = USBH_COMP_VOL_UP;
	} else if (_stricmp((const char *)argv[1], "down") == 0) {
		mode = USBH_COMP_VOL_DOWN;
	} else {
		ret = composite_parse_u32(argv[1], 100U, &val);
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHHIDUAC=vol,<0..100|up|down>[,<play|record>]\n");
		return -RTK_ERR_BADARG;
	}
	if (!((stream == USBH_UAC_PLAYBACK) ? usbh_uac_is_playback_supported() : usbh_uac_is_record_supported())) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}

	ret = composite_vol_change(mode, (u8)val, stream, &vol);
	if (ret != RTK_SUCCESS) {
		return ret;
	}
	composite_verify_volume(stream, vol);
	RTK_LOGS(TAG, RTK_LOG_INFO, "%s vol %d\n", (stream == USBH_UAC_RECORD) ? "Record" : "Play", vol);
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHHIDUAC=mute[,<0|1|on|off>][,<play|record>]: set or toggle the mute and read it back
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
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHHIDUAC=mute[,<0|1|on|off>][,<play|record>]\n");
		return -RTK_ERR_BADARG;
	}
	if (!((stream == USBH_UAC_PLAYBACK) ? usbh_uac_is_playback_supported() : usbh_uac_is_record_supported())) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
		return -RTK_ERR_BADARG;
	}
	chan = (stream == USBH_UAC_RECORD) ? &uac_ctx.record : &uac_ctx.playback;

	/* Under the lock the Mute key takes too, so the two can not toggle from a state the other one changes */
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
  * @brief  AT+USBHHIDUAC=status: print the state, also without a device
  * @note   The volume and mute are read from an attached device, a device keeps its own across an attach
  * @retval RTK_SUCCESS
  */
static int composite_cmd_status(void)
{
	if ((uac_ctx.is_ready != 0U) && (composite_lock(composite_ctrl_mutex) == RTK_SUCCESS)) {
		composite_sync_ctrl(&uac_ctx.playback, USBH_UAC_PLAYBACK);
		composite_sync_ctrl(&uac_ctx.record, USBH_UAC_RECORD);
		composite_unlock(composite_ctrl_mutex);
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "attached: %s\n", (uac_ctx.is_ready != 0U) ? "yes" : "no");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play: %s\n", (uac_ctx.playback.on != 0U) ? ((uac_ctx.play_pause != 0U) ? "paused" : "on") : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "record: %s\n", (uac_ctx.record.on != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play mute: %s\n", (uac_ctx.playback.mute != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "play vol: %d\n", uac_ctx.playback.cur_volume);
	RTK_LOGS(TAG, RTK_LOG_INFO, "record mute: %s\n", (uac_ctx.record.mute != 0U) ? "on" : "off");
	RTK_LOGS(TAG, RTK_LOG_INFO, "record vol: %d\n", uac_ctx.record.cur_volume);
	return RTK_SUCCESS;
}

/**
  * @brief  AT+USBHHIDUAC dispatcher
  * @param  argc: Token count
  * @param  argv: Tokens, argv[0] is the subcommand
  * @retval RTK_SUCCESS or a negative error
  */
static int composite_hid_cmd(u16 argc, u8 *argv[])
{
	const char *cmd = (argc != 0U) ? (const char *)argv[0] : NULL;

	if (cmd == NULL) {
		composite_hid_cmd_usage();
		return -RTK_ERR_BADARG;
	}
	if ((_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		composite_hid_cmd_usage();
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
	if (_stricmp(cmd, "hotplug") == 0) {
		if (argc != 1U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHHIDUAC=hotplug\n");
			return -RTK_ERR_BADARG;
		}
		return composite_hotplug_test();
	}
	if ((_stricmp(cmd, "play") != 0) && (_stricmp(cmd, "record") != 0) && (_stricmp(cmd, "vol") != 0) && (_stricmp(cmd, "mute") != 0)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBHHIDUAC=help\n", cmd);
		return -RTK_ERR_BADARG;
	}
	if (uac_ctx.is_ready == 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No device\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "play") == 0) {
		return composite_cmd_switch(&uac_ctx.playback, uac_ctx.playback_start_sema, (argc == 2U) ? argv[1] : NULL);
	}
	if (_stricmp(cmd, "record") == 0) {
		return composite_cmd_switch(&uac_ctx.record, uac_ctx.record_start_sema, (argc == 2U) ? argv[1] : NULL);
	}
	if (_stricmp(cmd, "vol") == 0) {
		return composite_cmd_vol(argc, argv);
	}
	return composite_cmd_mute(argc, argv);
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void composite_hid_atcmd(u16 argc, char **argv)
{
	int ret = composite_hid_cmd((argc != 0U) ? (argc - 1U) : 0U, (u8 **)&argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the composite HID + UAC host, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_composite_hid_uac_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH HID+UAC comp demo start\n");

	return composite_start();
}

/**
  * @brief  Stop the composite HID + UAC host and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbh_composite_hid_uac_stop(void)
{
	if (usb_app_ctx_claim_stop(&composite_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&composite_app);
	}

	/* Play/record parked on their start sema or failing fast on the closed gate, key thread
	   parked on its queue, hotplug thread parked on detach or inside a rebuild that checks quit */
	composite_wake_workers();
#if USBH_COMP_HID_UAC_HOTPLUG
	rtos_sema_give(uac_ctx.detach_sema);
#endif
	if (usb_app_ctx_join(&composite_app, USBH_COMP_HID_UAC_WORKER_NUM) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone. The stack is down already if the hotplug thread left mid-rebuild. */
	if (composite_stack_ready != 0U) {
		composite_deinit_stack();
	}
	composite_free_resource();
	usb_app_ctx_end(&composite_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH HID+UAC comp demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Entry point for the USB host composite HID + UAC demo.
  *
  *         Spawns the bootstrap thread that brings up the host stack and the
  *         worker threads. Safe to call once during application startup.
  * @retval None
  */
void example_usbh_composite_hid_uac(void)
{
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH HID+UAC comp demo start\n");

	ret = rtos_task_create(&task, "usbh_composite_init_thread",
						   example_usbh_composite_init_thread, NULL,
						   USBH_COMP_HID_UAC_INIT_THREAD_STACK_SIZE, USBH_COMP_HID_UAC_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH HID+UAC comp thread fail\n");
	}

}
