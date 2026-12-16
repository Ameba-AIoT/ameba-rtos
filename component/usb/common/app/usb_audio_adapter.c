/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * PLATFORM FILE: the AudioTrack/AudioRecord implementation of the Ameba SDK. nuwa has its own file of this name on
 * the Zephyr I2S and codec drivers, usb_audio_adapter.h is shared. See PLATFORM_FILES.rst of nuwa.
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "ameba_soc.h"
#include "usb_audio_adapter.h"

#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
#include "audio/audio_record.h"
#include "audio/audio_service.h"
#include "audio/audio_track.h"
#include "common/audio_errnos.h"
#endif

/* Private defines -----------------------------------------------------------*/

/* Track buffer when the driver reports no minimum */
#define USB_AUDIO_PLAY_DEFAULT_BUFFER_MS       100U

/* Private types -------------------------------------------------------------*/

#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
typedef struct {
	/* Kept once created: the mixer can not destroy a track whose init failed, so a failed open or a buffer size
	   query leaves it for the next open */
	struct AudioTrack *track;
	u32 frame_bytes;
	u32 written_frames;    /* Frames written since the start, wraps like the mixer position */
	u32 last_queued;       /* Previous raw level, for the two sample average */
	u8 is_open;
	u8 is_started;
} usb_audio_playback_ctx_t;

typedef struct {
	struct AudioRecord *record;
	u8 is_started;
} usb_audio_record_ctx_t;
#endif

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
static const char *const TAG = "USBA";

static usb_audio_playback_ctx_t usb_audio_playback_ctx;
static usb_audio_record_ctx_t usb_audio_record_ctx;
#endif

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
/**
  * @brief  Audio driver format of a stream format
  * @param  format: usb_audio_format_t
  * @param  bytes: Bytes per sample, 0 for a format not supported
  * @retval AUDIO_FORMAT_PCM_*, AUDIO_FORMAT_INVALID for a format not supported
  */
static u32 usb_audio_get_driver_format(u8 format, u32 *bytes)
{
	u32 fmt = AUDIO_FORMAT_INVALID;

	*bytes = 0U;
	switch (format) {
	case USB_AUDIO_FORMAT_PCM_16:
		fmt = AUDIO_FORMAT_PCM_16_BIT;
		*bytes = 2U;
		break;
	case USB_AUDIO_FORMAT_PCM_24:
		fmt = AUDIO_FORMAT_PCM_24_BIT;
		*bytes = 3U;
		break;
	case USB_AUDIO_FORMAT_PCM_32:
		fmt = AUDIO_FORMAT_PCM_32_BIT;
		*bytes = 4U;
		break;
	default:
		break;
	}

	return fmt;
}

/**
  * @brief  The track of the playback stream, created on the first use
  * @retval Track, NULL when out of memory
  */
static struct AudioTrack *usb_audio_playback_get_track(void)
{
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;

	if (ctx->track == NULL) {
		/* The mixer needs its service before any track, the passthrough version does nothing */
		AudioService_Init();
		ctx->track = AudioTrack_Create();
	}

	return ctx->track;
}
#endif

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Bytes the driver needs buffered at least for a stream, see the header
  * @param  sample_rate: Frames per second
  * @param  channels: Channel count
  * @param  format: usb_audio_format_t
  * @retval Bytes, 0 for a stream the driver does not support
  */
u32 usb_audio_playback_get_min_buffer_bytes(u32 sample_rate, u8 channels, u8 format)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	struct AudioTrack *track;
	u32 bytes;
	u32 fmt = usb_audio_get_driver_format(format, &bytes);

	if ((fmt == AUDIO_FORMAT_INVALID) || (channels == 0U) || (sample_rate == 0U)) {
		return 0U;
	}

	/* The mixer answers through a track only */
	track = usb_audio_playback_get_track();
	if (track == NULL) {
		return 0U;
	}

	return (u32)AudioTrack_GetMinBufferBytes(track, AUDIO_CATEGORY_MEDIA, sample_rate, fmt, channels);
#else
	UNUSED(sample_rate);
	UNUSED(channels);
	UNUSED(format);
	return 0U;
#endif
}

/**
  * @brief  Configure the playback stream, see the header
  * @param  config: Stream configuration
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY while a stream is open, -RTK_ERR_BADARG for a stream not supported
  */
int usb_audio_playback_open(const usb_audio_playback_config_t *config)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;
	AudioTrackConfig track_config;
	struct AudioTrack *track;
	u32 buffer_bytes;
	u32 bytes;
	u32 fmt;

	if (ctx->is_open != 0U) {
		return -RTK_ERR_BUSY;
	}
	if (config == NULL) {
		return -RTK_ERR_BADARG;
	}
	fmt = usb_audio_get_driver_format(config->format, &bytes);
	if ((fmt == AUDIO_FORMAT_INVALID) || (config->channels == 0U) || (config->sample_rate == 0U)) {
		return -RTK_ERR_BADARG;
	}

	track = usb_audio_playback_get_track();
	if (track == NULL) {
		return -RTK_ERR_NOMEM;
	}

	ctx->frame_bytes = (u32)config->channels * bytes;
	buffer_bytes = config->buffer_bytes;
	if (buffer_bytes == 0U) {
		buffer_bytes = (u32)AudioTrack_GetMinBufferBytes(track, AUDIO_CATEGORY_MEDIA, config->sample_rate, fmt, config->channels);
	}
	if (buffer_bytes == 0U) {
		buffer_bytes = config->sample_rate / 1000U * ctx->frame_bytes * USB_AUDIO_PLAY_DEFAULT_BUFFER_MS;
	}

	track_config.category_type = AUDIO_CATEGORY_MEDIA;
	track_config.sample_rate = config->sample_rate;
	track_config.format = fmt;
	track_config.channel_count = config->channels;
	track_config.buffer_bytes = buffer_bytes;
	if (AudioTrack_Init(track, &track_config, AUDIO_OUTPUT_FLAG_NONE) != AUDIO_OK) {
		/* The track stays for the next open, refer to usb_audio_playback_ctx_t */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Track init fail\n");
		return -RTK_ERR_BADARG;
	}

	/* The mixer holds silence until the threshold is queued, the passthrough version ignores it */
	AudioTrack_SetStartThresholdBytes(track, (int32_t)((config->start_threshold_bytes != 0U) ? config->start_threshold_bytes : buffer_bytes));
	ctx->is_open = 1U;
	ctx->is_started = 0U;

	return RTK_SUCCESS;
#else
	UNUSED(config);
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Stop the playback stream and release it, see the header
  * @retval None
  */
void usb_audio_playback_close(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;

	if (ctx->is_open == 0U) {
		return;
	}

	usb_audio_playback_stop();
	AudioTrack_Destroy(ctx->track);
	ctx->track = NULL;
	ctx->is_open = 0U;
#endif
}

/**
  * @brief  Arm the playback stream, see the header
  * @retval RTK_SUCCESS, or a negative error code
  */
int usb_audio_playback_start(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;

	if (ctx->is_open == 0U) {
		return -RTK_ERR_BADARG;
	}
	if (ctx->is_started != 0U) {
		return RTK_SUCCESS;
	}
	if (AudioTrack_Start(ctx->track) != AUDIO_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Track start fail\n");
		return -RTK_ERR_IO;
	}

	ctx->written_frames = 0U;
	ctx->last_queued = 0U;
	ctx->is_started = 1U;

	return RTK_SUCCESS;
#else
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Stop playing and drop the audio queued, see the header
  * @retval None
  */
void usb_audio_playback_stop(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;

	if (ctx->is_started == 0U) {
		return;
	}

	/* Pause and Flush drop the queue of the mixer, Stop then returns at once; the passthrough version only stops */
	AudioTrack_Pause(ctx->track);
	AudioTrack_Flush(ctx->track);
	AudioTrack_Stop(ctx->track);
	ctx->is_started = 0U;
#endif
}

/**
  * @brief  Queue PCM to be played, see the header
  * @param  buf: PCM, whole frames
  * @param  len: Bytes
  * @param  block: true to wait for room
  * @retval Bytes taken, or a negative error code
  */
int usb_audio_playback_queue(const void *buf, u32 len, bool block)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;
	int32_t ret;

	if ((ctx->is_started == 0U) || (buf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	ret = AudioTrack_Write(ctx->track, buf, len, block);
	if (ret > 0) {
		ctx->written_frames += (u32)ret / ctx->frame_bytes;
	}

	return (int)ret;
#else
	UNUSED(buf);
	UNUSED(len);
	UNUSED(block);
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Tell whether the playback stream has a software volume, see the header
  * @retval true on the mixer framework
  */
bool usb_audio_playback_has_volume(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_MIXER) && CONFIG_AUDIO_MIXER
	return true;
#else
	/* The passthrough version accepts the volume and ignores it */
	return false;
#endif
}

/**
  * @brief  Software volume of the playback stream, see the header
  * @param  left: Gain of the left channel, 0.0 to 1.0
  * @param  right: Gain of the right channel, 0.0 to 1.0
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG without a software volume (not supported) or while no stream is open,
  *         -RTK_ERR_IO when the driver refused it
  */
int usb_audio_playback_set_volume(float left, float right)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_MIXER) && CONFIG_AUDIO_MIXER
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;

	if (ctx->is_open == 0U) {
		return -RTK_ERR_BADARG;
	}

	return (AudioTrack_SetVolume(ctx->track, left, right) == AUDIO_OK) ? RTK_SUCCESS : -RTK_ERR_IO;
#else
	/* Not supported: the passthrough version accepts the volume and ignores it. -RTK_ERR_BADARG stands for it,
	   rtk_status.h has no code of its own, see the header */
	UNUSED(left);
	UNUSED(right);
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Frames played since the start, see the header
  * @param  frames: Frames played
  * @retval RTK_SUCCESS, or a negative error code
  */
int usb_audio_playback_get_position(u64 *frames)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;
	uint64_t pos = 0U;

	if ((ctx->is_started == 0U) || (frames == NULL)) {
		return -RTK_ERR_BADARG;
	}
	if (AudioTrack_GetPosition(ctx->track, &pos) != AUDIO_OK) {
		return -RTK_ERR_IO;
	}
	*frames = pos;

	return RTK_SUCCESS;
#else
	UNUSED(frames);
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Frames written but not played yet, see the header
  * @param  frames: Frames queued
  * @retval RTK_SUCCESS, or a negative error code
  */
int usb_audio_playback_get_queued_frames(u32 *frames)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_playback_ctx_t *ctx = &usb_audio_playback_ctx;
	u64 pos;
	u32 queued;
	int ret;

	if (frames == NULL) {
		return -RTK_ERR_BADARG;
	}
	ret = usb_audio_playback_get_position(&pos);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* Both counters wrap at 32 bits, the difference stays right */
	queued = ctx->written_frames - (u32)pos;
	*frames = (queued + ctx->last_queued) / 2U;
	ctx->last_queued = queued;

	return RTK_SUCCESS;
#else
	UNUSED(frames);
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Configure the record stream, see the header
  * @param  config: Stream configuration
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY while a stream is open, -RTK_ERR_BADARG for a stream not supported
  */
int usb_audio_record_open(const usb_audio_record_config_t *config)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_record_ctx_t *ctx = &usb_audio_record_ctx;
	AudioRecordConfig record_config;
	struct AudioRecord *record;
	u32 bytes;
	u32 fmt;

	if (ctx->record != NULL) {
		return -RTK_ERR_BUSY;
	}
	if (config == NULL) {
		return -RTK_ERR_BADARG;
	}
	fmt = usb_audio_get_driver_format(config->format, &bytes);
	if ((fmt == AUDIO_FORMAT_INVALID) || (config->channels == 0U) || (config->sample_rate == 0U)) {
		return -RTK_ERR_BADARG;
	}

	record = AudioRecord_Create();
	if (record == NULL) {
		return -RTK_ERR_NOMEM;
	}

	record_config.sample_rate = config->sample_rate;
	record_config.channel_count = config->channels;
	record_config.format = fmt;
	record_config.device = DEVICE_IN_MIC;
	record_config.buffer_bytes = config->buffer_bytes;
	if (AudioRecord_Init(record, &record_config, AUDIO_INPUT_FLAG_NONE) != AUDIO_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Record init fail\n");
		AudioRecord_Destroy(record);
		return -RTK_ERR_BADARG;
	}

	ctx->record = record;
	ctx->is_started = 0U;

	return RTK_SUCCESS;
#else
	UNUSED(config);
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Stop the capture and release the record stream, see the header
  * @retval None
  */
void usb_audio_record_close(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_record_ctx_t *ctx = &usb_audio_record_ctx;

	if (ctx->record == NULL) {
		return;
	}

	usb_audio_record_stop();
	AudioRecord_Destroy(ctx->record);
	ctx->record = NULL;
#endif
}

/**
  * @brief  Start the capture, see the header
  * @retval RTK_SUCCESS, or a negative error code
  */
int usb_audio_record_start(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_record_ctx_t *ctx = &usb_audio_record_ctx;

	if (ctx->record == NULL) {
		return -RTK_ERR_BADARG;
	}
	if (ctx->is_started != 0U) {
		return RTK_SUCCESS;
	}
	if (AudioRecord_Start(ctx->record) != AUDIO_OK) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Record start fail\n");
		return -RTK_ERR_IO;
	}
	ctx->is_started = 1U;

	return RTK_SUCCESS;
#else
	return -RTK_ERR_BADARG;
#endif
}

/**
  * @brief  Stop the capture, see the header
  * @retval None
  */
void usb_audio_record_stop(void)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_record_ctx_t *ctx = &usb_audio_record_ctx;

	if (ctx->is_started == 0U) {
		return;
	}

	AudioRecord_Stop(ctx->record);
	ctx->is_started = 0U;
#endif
}

/**
  * @brief  Take captured PCM, see the header
  * @param  buf: PCM
  * @param  len: Bytes, whole frames
  * @param  block: true to wait for the audio
  * @retval Bytes taken, or a negative error code
  */
int usb_audio_record_dequeue(void *buf, u32 len, bool block)
{
#if defined(CONFIG_SUPPORT_AUDIO_FOR_USB) && defined(CONFIG_AUDIO_FWK)
	usb_audio_record_ctx_t *ctx = &usb_audio_record_ctx;

	if ((ctx->is_started == 0U) || (buf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	return (int)AudioRecord_Read(ctx->record, buf, len, block);
#else
	UNUSED(buf);
	UNUSED(len);
	UNUSED(block);
	return -RTK_ERR_BADARG;
#endif
}
