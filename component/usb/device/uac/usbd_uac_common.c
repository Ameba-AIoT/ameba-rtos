/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

/* Shared by the UAC 1.0 and UAC 2.0 drivers, one of which is built per image */
#include "usbd_uac_priv.h"
#ifdef CONFIG_USBD_COMPOSITE
#include "usbd_composite.h"
#endif

/* Private defines -----------------------------------------------------------*/

#define USBD_UAC_WRITE_LEN_MAX       0x7FFFFFFFU /**< Largest len usbd_uac_record_queue() can report in an int */

#if USBD_UAC_DEBUG
#define USBD_UAC_DEBUG_LOOP_TIME     (10U * 1000U)
#define USBD_UAC_DEBUG_STEP_TIME     100U
#endif
/* Period of the warning usbd_uac_stream_deinit() logs while a ring user does not leave */
#define USBD_UAC_USER_EXIT_WARN_MS   1000U
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
/* Ref USB 2.0 5.12.4.2: a Full-Speed feedback is a 10.14 value in 3 bytes, a High-Speed one 16.16 in 4 */
#define USBD_UAC_FS_FEEDBACK_LEN     3U
#define USBD_UAC_HS_FEEDBACK_LEN     4U
/* The 16.16 frames per ms of the callback to 10.14 frames per frame: drop 2 fraction bits */
#define USBD_UAC_FS_FEEDBACK_SHIFT   2U
/* High Speed counts frames per microframe, 8 per ms */
#define USBD_UAC_HS_MICROFRAMES_PER_MS 8U
#endif

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static inline void usbd_uac_count_read_data(u32 audio_len);
static int usbd_uac_ring_read(usbd_uac_stream_t *stream, u8 *buffer, u32 size, u32 *copy_len, u16 *packet_index, u32 *zero_packet_bitmap);
static u32 usbd_uac_read_ring(usbd_uac_stream_t *stream, u8 *buffer, u32 size, u32 timeout_ms, u32 *zero_packet_bitmap);
static u16 usbd_uac_get_ring_node_count(u8 speed, u8 is_record);
static int usbd_uac_stream_init(usbd_uac_stream_t *stream, u8 speed);
static int usbd_uac_private_init(const usbd_uac_cb_t *cb, const usbd_uac_config_t *cfg);
static int usbd_uac_dma_buf_alloc(usbd_uac_stream_t *stream);
static void usbd_uac_dma_buf_free(void);
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
static u32 usbd_uac_playback_feedback_value(const usbd_uac_dev_t *cdev);
#endif
#if USBD_UAC_DEBUG
static void usbd_uac_status_dump_thread(void *param);
#endif
#ifdef CONFIG_USBD_UAC_RECORD
static void usbd_uac_isoc_in_transmit_complete(usb_dev_t *dev);
static int usbd_uac_record_packetizer_init(u8 speed, u16 mps);
static void usbd_uac_record_packetizer_deinit(void);
static void usbd_uac_record_packetizer_reset(void);
static void usbd_uac_record_packetizer_next(void);
#endif
static u8 usbd_uac_ring_push(usbd_uac_stream_t *stream, const u8 *buf, u32 len, u8 valid);
static s32 usbd_uac_volume_to_s32(u16 volume);
static s32 usbd_uac_get_volume_min(void);
static s32 usbd_uac_get_volume_max(void);
static u32 usbd_uac_get_gain(u16 volume, u8 mute);
static void usbd_uac_pcm_apply_gain(u8 *buf, u32 len, u8 byte_width, u32 gain);
static void usbd_uac_stream_deinit(usbd_uac_stream_t *stream);
static bool usbd_uac_is_valid_ep(u8 ep_addr);
static void usbd_uac_wake_reader(usbd_uac_stream_t *stream);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UAC";

/* Amplitude gain of 0 dB down to -20 dB in 1 dB steps, round(10^(-n/20) * USBD_UAC_GAIN_UNITY). The
   last entry is a tenth of the first, so 20 dB more attenuation is a division by 10, refer to
   usbd_uac_get_gain() */
static const u32 usbd_uac_db_gains[] = {
	1073741824U, 956973408U, 852903448U, 760150998U, 677485290U, 603809400U, 538145694U,
	479622855U, 427464319U, 380977976U, 339546978U, 302621563U, 269711752U, 240380852U,
	214239660U, 190941298U, 170176611U, 151670064U, 135176087U, 120475814U, 107374182U
};
_Static_assert((sizeof(usbd_uac_db_gains) / sizeof(usbd_uac_db_gains[0])) == 21U, "UAC dB gain table covers 0 to -20 dB");
_Static_assert(USBD_UAC_GAIN_UNITY == 1073741824U, "UAC dB gain table is in Q30");

/* Exported variables --------------------------------------------------------*/

/* UAC Device */
usbd_uac_dev_t usbd_uac_dev;

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Update or manage the count of audio data bytes
  * @param  audio_len: Data len had been wrote to the audiotrack
  * @retval void
  */
static inline void usbd_uac_count_read_data(u32 audio_len)
{
#if USBD_UAC_DEBUG
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	cdev->read_data_len += audio_len;
#else
	UNUSED(audio_len);
#endif
}

/**
  * @brief  Read data from a USB audio ring buffer
  * @param  stream: Stream to read
  * @param  buffer: Pointer to Data buffer
  * @param  size: Data length
  * @param  copy_len: Accumulated copy length
  * @param  packet_index: Accumulated packet count, the bit index in zero_packet_bitmap
  * @param  zero_packet_bitmap: Optional bitmap of filler packets (bit N = packet N)
  * @retval Status
  */
static int usbd_uac_ring_read(usbd_uac_stream_t *stream, u8 *buffer, u32 size,
							  u32 *copy_len, u16 *packet_index, u32 *zero_packet_bitmap)
{
	usb_ring_buf_t *ring = &(stream->ring);
	u32 read_len;
	u8 valid = 0;

	do {
		/* Exit: 1) enough data obtained; 2) next packet cannot fit */
		if ((*copy_len >= size) || ((*copy_len + stream->max_packet_size) > size)) {
			return RTK_SUCCESS;
		}

		/* The OUT ISR drops the head of a full ring, possibly on another SMP core */
		usb_os_enter_critical();
		read_len = usb_ring_buf_remove_head(ring, buffer + *copy_len, size - *copy_len, &valid);
		usb_os_exit_critical();
		if (read_len > 0) {
			if (valid == 0U) {
				/* A filler node carries no payload, the ring hands back the stale bytes of the
				   slot: play it as silence */
				usb_os_memset((void *)(buffer + *copy_len), 0U, read_len);
				/* zero_packet_bitmap is a 32-bit bitmap; cap at 32 pkts (shift >= 32 is UB). */
				if ((zero_packet_bitmap != NULL) && (*packet_index < 32U)) {
					*zero_packet_bitmap |= (1U << (*packet_index));
				}
			}
			*copy_len += read_len;
			(*packet_index)++;
		}
	} while (!usb_ring_buf_is_empty(ring));

	if (*copy_len >= size) {
		return RTK_SUCCESS;
	}

	return -RTK_ERR_IO;
}

/**
  * @brief  Read the OUT ring buffer, refer to usbd_uac_playback_dequeue()
  * @note   Called by usbd_uac_playback_dequeue() between its gate updates, so the ring and the semaphore
  *         stay valid for the whole call.
  * @param  stream: Playback stream
  * @param  buffer: Destination buffer
  * @param  size: Destination capacity
  * @param  timeout_ms: Wait time, 0 for no wait
  * @param  zero_packet_bitmap: Optional bitmap of filler packets
  * @retval Copied length in bytes
  */
static u32 usbd_uac_read_ring(usbd_uac_stream_t *stream, u8 *buffer, u32 size, u32 timeout_ms, u32 *zero_packet_bitmap)
{
	u32 copy_len = 0;
	u16 packet_index = 0;
	bool ring_empty;

	if (stream->streaming == 0) {
		return copy_len;
	}

	if (timeout_ms == 0) {
		if (usb_ring_buf_is_empty(&(stream->ring))) {
			return copy_len;
		}

		usbd_uac_ring_read(stream, buffer, size, &copy_len, &packet_index, zero_packet_bitmap);
	} else {
		do {
			/* Test the ring and announce the wait under the lock the producer tests the flag with,
			   refer to usbd_uac_wake_reader(), or a node queued in between on the other core is
			   not signalled */
			usb_os_enter_critical();
			ring_empty = usb_ring_buf_is_empty(&(stream->ring));
			if (ring_empty) {
				stream->read_wait_sema = 1U;
			}
			usb_os_exit_critical();

			if (ring_empty) {
				/* is_closing: the buffer teardown waits for this call to leave */
				if ((stream->sema_valid == 0) || (stream->is_closing != 0U)) {
					stream->read_wait_sema = 0;
					break;
				}
				if (rtos_sema_take(stream->sema, timeout_ms) != RTK_SUCCESS) {
					stream->read_wait_sema = 0;
					break;
				}
				stream->read_wait_sema = 0;
				if (stream->is_closing != 0U) {
					break;
				}
			} else {
				/* if did not read any pkt, loop to check the wr/rd pos*/
				if ((usbd_uac_ring_read(stream, buffer, size, &copy_len, &packet_index, zero_packet_bitmap) == RTK_SUCCESS)
					|| (copy_len > 0)) {
					break;
				}
			}
		} while (stream->streaming != 0);
	}

	return copy_len;
}

/**
  * @brief  Get the ring buffer node count of a direction at a speed
  * @note   playback_buf_count / record_buf_count count milliseconds of audio, a node holds one packet
  * @param  speed: USB connection speed
  * @param  is_record: 1 for the record (ISOC IN, record_buf_count) ring, 0 for the playback (ISOC OUT, playback_buf_count) one
  * @retval Number of ring nodes
  */
static u16 usbd_uac_get_ring_node_count(u8 speed, u8 is_record)
{
	const usbd_uac_dev_t *cdev = &usbd_uac_dev;
	u16 cnt;

	if (is_record != 0U) {
		cnt = (cdev->cfg->record_buf_count != 0U) ? cdev->cfg->record_buf_count : USBD_UAC_DEFAULT_RECORD_BUF_COUNT;
	} else {
		cnt = (cdev->cfg->playback_buf_count != 0U) ? cdev->cfg->playback_buf_count : USBD_UAC_DEFAULT_PLAYBACK_BUF_COUNT;
	}

	return (u16)((cnt * (u32)usbd_uac_get_packets_per_second(speed)) / USBD_UAC_ONE_KHZ);
}

#ifdef CONFIG_USBD_UAC_RECORD
/**
  * @brief  Start the next record packet, sizing it from the fractional frame accumulator
  * @note   Ref UAC 2.0 2.3.1.1 and USB 2.0 5.12.4.2: an asynchronous source sends, in every
  *         packet period, the nominal number of audio frames or one more, so that the long
  *         term average matches the sampling rate, e.g. 5 or 6 frames per microframe at 44.1kHz.
  * @retval void
  */
static void usbd_uac_record_packetizer_next(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_record_packetizer_t *packetizer = &(cdev->record_packetizer);

	packetizer->fill = 0U;
	packetizer->target = packetizer->base_len;
	packetizer->acc += packetizer->rate_rem;
	if (packetizer->acc >= packetizer->packets_per_second) {
		packetizer->acc -= packetizer->packets_per_second;
		packetizer->target = (u16)(packetizer->target + packetizer->frame_len);
	}
}

/**
  * @brief  Restart the record packetizer, dropping a partly assembled packet
  * @retval void
  */
static void usbd_uac_record_packetizer_reset(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	cdev->record_packetizer.acc = 0U;
	usbd_uac_record_packetizer_next();
}

/**
  * @brief  Set up the record packetizer for the record format at the connection speed
  * @param  speed: USB connection speed
  * @param  mps: ISOC IN max packet size, which holds the nominal packet plus one frame
  * @retval RTK_SUCCESS, or -RTK_ERR_NOMEM when the packet buffer can not be allocated
  */
static int usbd_uac_record_packetizer_init(u8 speed, u16 mps)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_record_packetizer_t *packetizer = &(cdev->record_packetizer);

	usbd_uac_record_packetizer_deinit();

	packetizer->buf = (u8 *)usb_os_malloc(mps);
	if (packetizer->buf == NULL) {
		return -RTK_ERR_NOMEM;
	}

	packetizer->packets_per_second = usbd_uac_get_packets_per_second(speed);
	packetizer->frame_len = (u8)(USBD_UAC_RECORD_CHANNEL_COUNT * USBD_UAC_RECORD_BYTE_WIDTH);
	packetizer->base_len = (u16)((USBD_UAC_RECORD_SAMPLING_FREQ / packetizer->packets_per_second) * packetizer->frame_len);
	packetizer->rate_rem = USBD_UAC_RECORD_SAMPLING_FREQ % packetizer->packets_per_second;
	usbd_uac_record_packetizer_reset();

	return RTK_SUCCESS;
}

/**
  * @brief  Release the record packetizer buffer
  * @retval void
  */
static void usbd_uac_record_packetizer_deinit(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_record_packetizer_t *packetizer = &(cdev->record_packetizer);

	if (packetizer->buf != NULL) {
		usb_os_mfree((void *)packetizer->buf);
	}
	usb_os_memset((void *)packetizer, 0, sizeof(*packetizer));
}

/**
  * @brief  Handle completion of an ISOC IN transfer for the record engine, then retrigger
  *         if more data is queued.
  * @note   ISR context.
  * @param  dev: USB device instance
  * @retval void
  */
static void usbd_uac_isoc_in_transmit_complete(usb_dev_t *dev)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	cdev->record_ep.xfer_state = 0U;

	if (cdev->record_stream.streaming != 0) {
		usbd_uac_isoc_in_transmit_next(dev);
	}
}
#endif /* CONFIG_USBD_UAC_RECORD */

/**
  * @brief  Initialize a stream: size and allocate its ring for the connection speed
  * @param  stream: Stream to initialize
  * @param  speed: USB connection speed
  * @retval Status
  */
static int usbd_uac_stream_init(usbd_uac_stream_t *stream, u8 speed)
{
	u8 is_record = (stream == &(usbd_uac_dev.record_stream)) ? 1U : 0U;
	u16 mps;
	u8 cnt;

	/* The record format is fixed at build time, the playback node fits every declared format */
#ifdef CONFIG_USBD_UAC_RECORD
	mps = (is_record != 0U) ? usbd_uac_get_record_max_packet_size(speed) : usbd_uac_get_playback_max_packet_size(speed);
#else
	mps = usbd_uac_get_playback_max_packet_size(speed);
#endif
	/* 1 to 255 nodes, the ring manager counts nodes in a u8: a buffer count of 0 picks the non-zero default and
	   usbd_uac_version_init() caps it so that the nodes of a high speed ms still fit a u8 */
	cnt = (u8)usbd_uac_get_ring_node_count(speed, is_record);
	/* Read by usbd_uac_playback_get_queued_time_us() only, the ring does not depend on it */
	stream->binterval = usbd_uac_get_binterval(speed);

	/* The ring only depends on the speed: keep it while it fits, so a format switch of the
	   host never reallocates it */
	if ((stream->sema_valid != 0U) && (stream->max_packet_size == mps) && (stream->ring_node_count == cnt)) {
		return RTK_SUCCESS;
	}

	usbd_uac_stream_deinit(stream);
	stream->max_packet_size = mps;
	stream->ring_node_count = cnt;

#ifdef CONFIG_USBD_UAC_RECORD
	/* Before the ring, so that its failure leaves nothing to release */
	if ((is_record != 0U) && (usbd_uac_record_packetizer_init(speed, mps) != RTK_SUCCESS)) {
		return -RTK_ERR_NOMEM;
	}
#endif

	if (usb_ring_buf_mgr_init(&(stream->ring), stream->ring_node_count, stream->max_packet_size, 1) != RTK_SUCCESS) {
#ifdef CONFIG_USBD_UAC_RECORD
		if (is_record != 0U) {
			usbd_uac_record_packetizer_deinit();
		}
#endif
		return -RTK_ERR_NOMEM;
	}

	if (stream->sema == NULL) {
		if (rtos_sema_create(&(stream->sema), 0U, 1U) != RTK_SUCCESS) {
			usb_ring_buf_mgr_deinit(&(stream->ring));
#ifdef CONFIG_USBD_UAC_RECORD
			if (is_record != 0U) {
				usbd_uac_record_packetizer_deinit();
			}
#endif
			return -RTK_ERR_NOMEM;
		}
	}
	stream->read_wait_sema = 0;
	/* Every ring resource exists from here on: let usbd_uac_playback_dequeue() / usbd_uac_record_queue() in.
	   Published under the lock, which orders the ring writes above before the flags for
	   usbd_uac_isoc_in_ep_open() in ISR context on the other core */
	usb_os_enter_critical();
	stream->sema_valid = 1;
	stream->is_closing = 0U;
	usb_os_exit_critical();
	stream->sof_count = 0;
	stream->data_count = 0;
	stream->packet_count = 0;
	stream->last_packet_len = 0;

	return RTK_SUCCESS;
}

#if USBD_UAC_DEBUG
/**
  * @brief  UAC status dump thread
  * @param  param: Pointer to parameters
  * @retval void
  */
static void usbd_uac_status_dump_thread(void *param)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->playback_stream);
	u32 loop_idx = 0;
	u32 max_loop = USBD_UAC_DEBUG_LOOP_TIME / USBD_UAC_DEBUG_STEP_TIME;

	UNUSED(param);

	cdev->dump_thread_running = 1;
	while (cdev->dump_thread_running != 0) {
		loop_idx = 0;
		RTK_LOGS(TAG, RTK_LOG_INFO, "USB Dump RX %d/TO %d/OW %d-%d/zp %d/pkt %d/copylen %d/%d\n",
				 stream->packet_count,
				 stream->timeout_count,
				 stream->overwrite_count,
				 stream->filler_overwrite_count,
				 stream->filler_count,
				 usb_ring_buf_get_count(&(stream->ring)),
				 cdev->read_data_len,
				 stream->streaming
				);
		do {
			if (0 == cdev->dump_thread_running) {
				break;
			}
			rtos_time_delay_ms(USBD_UAC_DEBUG_STEP_TIME); //split to many times
		} while (loop_idx++ < max_loop); // 100 * 100
	}

	rtos_task_delete(NULL);
}
#endif

/**
  * @brief  Allocate the DMA buffer of one stream
  * @note   One packet, sized to the HS MPS, which also covers the DWORD aligned FS MPS the controller
  *         pads a 1023 byte packet to. It lives from init to deinit, the ring is rebuilt without it.
  * @param  stream: Stream to allocate the buffer of
  * @retval Status
  */
static int usbd_uac_dma_buf_alloc(usbd_uac_stream_t *stream)
{
	stream->dma_buf = (u8 *)usb_os_malloc(USBD_UAC_HS_ISOC_MPS);
	if (stream->dma_buf == NULL) {
		return -RTK_ERR_NOMEM;
	}

	/* The controller DMA and the cache maintenance work on whole cache lines */
	if (!USB_IS_MEM_DMA_ALIGNED(stream->dma_buf)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "DMA buf unaligned\n");
		usb_os_mfree((void *)stream->dma_buf);
		stream->dma_buf = NULL;
		return -RTK_ERR_NOMEM;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Release the DMA buffers of both streams
  * @note   Only once no class callback can run any more, the ISR arms the endpoints with them.
  *         Safe to call repeatedly and after a partial init.
  * @retval void
  */
static void usbd_uac_dma_buf_free(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	usb_os_mfree((void *)cdev->playback_stream.dma_buf);
	cdev->playback_stream.dma_buf = NULL;
#ifdef CONFIG_USBD_UAC_RECORD
	usb_os_mfree((void *)cdev->record_stream.dma_buf);
	cdev->record_stream.dma_buf = NULL;
#endif
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
	usb_os_mfree((void *)cdev->playback_feedback_buf);
	cdev->playback_feedback_buf = NULL;
#endif
}

#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
/**
  * @brief  Get the playback feedback value, frames per ms in 16.16 fixed point
  * @note   ISR context. The nominal value of the current rate without an application callback.
  * @param  cdev: UAC device instance
  * @retval Feedback value
  */
static u32 usbd_uac_playback_feedback_value(const usbd_uac_dev_t *cdev)
{
	/* Read once: usbd_uac_deinit() may clear it on another core */
	const usbd_uac_cb_t *cb = cdev->cb;

	if ((cb != NULL) && (cb->get_playback_feedback != NULL)) {
		return cb->get_playback_feedback();
	}

	return (u32)(((u64)cdev->playback_sampling_freq << USBD_UAC_PLAYBACK_FEEDBACK_FRACTION_BITS) / USBD_UAC_ONE_KHZ);
}
#endif

/**
  * @brief  Initialize UAC device, shared by the standalone and the composite initializer
  * @param  cb: Callback functions for audio events
  * @param  cfg: Class configuration
  * @retval Status
  */
static int usbd_uac_private_init(const usbd_uac_cb_t *cb, const usbd_uac_config_t *cfg)
{
	int ret = RTK_SUCCESS;
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_ep_t *playback_ep = &cdev->playback_ep;
	usb_ep_info_t *info;
	s32 volume_min;
	s32 volume_max;
#ifdef CONFIG_USBD_UAC_RECORD
	usbd_ep_t *record_ep = &cdev->record_ep;
#endif

	/* A second init would leak the DMA buffers and register the driver twice. cb is set by a
	   successful init and cleared by deinit or a failed init, so it tells an initialized class.
	   Tested first: nothing of the running instance may be touched. */
	if (cdev->cb != NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Already init\n");
		return -RTK_ERR_BUSY;
	}

	if (cb == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	/* No H2D request is waiting for its data stage yet. The device context is a static object,
	   so a re-init after deinit must not inherit a stale pending flag. */
	cdev->ctrl_req_pending = 0U;

	if (cfg == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cfg\n");
		return -RTK_ERR_BADARG;
	}

	/* Every endpoint the descriptors declare needs its address, with the right direction bit */
	if (((cfg->playback_ep_addr & USB_REQ_DIR_MASK) != USB_H2D) || (!usbd_uac_is_valid_ep(cfg->playback_ep_addr))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid EP addr %02x\n", cfg->playback_ep_addr);
		return -RTK_ERR_BADARG;
	}
#ifdef CONFIG_USBD_UAC_RECORD
	if (((cfg->record_ep_addr & USB_REQ_DIR_MASK) != USB_D2H) || (!usbd_uac_is_valid_ep(cfg->record_ep_addr))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid EP addr %02x\n", cfg->record_ep_addr);
		return -RTK_ERR_BADARG;
	}
#endif
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
	if (((cfg->playback_feedback_ep_addr & USB_REQ_DIR_MASK) != USB_D2H) || (!usbd_uac_is_valid_ep(cfg->playback_feedback_ep_addr))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid EP addr %02x\n", cfg->playback_feedback_ep_addr);
		return -RTK_ERR_BADARG;
	}
#endif

	/* The volume range reported to the host: MIN above MAX can not be clamped to, and Ref Windows
	   usbaudio2.sys, MAX - MIN shall be a multiple of RES. MIN == MAX is a fixed volume. */
	volume_min = usbd_uac_volume_to_s32((cfg->volume_min != 0U) ? cfg->volume_min : USBD_UAC_DEFAULT_VOLUME_MIN);
	volume_max = usbd_uac_volume_to_s32((cfg->volume_max != 0U) ? cfg->volume_max : USBD_UAC_DEFAULT_VOLUME_MAX);
	if ((volume_min > volume_max) || (((volume_max - volume_min) % (s32)USBD_UAC_VOLUME_RES) != 0)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid vol range %04x-%04x\n", cfg->volume_min, cfg->volume_max);
		return -RTK_ERR_BADARG;
	}

	/* Checks of the UAC version built, e.g. the ring depth limit */
	ret = usbd_uac_version_init(cfg);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* Published before anything that reads it: the descriptor patch path, the endpoint setup
	   below and the ISOC buffer sizing all resolve their options through cdev->cfg. */
	cdev->cfg = cfg;

	/* The core owns the string table, so the same call works in standalone and composite
	   mode. 0 means no iInterface string. */
	cdev->itf_str_idx = usbd_add_str(cfg->itf_str);

	/* Within the reported range from the start, like every volume SET_CUR stores */
	cdev->playback_volume = usbd_uac_volume_clamp((s16)((cfg->volume_default != 0U) ? cfg->volume_default : USBD_UAC_DEFAULT_VOLUME));
	cdev->playback_mute = (cfg->mute_default != 0U) ? 1U : 0U;
	/* The record data is scaled by them from the first packet on, refer to usbd_uac_record_queue(): start from the
	   same defaults, not from what a previous run left */
	cdev->record_volume = cdev->playback_volume;
	cdev->record_mute = cdev->playback_mute;
	/* Non-zero default rate: the first SET_INTERFACE(alt=1) fires format_changed
	 * with all three fields set even if the host skips SET_CUR SAMPLING_FREQ
	 * (single discrete rate), which would otherwise leave playback silent. */
	cdev->playback_sampling_freq = USBD_UAC_SAMPLING_FREQ_48K;
#ifdef CONFIG_USBD_UAC_RECORD
	cdev->record_sampling_freq = USBD_UAC_RECORD_SAMPLING_FREQ;
	usbd_uac_stream_deinit(&(cdev->record_stream));
#endif
	usbd_uac_stream_deinit(&(cdev->playback_stream));

	ret = usbd_uac_dma_buf_alloc(&(cdev->playback_stream));
#ifdef CONFIG_USBD_UAC_RECORD
	if (ret == RTK_SUCCESS) {
		ret = usbd_uac_dma_buf_alloc(&(cdev->record_stream));
	}
#endif
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
	if (ret == RTK_SUCCESS) {
		/* One cache line: the controller DMA and the cache maintenance work on whole lines */
		cdev->playback_feedback_buf = (u8 *)usb_os_malloc(CACHE_LINE_SIZE);
		if ((cdev->playback_feedback_buf == NULL) || !USB_IS_MEM_DMA_ALIGNED(cdev->playback_feedback_buf)) {
			ret = -RTK_ERR_NOMEM;
		}
	}
#endif
	if (ret != RTK_SUCCESS) {
		usbd_uac_dma_buf_free();
		return ret;
	}

	/* bInterval is set for the negotiated speed by set_config(), the speed is unknown before */
	info = &playback_ep->info;
	info->addr = cfg->playback_ep_addr;
	info->type = USB_CH_EP_TYPE_ISOC;
	info->binterval = usbd_uac_get_binterval(USB_SPEED_FULL);
	playback_ep->xfer_buf_len = USBD_UAC_HS_ISOC_MPS;
#ifdef CONFIG_USBD_UAC_RECORD
	info = &record_ep->info;
	info->addr = cfg->record_ep_addr;
	info->type = USB_CH_EP_TYPE_ISOC;
	info->binterval = usbd_uac_get_binterval(USB_SPEED_FULL);
#endif
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
	info = &(cdev->playback_feedback_ep.info);
	info->addr = cfg->playback_feedback_ep_addr;
	info->type = USB_CH_EP_TYPE_ISOC;
	info->binterval = usbd_uac_get_playback_feedback_binterval(USB_SPEED_FULL);
	info->mps = USBD_UAC_HS_FEEDBACK_LEN;
	cdev->playback_feedback_ep.xfer_buf_len = CACHE_LINE_SIZE;
#endif

	cdev->cb = cb;

	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			/* Not registered yet, so nothing can use the buffers: undo what this init allocated */
			cdev->cb = NULL;
			usbd_uac_dma_buf_free();
			return ret;
		}
	}

#if USBD_UAC_DEBUG
	rtos_task_t task_dump;
	if (rtos_task_create(&task_dump, ((const char *)"usbd_uac_status_dump_thread"), usbd_uac_status_dump_thread, NULL, 1024U, 1) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create usb status dump task fail\n");
	}
#endif

	return ret;
}

/**
  * @brief  Push a node to a ring buffer, dropping the oldest one if it is full.
  * @note   ISR context for the OUT ring, task context for the IN ring. The other side pops the
  *         head, possibly on another SMP core, so the head drop and the tail add are serialized
  *         with it. The ring is released only after streaming was cleared under the same lock,
  *         refer to usbd_uac_stream_deinit(), so nothing is pushed once it is 0.
  * @param  stream: Stream whose ring is pushed
  * @param  buf: node payload, NULL for a filler node
  * @param  len: node length
  * @param  valid: 1 for real data, 0 for a filler node
  * @retval 1 if the oldest node was dropped, 0 otherwise
  */
static u8 usbd_uac_ring_push(usbd_uac_stream_t *stream, const u8 *buf, u32 len, u8 valid)
{
	usb_ring_buf_t *ring = &(stream->ring);
	u8 tmp[1];
	u8 dropped = 0U;

	usb_os_enter_critical();
	if (stream->streaming != 0U) {
		if (usb_ring_buf_is_full(ring)) {
			usb_ring_buf_remove_head(ring, tmp, 1, NULL);
			dropped = 1U;
		}
		usb_ring_buf_add_tail(ring, buf, len, valid);
	}
	usb_os_exit_critical();

	return dropped;
}

/**
  * @brief  Release a stream, waiting for every task still using it
  * @param  stream: Stream to release
  * @retval void
  */
static void usbd_uac_stream_deinit(usbd_uac_stream_t *stream)
{
	u32 wait_ms;

	/* Close the gates first, under the lock the ISRs test streaming with before touching the
	   ring and the task APIs test is_closing with, refer to usbd_uac_ring_push() */
	usb_os_enter_critical();
	stream->streaming = 0;
	stream->is_closing = 1U;
	usb_os_exit_critical();

	stream->max_packet_size = 0;
	stream->ring_node_count = 0;
	stream->sof_count = 0;
	stream->data_count = 0;
	stream->packet_count = 0;
	stream->last_packet_len = 0;

	if (stream->sema_valid != 0) {
		/* Cleared under the lock the ISR gives the semaphore in, refer to usbd_uac_wake_reader(): once
		   it is 0 no ISR gives it any more, so it can be deleted after the users below are gone */
		usb_os_enter_critical();
		stream->sema_valid = 0;
		usb_os_exit_critical();

		/* Wait for every task still inside usbd_uac_playback_dequeue() or usbd_uac_record_queue() on this
		   ring to leave. Not bounded: freeing the semaphore or the ring under such a task would be
		   a use after free, so a starved one is reported once per USBD_UAC_USER_EXIT_WARN_MS
		   instead. Sleep rather than spin, the woken task may have a lower priority. */
		wait_ms = 0U;
		while (stream->user_count != 0U) {
			rtos_sema_give(stream->sema);
			usb_os_sleep_ms(1U);
			wait_ms++;
			if (wait_ms >= USBD_UAC_USER_EXIT_WARN_MS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Wait ring user exit\n");
				wait_ms = 0U;
			}
		}
		rtos_sema_delete(stream->sema);
		stream->sema = NULL;
	}

	usb_ring_buf_mgr_deinit(&(stream->ring));

#ifdef CONFIG_USBD_UAC_RECORD
	/* No usbd_uac_record_queue() caller is left, refer to the wait above */
	if (stream == &(usbd_uac_dev.record_stream)) {
		usbd_uac_record_packetizer_deinit();
	}
#endif
}

/**
  * @brief  Check the number of an application supplied endpoint address
  * @note   USB_EP_NUM() keeps the reserved bits D6..D4, so a reserved address is out of range as well
  * @param  ep_addr: Endpoint address, direction bit included
  * @retval true for a non-control endpoint the controller has, false otherwise
  */
static bool usbd_uac_is_valid_ep(u8 ep_addr)
{
	u8 ep_num = USB_EP_NUM(ep_addr);

	return ((ep_num != 0U) && (ep_num < USB_MAX_ENDPOINTS));
}

/**
  * @brief  Wake the reader blocked in usbd_uac_read_ring() once the OUT ring holds a node
  * @note   ISR context. The wait flag and the ring are tested in the critical section the reader
  *         tests the ring and raises the flag in, so a node queued on one core while the reader on
  *         the other core is going to sleep is never missed. The give does not block and stays in
  *         the lock, the one usbd_uac_stream_deinit() clears sema_valid in before deleting
  *         the semaphore.
  * @param  stream: Playback stream
  * @retval void
  */
static void usbd_uac_wake_reader(usbd_uac_stream_t *stream)
{
	usb_os_enter_critical();
	if ((stream->sema_valid != 0U) && (stream->read_wait_sema != 0U) &&
		(!usb_ring_buf_is_empty(&(stream->ring)))) {
		rtos_sema_give(stream->sema);
	}
	usb_os_exit_critical();
}

/**
  * @brief  Sign extend a Feature Unit volume word
  * @param  volume: wVolume / wCUR as stored, two's complement 1/256 dB
  * @retval Volume in 1/256 dB
  */
static s32 usbd_uac_volume_to_s32(u16 volume)
{
	s32 value = (s32)volume;

	if (value > 0x7FFF) {
		value -= 0x10000;
	}

	return value;
}

/**
  * @brief  Get the minimum volume reported to the host
  * @param  void
  * @retval Volume in 1/256 dB
  */
static s32 usbd_uac_get_volume_min(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	u16 volume = (cdev->cfg->volume_min != 0U) ? cdev->cfg->volume_min : USBD_UAC_DEFAULT_VOLUME_MIN;

	return usbd_uac_volume_to_s32(volume);
}

/**
  * @brief  Get the maximum volume reported to the host
  * @param  void
  * @retval Volume in 1/256 dB
  */
static s32 usbd_uac_get_volume_max(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	u16 volume = (cdev->cfg->volume_max != 0U) ? cdev->cfg->volume_max : USBD_UAC_DEFAULT_VOLUME_MAX;

	return usbd_uac_volume_to_s32(volume);
}

/**
  * @brief  Map the mute and volume of a Feature Unit to an amplitude gain
  * @note   Ref UAC 1.0 5.2.2.4.3.2 / UAC 2.0 5.2.5.7.2: the volume is the attenuation in 1/256 dB,
  *         the gain is 10^(dB/20). Whole dB come from the table, scaled by 10 per 20 dB, the
  *         fraction is interpolated linearly between two entries, within 0.01 dB of the exact gain.
  *         0x8000 (-inf dB) is silent. A volume above 0 dB is limited to unity: the PCM can not be
  *         amplified without clipping.
  * @param  volume: Volume as stored by SET_CUR, inside the reported range or 0x8000
  * @param  mute: 1 when muted
  * @retval Gain, 0 (silent) to USBD_UAC_GAIN_UNITY (data kept as is)
  */
static u32 usbd_uac_get_gain(u16 volume, u8 mute)
{
	s32 value = usbd_uac_volume_to_s32(volume);
	u32 attenuation;
	u32 db;
	u32 frac;
	u32 g0;
	u32 g1;
	u32 gain;

	if ((mute != 0U) || (volume == USBD_UAC_VOLUME_SILENCE)) {
		return 0U;
	}

	if (value >= 0) {
		return USBD_UAC_GAIN_UNITY;
	}

	attenuation = (u32)(-value);
	db = attenuation >> 8;
	frac = attenuation & 0xFFU;

	/* 0x8000 returned above, so the deepest attenuation is 0x8001, db stops at 127: the table index
	   stays within 0 to 20 and the loop divides at most 6 times */
	g0 = usbd_uac_db_gains[db % 20U];
	g1 = usbd_uac_db_gains[(db % 20U) + 1U];
	gain = g0 - (u32)(((u64)(g0 - g1) * frac) >> 8);
	for (db /= 20U; db > 0U; db--) {
		gain /= 10U;
	}

	return gain;
}

/**
  * @brief  Scale little endian PCM in place by a gain
  * @param  buf: PCM data
  * @param  len: Data length in bytes, a trailing partial sample is left untouched
  * @param  byte_width: Bytes per sample, 2 to 4, other widths are only silenced
  * @param  gain: 0 (silent) to USBD_UAC_GAIN_UNITY (kept as is), refer to usbd_uac_get_gain()
  * @retval void
  */
static void usbd_uac_pcm_apply_gain(u8 *buf, u32 len, u8 byte_width, u32 gain)
{
	u32 i;
	u8 j;
	s32 sample;

	if (gain == 0U) {
		usb_os_memset((void *)buf, 0, len);
		return;
	}

	if ((gain >= USBD_UAC_GAIN_UNITY) || (byte_width < USBD_UAC_BYTE_WIDTH_2) || (byte_width > USBD_UAC_BYTE_WIDTH_4)) {
		return;
	}

	for (i = 0U; (i + byte_width) <= len; i += byte_width) {
		/* The top byte first, so that the sign extends */
		sample = (s8)buf[i + byte_width - 1U];
		for (j = byte_width - 1U; j > 0U; j--) {
			sample = (s32)(((u32)sample << 8) | buf[i + j - 1U]);
		}
		/* Q30 gain, a shift instead of a 64-bit division per sample; it is below unity, so the
		   product never overflows the sample width */
		sample = (s32)(((s64)sample * (s64)gain) >> USBD_UAC_GAIN_SHIFT);
		for (j = 0U; j < byte_width; j++) {
			buf[i + j] = (u8)((u32)sample >> (8U * j));
		}
	}
}

/* Exported functions --------------------------------------------------------*/

#if USBD_UAC_DESC_DUMP
/**
  * @brief  Dump UAC descriptor information.
  * @param  buf: Pointer to the descriptor buffer.
  * @param  len: Length of the descriptor buffer.
  * @retval Status
  */
int usbd_uac_dump_desc(const u8 *buf, int len)
{
	int i = 0;
	int j;
	u8 len_val = 0;
	for (i = 0; i < len;) {
		/* Never read a header or body that runs past the buffer, a malformed bLength stops the walk */
		if ((len - i) < (int)USB_LEN_DESC_HEADER) {
			break;
		}
		len_val = buf[i];
		if ((len_val < USB_LEN_DESC_HEADER) || ((int)len_val > (len - i))) {
			break;
		}
		for (j = 0; j < (int)len_val; j++) {
			RTK_LOGS(NOTAG, RTK_LOG_INFO, "%02x ", buf[i + j]);
		}
		i += len_val;
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\n");
		if (len_val < 6) {
			break;
		}
	}

	RTK_LOGS(NOTAG, RTK_LOG_INFO, "\n");
	return RTK_SUCCESS;
}
#endif

/**
  * @brief  Convert a 16-bit little-endian control word to a signed value
  * @note   wCUR of a volume control is a two's complement 1/256 dB value; going through s32 keeps
  *         the conversion defined for words above 0x7FFF (MISRA C:2012 Rule 10.3)
  * @param  buf: The two received bytes
  * @retval Signed volume
  */
s16 usbd_uac_le16_to_s16(const u8 *buf)
{
	s32 value = (s32)buf[0] | ((s32)buf[1] << 8);

	if (value > 0x7FFF) {
		value -= 0x10000;
	}

	return (s16)value;
}

/**
  * @brief  Limit a volume the host set to the reported range
  * @note   Ref UAC 1.0 5.2.2.4.3.2 / UAC 2.0 5.2.5.7.2: a value outside the range is set to the
  *         nearest limit, GET_CUR then reports the volume actually in use. 0x8000 (-inf dB) is kept,
  *         it silences the stream.
  * @param  volume: wVolume / wCUR received
  * @retval Volume to store
  */
u16 usbd_uac_volume_clamp(s16 volume)
{
	s32 value = (s32)volume;
	s32 min = usbd_uac_get_volume_min();
	s32 max = usbd_uac_get_volume_max();

	if ((u16)volume == USBD_UAC_VOLUME_SILENCE) {
		return USBD_UAC_VOLUME_SILENCE;
	}

	if (value < min) {
		value = min;
	} else if (value > max) {
		value = max;
	}

	return (u16)value;
}

/**
  * @brief  Map a volume to its position in the reported range, for display
  * @param  volume: Volume as stored by SET_CUR, refer to usbd_uac_volume_clamp()
  * @retval 0 (minimum or -inf dB) to 100 (maximum)
  */
u8 usbd_uac_volume_to_percent(u16 volume)
{
	s32 value = usbd_uac_volume_to_s32(volume);
	s32 min = usbd_uac_get_volume_min();
	s32 max = usbd_uac_get_volume_max();

	if ((volume == USBD_UAC_VOLUME_SILENCE) || (max <= min) || (value <= min)) {
		return 0U;
	}

	if (value >= max) {
		return 100U;
	}

	return (u8)((((value - min) * 100) + ((max - min) / 2)) / (max - min));
}

/**
  * @brief  Accept the data stage of an H2D class or vendor request
  * @note   Ref USB 2.0 8.5.3.1 and 9.2.7: the status stage reports whether the request was
  *         carried out. The core only hands a data stage to ep0_data_out() in the Configured
  *         state and ACKs it otherwise, and a parameter block of the wrong size can not be
  *         applied, so both are refused here and the core stalls the request.
  * @param  dev: USB device instance
  * @param  req: USB request
  * @param  expected_length: Size of the parameter block of the addressed control
  * @retval Status
  */
int usbd_uac_receive_control_data(usb_dev_t *dev, const usb_setup_req_t *req, u16 expected_length)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_ep_t *ep0_out = &dev->ep0_out;
	int ret = -RTK_ERR_BADARG;

	if ((dev->dev_state == USBD_STATE_CONFIGURED) && (req->wLength == expected_length) &&
		((u32)req->wLength <= ep0_out->xfer_buf_len)) {
		usb_os_memcpy((void *)&cdev->ctrl_req, (const void *)req, sizeof(usb_setup_req_t));
		cdev->ctrl_req_pending = 1U;
		ep0_out->xfer_len = req->wLength;
		/* Propagate a submit failure so that the core stalls EP0 instead of leaving the host
		   waiting out the data stage, ref USB 2.0 8.5.3.4 */
		ret = usbd_ep_receive(dev, ep0_out);
		if (ret != RTK_SUCCESS) {
			/* The data stage never started, so no EP0 OUT completion will arrive to consume the
			   stashed request. Drop it, else the next unrelated request's data stage would be
			   applied as this one's payload. */
			cdev->ctrl_req_pending = 0U;
		}
	}

	return ret;
}

/**
  * @brief  Size the playback ring for the connection speed, then arm the ISOC OUT endpoint
  * @param  void
  * @retval Status
  */
int usbd_uac_playback_start(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->playback_stream);
	int ret;
#if USBD_UAC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC play start\n");
#endif

	/* cdev->dev is assigned in set_config, so it is NULL until the host has enumerated us. The ring
	   sizing needs dev_speed, which is only known after the speed negotiation: the app retries. */
	if (cdev->dev == NULL) {
		return -RTK_ERR_IO;
	}

	/* Stopped until the endpoint is armed again below */
	stream->streaming = 0;

	/* Allocates the ring on the first call only, refer to usbd_uac_stream_init() */
	ret = usbd_uac_stream_init(stream, cdev->dev->dev_speed);
	if (ret == RTK_SUCCESS) {
		ret = usbd_uac_playback_ep_arm();
	}

	return ret;
}

/**
  * @brief  Stop UAC device play
  * @param  void
  * @retval void
  */
void usbd_uac_playback_stop(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
#if USBD_UAC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC play stop\n");
#endif
	cdev->playback_stream.streaming = 0;
}

/**
  * @brief  Read UAC data
  * @param  buffer: Pointer to data buffer
  * @param  size: Data length
  * @param  timeout_ms: Time out
  * @param  zero_packet_bitmap: Optional bitmap of filler packets, refer to usbd_uac.h
  * @retval copy len
  */
u32 usbd_uac_playback_dequeue(u8 *buffer, u32 size, u32 timeout_ms, u32 *zero_packet_bitmap)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->playback_stream);
	usb_dev_t *dev = cdev->dev;
	u32 copy_len;

	if (zero_packet_bitmap != NULL) {
		*zero_packet_bitmap = 0;
	}

	if (dev == NULL || dev->is_ready == 0) {
		return 0U;
	}

	/* Counted under the same lock the buffer teardown closes the gate with, so the teardown
	   either sees this caller or this caller sees is_closing: never both missed */
	usb_os_enter_critical();
	if ((stream->is_closing != 0U) || (stream->sema_valid == 0U)) {
		usb_os_exit_critical();
		return 0U;
	}
	stream->user_count++;
	usb_os_exit_critical();

	copy_len = usbd_uac_read_ring(stream, buffer, size, timeout_ms, zero_packet_bitmap);

	usb_os_enter_critical();
	stream->user_count--;
	usb_os_exit_critical();

	usbd_uac_count_read_data(copy_len);
	return copy_len;
}

/**
  * @brief  Get the playback gain the host set through the Feature Unit
  * @param  void
  * @retval Gain, 0 (muted) to USBD_UAC_GAIN_UNITY (0 dB)
  */
u32 usbd_uac_playback_get_gain(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	return usbd_uac_get_gain(cdev->playback_volume, cdev->playback_mute);
}

/**
  * @brief  Get the playback volume the host set through the Feature Unit
  * @param  void
  * @retval Volume in 1/256 dB, USBD_UAC_VOLUME_SILENCE for -inf dB
  */
s16 usbd_uac_playback_get_volume(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	return (s16)usbd_uac_volume_to_s32(cdev->playback_volume);
}

/**
  * @brief  Apply the playback mute and volume the host set to PCM read by usbd_uac_playback_dequeue()
  * @param  buf: PCM data in the current playback format
  * @param  len: Data length in bytes
  * @retval void
  */
void usbd_uac_playback_apply_ctrl(u8 *buf, u32 len)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	if (buf == NULL) {
		return;
	}

	usbd_uac_pcm_apply_gain(buf, len, cdev->playback_byte_width, usbd_uac_playback_get_gain());
}

/**
  * @brief  Get UAC read frame cnt
  * @param  void
  * @retval read frame cnt
  */
u32 usbd_uac_playback_get_queued_frames(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->playback_stream);

	return usb_ring_buf_get_count(&(stream->ring));
}

/**
  * @brief  Append a filler node to the OUT ring buffer when the host stops sending data.
  * @note   ISR context (invoked from SOF path).
  */
void usbd_uac_append_filler(usbd_uac_stream_t *stream)
{
	if (usbd_uac_ring_push(stream, NULL, stream->last_packet_len, 0U) != 0U) {
#if USBD_UAC_DEBUG
		stream->filler_overwrite_count++;
#endif
	}
#if USBD_UAC_DEBUG
	stream->filler_count++;
#endif

	usbd_uac_wake_reader(stream);
}

/**
  * @brief  Data received on non-control Out endpoint
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  dev: USB device instance
  * @param  ep_addr: endpoint address
  * @param  len: received length
  * @retval Status
  */
int usbd_uac_handle_ep_data_out(usb_dev_t *dev, u8 ep_addr, u32 len)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->playback_stream);
	usbd_ep_t *playback_ep = &cdev->playback_ep;
	int ret;
	u8 queued = 0U;

	UNUSED(dev);

	/* Return non-zero if EP is not owned by UAC, so composite
	 * dispatcher can continue iterating to the correct sub-function. */
	if (ep_addr != cdev->cfg->playback_ep_addr) {
		return -RTK_ERR_BADARG;
	}

	if (stream->streaming != 0) {
		if (len > stream->max_packet_size) {
			/* Longer than a ring node, which is sized for the widest declared format, refer to
			   usbd_uac_get_playback_max_packet_size(): the host broke its wMaxPacketSize. Drop it rather than queue a
			   truncated packet. */
			USB_DIAG(USB_LAYER_CLASS, USB_EVT_ERR_XFER, ep_addr);
		} else if (len != 0U) { /* A ZLP carries no audio */
			stream->last_packet_len = (u16)len;
			stream->packet_count ++;
			stream->data_count ++;

#if USBD_UAC_DEBUG
			u32 rx_new_tick = usb_os_get_timestamp_us();
			/* 1.5 packet periods: 1500us for a 1ms packet, 185us for a 125us one */
			u32 step = (usbd_uac_get_packets_per_second(cdev->dev->dev_speed) == USBD_UAC_ONE_KHZ) ? 1500U : 185U;
			if ((stream->last_packet_time_us > 0) && ((rx_new_tick - stream->last_packet_time_us) > step)) {
				stream->timeout_count++;
			}
			stream->last_packet_time_us = rx_new_tick;
#endif

			if (usbd_uac_ring_push(stream, stream->dma_buf, len, 1U) != 0U) {
#if USBD_UAC_DEBUG
				stream->overwrite_count++;
#endif
			}
			queued = 1U;
		}
	}

	/* Re-arm before waking the reader. Only fails once the device is no longer ready, the OUT EP then
	   stays NAKing until the next usbd_uac_playback_start() re-arms it: record it, there is nothing to retry in an
	   ISR. The return value only tells the composite dispatcher the EP is owned. */
	playback_ep->xfer_buf = stream->dma_buf;
	playback_ep->xfer_len = stream->max_packet_size;
	ret = usbd_ep_receive(dev, playback_ep);
	if (ret != RTK_SUCCESS) {
		USB_DIAG(USB_LAYER_CLASS, USB_EVT_ERR_XFER, ep_addr);
	}

	if (queued != 0U) {
		usbd_uac_wake_reader(stream);
	}

	return RTK_SUCCESS;
}

/**
  * @brief  USB attach status change
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  dev: USB device instance
  * @param  old_status: USB old attach status
  * @param  status: USB attach status
  * @retval void
  */
void usbd_uac_status_changed(usb_dev_t *dev, u8 old_status, u8 status)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	const usbd_uac_cb_t *cb;

	UNUSED(dev);

	if (status == USBD_ATTACH_STATUS_DETACHED) {
		/* Detach: stop playback and record and wake up the read thread blocked in usbd_uac_playback_dequeue.
		   ISR context here: only rtos_sema_give is allowed (no malloc/sema_take). */
		usbd_uac_playback_stop();
#ifdef CONFIG_USBD_UAC_RECORD
		usbd_uac_record_stop();
#endif
		/* Same lock as usbd_uac_wake_reader(), the semaphore cannot be deleted under the give */
		usb_os_enter_critical();
		if ((cdev->playback_stream.sema_valid != 0U) && (cdev->playback_stream.read_wait_sema != 0U)) {
			rtos_sema_give(cdev->playback_stream.sema);
		}
		usb_os_exit_critical();
	}

	/* cb is released by usbd_uac_deinit(), which may run concurrently with this ISR: read once */
	cb = cdev->cb;
	if ((cb != NULL) && (cb->status_changed != NULL)) {
		cb->status_changed(old_status, status);
	}
}

#ifdef CONFIG_USBD_UAC_RECORD
/**
  * @brief  Open the ISOC IN endpoint of the microphone AS interface
  * @note   Ref USB 2.0 9.4.10: the endpoints of an alternate setting become active on its
  *         SET_INTERFACE, a host may skip SET_CUR on a clock that offers a single rate.
  *         An IN transfer aborted by the re-init never completes, so xfer_state is cleared
  *         in the same critical section the record engine uses to submit.
  * @param  dev: USB device instance
  * @retval Status
  */
int usbd_uac_isoc_in_ep_open(usb_dev_t *dev)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_ep_t *record_ep = &cdev->record_ep;
	u16 mps;
	int ret;

	/* Size the EP from the format the descriptors report, not from the record ring buffer which
	   usbd_uac_record_start() may be rebuilding at the same time */
	mps = usbd_uac_get_record_max_packet_size(dev->dev_speed);

	usb_os_enter_critical();
	usbd_ep_deinit(dev, record_ep);
	record_ep->info.mps = mps;
	/* A failed open leaves the interface on the previous setting, refer to the SET_INTERFACE caller */
	ret = usbd_ep_init(dev, record_ep);
	record_ep->xfer_state = 0U;
	/* Audio queued while the host was not streaming is stale, start the new stream from now. The
	   partly assembled packet is dropped by the producer itself, it may be filling it on another
	   core. is_closing is raised under this lock before the ring is freed, sema_valid is not */
	if ((ret == RTK_SUCCESS) && (cdev->record_stream.is_closing == 0U) && (cdev->record_stream.sema_valid != 0U)) {
		usb_ring_buf_reset(&(cdev->record_stream.ring));
		cdev->record_packetizer.restart = 1U;
	}
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Pop one packet from the record TX ring buffer and transmit it on the ISOC IN endpoint.
  * @note   ISR context (SOF trigger / IN completion retrigger) or task context (usbd_uac_record_queue
  *         kick). Nothing is submitted while the mic streaming setting is not selected, the EP is
  *         then closed. usb_ring_buf_remove_head() returns 0 when the ring buffer is empty, which naturally
  *         results in a ZLP transmit so the endpoint keeps being serviced every interval.
  *         The xfer_state test-and-set, the head pop and the submit run in one critical section, so
  *         the ISR and the record task, possibly on another SMP core, can not both pop the head or
  *         both submit into the busy DMA buffer of the record stream.
  * @param  dev: USB device instance
  * @retval void
  */
void usbd_uac_isoc_in_transmit_next(usb_dev_t *dev)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->record_stream);
	usbd_ep_t *record_ep = &cdev->record_ep;
	u32 len;

	usb_os_enter_critical();

	/* streaming is cleared under this lock before the ring is released, refer to
	   usbd_uac_stream_deinit(), so it is tested again here */
	if ((record_ep->xfer_state == 0U) && (stream->streaming != 0U) && (cdev->record_alt_setting != 0U)) {
		len = usb_ring_buf_remove_head(&(stream->ring), stream->dma_buf, stream->max_packet_size, NULL);

		record_ep->xfer_state = 1U;
		record_ep->xfer_buf = stream->dma_buf;
		record_ep->xfer_len = (u16)len;
		/* On failure no completion IRQ fires to clear xfer_state; clear it here. */
		if (usbd_ep_transmit(dev, record_ep) != RTK_SUCCESS) {
			record_ep->xfer_state = 0U;
		}
	}

	usb_os_exit_critical();
}

#endif /* CONFIG_USBD_UAC_RECORD */

#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
/**
  * @brief  Open the feedback ISOC IN endpoint on entering a playback streaming setting
  * @note   ISR context (SET_INTERFACE). Ref USB 2.0 9.4.10: the endpoints of an alternate setting
  *         become active on its SET_INTERFACE. The first feedback goes out on the next SOF.
  * @param  dev: USB device instance
  * @retval Status
  */
int usbd_uac_playback_feedback_open(usb_dev_t *dev)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_ep_t *ep = &(cdev->playback_feedback_ep);
	int ret;

	usb_os_enter_critical();
	usbd_ep_deinit(dev, ep);
	ep->info.binterval = usbd_uac_get_playback_feedback_binterval(dev->dev_speed);
	ep->info.mps = (dev->dev_speed == USB_SPEED_HIGH) ? USBD_UAC_HS_FEEDBACK_LEN : USBD_UAC_FS_FEEDBACK_LEN;
	ret = usbd_ep_init(dev, ep);
	/* An IN transfer aborted by the re-init never completes */
	ep->xfer_state = 0U;
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Close the feedback ISOC IN endpoint
  * @note   ISR context (SET_INTERFACE alt 0, clear_config()), or under the USB critical section.
  * @param  dev: USB device instance
  * @retval void
  */
void usbd_uac_playback_feedback_close(usb_dev_t *dev)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;

	usb_os_enter_critical();
	usbd_ep_deinit(dev, &(cdev->playback_feedback_ep));
	/* The aborted IN transfer never completes */
	cdev->playback_feedback_ep.xfer_state = 0U;
	usb_os_exit_critical();
}

/**
  * @brief  Submit the next feedback packet if the feedback endpoint is idle
  * @note   ISR context, from the SOF of every ms while a playback streaming setting is selected.
  *         Ref USB 2.0 5.12.4.2: 10.14 frames per frame in 3 bytes at Full Speed, 16.16 frames per
  *         microframe in 4 bytes at High Speed, both little endian. The packet holds the value of
  *         the moment it is queued, the host polls it at the feedback bInterval.
  * @param  dev: USB device instance
  * @retval void
  */
void usbd_uac_playback_feedback_transmit(usb_dev_t *dev)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_ep_t *ep = &(cdev->playback_feedback_ep);
	u32 value;
	int ret;
	u8 len;

	usb_os_enter_critical();
	if ((ep->xfer_state == 0U) && (cdev->playback_alt_setting != 0U) && (cdev->playback_feedback_buf != NULL)) {
		value = usbd_uac_playback_feedback_value(cdev);
		if (dev->dev_speed == USB_SPEED_HIGH) {
			value /= USBD_UAC_HS_MICROFRAMES_PER_MS;
			len = USBD_UAC_HS_FEEDBACK_LEN;
		} else {
			value >>= USBD_UAC_FS_FEEDBACK_SHIFT;
			len = USBD_UAC_FS_FEEDBACK_LEN;
		}
		cdev->playback_feedback_buf[0] = (u8)(value & 0xFFU);
		cdev->playback_feedback_buf[1] = (u8)((value >> 8) & 0xFFU);
		cdev->playback_feedback_buf[2] = (u8)((value >> 16) & 0xFFU);
		cdev->playback_feedback_buf[3] = (u8)((value >> 24) & 0xFFU);

		ep->xfer_state = 1U;
		ep->xfer_buf = cdev->playback_feedback_buf;
		ep->xfer_len = len;
		/* On failure no completion IRQ fires to clear xfer_state; clear it here. */
		ret = usbd_ep_transmit(dev, ep);
		if (ret != RTK_SUCCESS) {
			ep->xfer_state = 0U;
		}
	}
	usb_os_exit_critical();
}
#endif /* CONFIG_USBD_UAC_PLAYBACK_FEEDBACK */

#if defined(CONFIG_USBD_UAC_RECORD) || defined(CONFIG_USBD_UAC_PLAYBACK_FEEDBACK)
/**
  * @brief  Data sent on non-control IN endpoint
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  dev: USB device instance
  * @param  ep_addr: endpoint address
  * @param  status: Transfer status
  * @retval Status
  */
int usbd_uac_handle_ep_data_in(usb_dev_t *dev, u8 ep_addr, int status)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	int ret = -RTK_ERR_BADARG;

#ifndef CONFIG_USBD_UAC_RECORD
	UNUSED(dev);
#endif

	/* Return non-zero if EP is not owned by UAC, so composite dispatcher can continue iterating
	   to the correct sub-function. A shared DFIFO SoC never builds both IN endpoints, refer to
	   usbd_uac.h, so their addresses may be equal. */
#ifdef CONFIG_USBD_UAC_RECORD
	if (ep_addr == cdev->cfg->record_ep_addr) {
		if (status != RTK_SUCCESS) {
			USB_DIAG(USB_LAYER_CLASS, USB_EVT_ERR_XFER, ep_addr);
		}
		usbd_uac_isoc_in_transmit_complete(dev);
		ret = RTK_SUCCESS;
	}
#endif
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
	if (ep_addr == cdev->cfg->playback_feedback_ep_addr) {
		if (status != RTK_SUCCESS) {
			USB_DIAG(USB_LAYER_CLASS, USB_EVT_ERR_XFER, ep_addr);
		}
		/* The next feedback goes out on the SOF of the next ms */
		cdev->playback_feedback_ep.xfer_state = 0U;
		ret = RTK_SUCCESS;
	}
#endif

	return ret;
}
#endif

#ifdef CONFIG_USBD_COMPOSITE
/**
  * @brief  Initialize the UAC class as part of a composite device
  * @param  cb: Callback functions for audio events
  * @param  cfg: Class configuration
  * @retval Status
  */
int usbd_composite_uac_init(const usbd_uac_cb_t *cb, const usbd_uac_config_t *cfg)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	int ret;

	ret = usbd_uac_private_init(cb, cfg);
	if (ret == RTK_SUCCESS) {
		cdev->from_composite = 1;
		ret = usbd_composite_class_register(&usbd_uac_driver);
		if (ret != RTK_SUCCESS) {
			/* private_init completed, so deinit is its exact reverse. from_composite is
			   already 1, so the unregister inside is a no-op for an unregistered driver. */
			usbd_uac_deinit();
		}
	}
	return ret;
}
#endif

/**
  * @brief  Initialize the UAC class as a standalone device
  * @param  cb: Callback functions for audio events
  * @param  cfg: Class configuration
  * @retval Status
  */
int usbd_uac_init(const usbd_uac_cb_t *cb, const usbd_uac_config_t *cfg)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	int ret;

	ret = usbd_uac_private_init(cb, cfg);
	if (ret == RTK_SUCCESS) {
		cdev->from_composite = 0;
		ret = usbd_class_register(&usbd_uac_driver);
		if (ret != RTK_SUCCESS) {
			/* private_init completed, so deinit is its exact reverse, as on the composite path */
			usbd_uac_deinit();
		}
	}
	return ret;
}

/**
  * @brief  DeInitialize UAC device
  * @param  void
  * @retval None
  */
void usbd_uac_deinit(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	int ret;

	/* Leave the core before anything is torn down. Composite: refused until
	   usbd_composite_deinit() has blocked the ISR and cleared the configuration of every
	   function. Standalone: refused in interrupt context. Either way nothing is released when
	   refused, and once accepted no class callback runs any more and every endpoint of this
	   class is deinitialized: ref USB 2.0 9.4.7, the transfers still pending are aborted. */
#ifdef CONFIG_USBD_COMPOSITE
	if (cdev->from_composite != 0U) {
		ret = usbd_composite_class_unregister(&usbd_uac_driver);
	} else
#endif
	{
		ret = usbd_class_unregister();
	}
	if (ret != RTK_SUCCESS) {
		return;
	}

#if USBD_UAC_DEBUG
	cdev->dump_thread_running = 0;
#endif

#ifdef CONFIG_USBD_UAC_RECORD
	usbd_uac_stream_deinit(&(cdev->record_stream));
#endif
	usbd_uac_stream_deinit(&(cdev->playback_stream));

	/* Unregistered above: no class callback can run afterwards, so dropping the pending
	   control request here cannot race an EP0 OUT completion in ISR context, and no endpoint
	   is armed with the DMA buffers any more. */
	cdev->ctrl_req_pending = 0U;
	usbd_uac_dma_buf_free();

	if (cdev->cb != NULL) {
		if (cdev->cb->deinit != NULL) {
			cdev->cb->deinit();
		}
		cdev->cb = NULL;
	}
}

/**
  * @brief  Return the current OUT ring buffer occupancy expressed in microseconds
  *         of audio at the negotiated bInterval. Callers use this to pace playback
  *         and detect underruns.
  */
u32 usbd_uac_playback_get_queued_time_us(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->playback_stream);
	u8 speed = (cdev->dev != NULL) ? cdev->dev->dev_speed : (u8)USB_SPEED_FULL;
	/* One node holds the packet of one packet period, refer to usbd_uac_get_packets_per_second() */
	u32 base_us = (USBD_UAC_ONE_KHZ * USBD_UAC_ONE_KHZ) / usbd_uac_get_packets_per_second(speed);

	return (u32)usb_ring_buf_get_count(&(stream->ring)) * base_us;
}

#ifdef CONFIG_USBD_UAC_RECORD
/**
  * @brief  Transmit UAC data
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval len on success, -RTK_ERR_BADARG or -RTK_ERR_IO on failure, refer to usbd_uac.h
  */
int usbd_uac_record_queue(const u8 *buf, u32 len)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usb_dev_t *dev = cdev->dev;
	usbd_uac_stream_t *stream = &(cdev->record_stream);
	usbd_uac_record_packetizer_t *packetizer = &(cdev->record_packetizer);
	u32 off = 0U;
	u32 chunk;
	u8 restart;

	if (((buf == NULL) && (len != 0U)) || (len > USBD_UAC_WRITE_LEN_MAX)) {
		return -RTK_ERR_BADARG;
	}

	if (dev == NULL || dev->is_ready == 0) {
		return -RTK_ERR_IO;
	}

	/* Counted under the same lock the buffer teardown closes the gate with, so the teardown
	   either sees this caller or this caller sees is_closing: never both missed */
	usb_os_enter_critical();
	if ((stream->is_closing != 0U) || (stream->sema_valid == 0U) || (stream->streaming == 0U)) {
		usb_os_exit_critical();
		return -RTK_ERR_IO;
	}
	stream->user_count++;
	restart = packetizer->restart;
	packetizer->restart = 0U;
	usb_os_exit_critical();

	/* A restart asked by usbd_uac_record_start() or the host entering the streaming setting drops
	   the partly assembled packet. Done here, by the single producer, so that nothing rewrites
	   fill/target under the copy below */
	if (restart != 0U) {
		usbd_uac_record_packetizer_reset();
	}

	/* The open gate implies a sized packetizer, refer to usbd_uac_stream_init(). Its target is
	   never 0: the record rate is 8kHz or above, one frame per microframe */
	/* Cut the stream into packets of the nominal size of each (micro)frame, any length is accepted
	   and nothing is truncated: a tail shorter than a packet waits in the packetizer for the next
	   call. Both ring operations are serialized with the ISR, which pops the head and retriggers
	   the IN EP. A ring full of unsent packets drops its oldest one, which is the expected overrun
	   handling of a live stream. */
	while (off < len) {
		chunk = MIN(len - off, (u32)packetizer->target - packetizer->fill);
		usb_os_memcpy((void *)(packetizer->buf + packetizer->fill), (const void *)(buf + off), chunk);
		packetizer->fill = (u16)(packetizer->fill + chunk);
		off += chunk;

		if (packetizer->fill == packetizer->target) {
			/* A whole packet is frame aligned, so no sample is split */
			usbd_uac_pcm_apply_gain(packetizer->buf, packetizer->fill, USBD_UAC_RECORD_BYTE_WIDTH, usbd_uac_get_gain(cdev->record_volume, cdev->record_mute));
			if (usbd_uac_ring_push(stream, packetizer->buf, packetizer->fill, 1U) != 0U) {
				RTK_LOGS(TAG, RTK_LOG_DEBUG, "EP%02x TX drop\n", cdev->cfg->record_ep_addr);
			}
			usbd_uac_record_packetizer_next();
		}
	}
	usbd_uac_isoc_in_transmit_next(dev);

	usb_os_enter_critical();
	stream->user_count--;
	usb_os_exit_critical();

	return (int)len;
}

/**
  * @brief  Size the record ring for the connection speed, then start the record (microphone) stream
  * @param  void
  * @retval Status
  */
int usbd_uac_record_start(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
	usbd_uac_stream_t *stream = &(cdev->record_stream);
	int ret;
#if USBD_UAC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC record start\n");
#endif

	/* Same precondition as usbd_uac_playback_start(): attached, so that the speed is known */
	if ((cdev->cfg == NULL) || (cdev->dev == NULL)) {
		return -RTK_ERR_IO;
	}

	/* Stopped until the ring is reset below */
	stream->streaming = 0;

	/* Allocates the ring and the packetizer on the first call only, refer to usbd_uac_stream_init() */
	ret = usbd_uac_stream_init(stream, cdev->dev->dev_speed);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* Published as one unit: the record engine on the other core must not see streaming set
	   before the ring reset, nor pop the ring while it is reset */
	usb_os_enter_critical();
	usb_ring_buf_reset(&(stream->ring));
	/* The producer drops its partly assembled packet on its next call, refer to usbd_uac_record_queue() */
	cdev->record_packetizer.restart = 1U;
	stream->sof_count = 0;
	stream->data_count = 0;
	stream->packet_count = 0;
	stream->streaming = 1;
	usb_os_exit_critical();

	return RTK_SUCCESS;
}

/**
  * @brief  Stop UAC device record (microphone)
  * @param  void
  * @retval void
  */
void usbd_uac_record_stop(void)
{
	usbd_uac_dev_t *cdev = &usbd_uac_dev;
#if USBD_UAC_DEBUG
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC record stop\n");
#endif
	cdev->record_stream.streaming = 0;
}
#else
/**
  * @brief  Transmit UAC data
  * @note   Playback only build: no ISOC IN interface, enable CONFIG_USBD_UAC_RECORD to record.
  * @param  buf: Data buffer
  * @param  len: Data length
  * @retval -RTK_ERR_IO
  */
int usbd_uac_record_queue(const u8 *buf, u32 len)
{
	UNUSED(buf);
	UNUSED(len);

	return -RTK_ERR_IO;
}

/**
  * @brief  Start UAC device record (microphone)
  * @note   Playback only build, refer to usbd_uac_record_queue().
  * @param  void
  * @retval -RTK_ERR_IO
  */
int usbd_uac_record_start(void)
{
	return -RTK_ERR_IO;
}

/**
  * @brief  Stop UAC device record (microphone)
  * @note   Playback only build: nothing to stop.
  * @param  void
  * @retval void
  */
void usbd_uac_record_stop(void)
{
}
#endif /* CONFIG_USBD_UAC_RECORD */
