/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_AUDIO_ADAPTER_H
#define USB_AUDIO_ADAPTER_H

/* Includes ------------------------------------------------------------------*/

#include "basic_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file   usb_audio_adapter.h
 * @brief  Local audio of the USB Audio applications
 *
 * The header is common to the SDKs, usb_audio_adapter.c puts it on the audio driver of each.
 *
 * Play: one stream of PCM played to the local speaker, e.g. what a USB host plays to a UAC device, or what a UAC
 * microphone records for a USB host. usb_audio_playback_open() configures the stream, usb_audio_playback_start() arms it
 * and the stream starts playing once start_threshold_bytes of usb_audio_playback_queue() are queued.
 *
 * Record: one stream of PCM captured from the local microphone, e.g. what a UAC device sends to the USB host.
 * usb_audio_record_open() configures the stream, usb_audio_record_start() starts the capture.
 *
 * One stream per direction, each driven by one task. Without an audio driver every open fails, so the application
 * runs on and only drops or makes up the audio.
 *
 * Errors: RTK_SUCCESS on success, a negative code of the SDK otherwise. Compare a result with RTK_SUCCESS only, the
 * codes differ between the SDKs. On the Ameba SDK -RTK_ERR_BADARG also stands for "not supported", rtk_status.h
 * having no code of its own for it: a stream the driver does not support, no audio driver, or no software volume.
 * Ask usb_audio_playback_has_volume() for the volume instead of telling the cases apart by the code.
 */

/** @addtogroup USB_Common_API USB Common API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Common_Types USB Common Types
 *  @{
 */

/** @defgroup USB_Common_Audio_Types USB Audio Adapter Types
 *  @brief Sample format and stream configurations of the playback and record streams.
 *  @{
 */

/**
 * @brief PCM sample format of a stream.
 */
typedef enum {
	USB_AUDIO_FORMAT_PCM_16 = 0, /**< 16-bit, 2 bytes per sample */
	USB_AUDIO_FORMAT_PCM_24,     /**< 24-bit, 3 bytes per sample */
	USB_AUDIO_FORMAT_PCM_32,     /**< 32-bit, 4 bytes per sample */
} usb_audio_format_t;

/**
 * @brief Stream configuration of usb_audio_playback_open().
 */
typedef struct {
	u32 sample_rate;           /**< Frames per second */
	u8 channels;               /**< Channel count */
	u8 format;                 /**< usb_audio_format_t */
	u32 buffer_bytes;          /**< Audio buffered before the driver, 0 for the minimum, see usb_audio_playback_get_min_buffer_bytes() */
	u32 start_threshold_bytes; /**< Bytes queued before the stream starts playing, 0 for a full buffer */
} usb_audio_playback_config_t;

/**
 * @brief Stream configuration of usb_audio_record_open().
 */
typedef struct {
	u32 sample_rate;           /**< Frames per second */
	u8 channels;               /**< Channel count */
	u8 format;                 /**< usb_audio_format_t */
	u32 buffer_bytes;          /**< Bytes the driver captures per period, 0 for the driver default */
} usb_audio_record_config_t;

/** @} End of USB_Common_Audio_Types group */
/** @} End of USB_Common_Types group */

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Common_Functions USB Common Functions
 *  @{
 */

/** @defgroup USB_Common_Audio_Functions USB Audio Adapter Functions
 *  @brief Playback stream to the local speaker and record stream from the local microphone.
 *  @{
 */

/**
 * @brief  Bytes the driver needs buffered at least for a stream, a starting point of buffer_bytes.
 * @note   Task context.
 * @param  sample_rate: Frames per second.
 * @param  channels: Channel count.
 * @param  format: usb_audio_format_t.
 * @return Bytes, 0 for a stream the driver does not support.
 */
u32 usb_audio_playback_get_min_buffer_bytes(u32 sample_rate, u8 channels, u8 format);

/**
 * @brief  Configure the playback stream, one stream at a time.
 * @note   Task context.
 * @param  config: Stream configuration.
 * @return RTK_SUCCESS, or a negative error code: -RTK_ERR_BUSY while a stream is open, -RTK_ERR_BADARG for an
 *         invalid configuration, a stream the driver does not support or without an audio driver, -RTK_ERR_NOMEM
 *         when out of memory.
 */
int usb_audio_playback_open(const usb_audio_playback_config_t *config);

/**
 * @brief  Stop the playback stream and release it, nothing while no stream is open.
 * @note   Task context.
 * @return None
 */
void usb_audio_playback_close(void);

/**
 * @brief  Arm the playback stream: it starts playing once start_threshold_bytes are written.
 * @note   Task context.
 * @return RTK_SUCCESS, or a negative error code.
 */
int usb_audio_playback_start(void);

/**
 * @brief  Stop playing and drop the audio queued, the stream stays open: usb_audio_playback_start() again.
 * @note   Task context.
 * @return None
 */
void usb_audio_playback_stop(void);

/**
 * @brief  Queue PCM of the stream format to be played.
 * @note   Task context.
 * @param  buf: PCM, whole frames.
 * @param  len: Bytes.
 * @param  block: true to wait for room, false to take what fits.
 * @return Bytes taken, or a negative error code.
 */
int usb_audio_playback_queue(const void *buf, u32 len, bool block);

/**
 * @brief  Tell whether the playback stream has a software volume.
 * @return true when usb_audio_playback_set_volume() takes effect, false when the application scales the PCM itself.
 */
bool usb_audio_playback_has_volume(void);

/**
 * @brief  Software volume of the playback stream, see usb_audio_playback_has_volume().
 * @note   Task context. Without a software volume, e.g. on the passthrough audio framework, the call is refused:
 *         check usb_audio_playback_has_volume() first, and scale the PCM in the application when it is false.
 * @param  left: Gain of the left channel, 0.0 to 1.0.
 * @param  right: Gain of the right channel, 0.0 to 1.0.
 * @return RTK_SUCCESS, or a negative error code: -RTK_ERR_BADARG without a software volume (not supported, the
 *         arguments are not checked then) or while no stream is open, -RTK_ERR_IO when the driver refused it.
 */
int usb_audio_playback_set_volume(float left, float right);

/**
 * @brief  Frames played since the playback stream started.
 * @note   Task context.
 * @param  frames: Frames played.
 * @return RTK_SUCCESS, or a negative error code.
 */
int usb_audio_playback_get_position(u64 *frames);

/**
 * @brief  Frames written but not played yet, the water level of the playback stream.
 * @note   Task context, the task that writes. The driver reports the position in blocks: the level is averaged
 *         with the one of the previous call, so call it once per usb_audio_playback_queue().
 * @param  frames: Frames queued.
 * @return RTK_SUCCESS, or a negative error code.
 */
int usb_audio_playback_get_queued_frames(u32 *frames);

/**
 * @brief  Configure the record stream, one stream at a time.
 * @note   Task context.
 * @param  config: Stream configuration.
 * @return RTK_SUCCESS, or a negative error code: -RTK_ERR_BUSY while a stream is open, -RTK_ERR_BADARG for an
 *         invalid configuration, a stream the driver does not support or without an audio driver, -RTK_ERR_NOMEM
 *         when out of memory.
 */
int usb_audio_record_open(const usb_audio_record_config_t *config);

/**
 * @brief  Stop the capture and release the record stream, nothing while no stream is open.
 * @note   Task context.
 * @return None
 */
void usb_audio_record_close(void);

/**
 * @brief  Start the capture.
 * @note   Task context.
 * @return RTK_SUCCESS, or a negative error code.
 */
int usb_audio_record_start(void);

/**
 * @brief  Stop the capture, the stream stays open: usb_audio_record_start() again.
 * @note   Task context.
 * @return None
 */
void usb_audio_record_stop(void);

/**
 * @brief  Dequeue captured PCM of the stream format.
 * @note   Task context.
 * @param  buf: PCM.
 * @param  len: Bytes, whole frames.
 * @param  block: true to wait for the audio, false to take what is captured.
 * @return Bytes dequeued, or a negative error code.
 */
int usb_audio_record_dequeue(void *buf, u32 len, bool block);

/** @} End of USB_Common_Audio_Functions group */
/** @} End of USB_Common_Functions group */

/** @} End of USB_Common_API group */

#ifdef __cplusplus
}
#endif

#endif /* USB_AUDIO_ADAPTER_H */
