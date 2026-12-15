/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_uvc.h"
#include "usbh_uvc_class.h"
#include "usbh_uvc_stream.h"
#include "usbh_uvc_parse.h"

/* Private defines -----------------------------------------------------------*/

#define USBH_UVC_PAYLOAD_HEADER_MIN_LEN     (2U)   /**< Minimum valid UVC payload header length in bytes. */
#define USBH_UVC_DEBUG_LOOP_TIME_MS         (2000U)
#define USBH_UVC_URB_FLUSH_TIMEOUT_MS       (1U)   /* ms: flush residual URBs below watermark */
#define USBH_UVC_COMBINE_EXIT_WARN_MS       (5000U) /* ms: warn period while waiting for the combine thread to leave */
#define USBH_UVC_GET_FRAME_EXIT_WARN_MS     (5000U) /* ms: warn period while waiting for get_frame/put_frame to leave */

/* Owner of the core-driven ISOC IN xfer of a stream, see usbh_uvc_stream_xfer_kick() */
#define USBH_UVC_XFER_IDLE                  (0U)   /* No xfer bound, a task may start the stream */
#define USBH_UVC_XFER_KICK                  (1U)   /* A task is starting the stream */
#define USBH_UVC_XFER_ISR                   (2U)   /* The completion keeps the stream going */

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

#if (USBH_UVC_USE_HW == 0)
static int usbh_uvc_usb_status_check(void);
static void usbh_uvc_combine_thread(void *param);
static void usbh_uvc_combine_thread_deinit(usbh_uvc_stream_t *stream);
static int usbh_uvc_combine_thread_init(usbh_uvc_stream_t *stream);
static usbh_uvc_frame_t *usbh_uvc_next_frame_buffer(usbh_uvc_stream_t *stream, usbh_uvc_frame_t *buf);
static void usbh_uvc_combine_urb(usbh_uvc_stream_t *stream, usbh_uvc_urb_t *urb);
static void usbh_uvc_stream_isoc_in_done(usb_host_t *host, usbh_xfer_t *xfer);
static bool usbh_uvc_stream_xfer_claim(usbh_uvc_stream_t *stream);
static int usbh_uvc_stream_xfer_kick(usbh_uvc_stream_t *stream);
static void usbh_uvc_stream_xfer_stop(usbh_uvc_stream_t *stream);
static void usbh_uvc_stream_pause_combine(usbh_uvc_stream_t *stream);
#if USBH_UVC_DEBUG
static void usbh_uvc_dump_simple(usbh_uvc_stream_t *stream);
#endif
#endif

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UVC";

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

static inline void usbh_uvc_reset_frame(usbh_uvc_frame_t *frame)
{
	if (frame != NULL) {
		frame->err = 0;
		frame->byteused = 0;
		frame->timestamp = 0;
	}
}

#if (USBH_UVC_USE_HW == 0)
/**
  * @brief	Check uvc usb status
  * @param	None
  * @retval None
  */
static int usbh_uvc_usb_status_check(void)
{
	usbh_uvc_host_t *uvc = &uvc_host;

	if (usbh_uvc_class_dev_is_configured(uvc)) {
		return RTK_SUCCESS;
	}

	return -RTK_ERR_BUSY;
}

#if USBH_UVC_DEBUG
/**
  * @brief  Dump UVC SW status.
  */
static void usbh_uvc_sw_status_dump(void)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	u32 head;
	u32 tail;
	u32 ring_used;
	u8 freecnt = 0U;
	u8 flycnt = 0U;
	u8 readycnt = 0U;
	u8 i;
	u8 own;

	if ((usbh_uvc_usb_status_check() == RTK_SUCCESS)) {
		if ((uvc != NULL) && (uvc->host != NULL)) {
			usbh_uvc_stream_t *stream = &uvc->stream[0];
			if (stream->stream_state == UVC_STREAM_ACTIVE) {
				for (i = 0U; i < USBH_UVC_URB_NUMS; i++) {
					own = stream->urb[i]->owner;
					if (own == 0U) {
						freecnt++;
					} else if (own == 1U) {
						flycnt++;
					} else {
						readycnt++;
					}
				}
				head = stream->urb_head;
				tail = stream->cur_urb;
				ring_used = (tail - head + USBH_UVC_URB_NUMS) % USBH_UVC_URB_NUMS;
				usbh_uvc_dump_simple(stream);
				RTK_LOGS(NOTAG, RTK_LOG_INFO,
						 "urb cost=%d own[%d/%d/%d] ring h=%d t=%d used=%d reuse=%d\n",
						 uvc->max_combine_cost_us, freecnt, flycnt, readycnt,
						 head, tail, ring_used, stream->reuse_cnt);
				RTK_LOGS(NOTAG, RTK_LOG_INFO,
						 "batch cnt=%d drain=%d us mcpy=%d pub=%d us hold=%d ms\n",
						 uvc->max_batch_cnt, uvc->max_batch_drain_us,
						 uvc->max_memcpy_cost_us, uvc->max_publish_cost_us,
						 uvc->max_hold_frame_ms);
				RTK_LOGS(NOTAG, RTK_LOG_INFO,
						 "frm rx=%d err=%d trunc=%d drop=%d nobuf[dec=%d foi=%d eof=%d next=%d]\n",
						 stream->rx_frame_cnt, stream->err_frame_cnt, stream->trunc_frame_cnt, stream->drop_frame_cnt,
						 stream->dec_no_buf_cnt, stream->foi_no_buf_cnt,
						 stream->eof_no_buf_cnt, stream->next_no_buf_cnt);
				RTK_LOGS(NOTAG, RTK_LOG_INFO,
						 "isoc rx[s=%d d=%d e=%d r=%d] empty=%d busy=%d\n",
						 uvc->isoc_rx_start_cnt, uvc->isoc_rx_done_cnt,
						 uvc->isoc_rx_err_cnt, uvc->isoc_rx_resume_cnt,
						 uvc->isoc_in_empty_cnt, stream->xfer_busy);

			}
		}
	}
}

/**
  * @brief  sw uvc status dump thread.
  * @param  param: Pointer to parameters.
  * @retval None.
  */
void usbh_uvc_sw_status_dump_thread(void *param)
{
	usbh_uvc_host_t *uvc = &uvc_host;

	UNUSED(param);

	uvc->sw_dump_task_alive = 1U;

	while (uvc->sw_dump_task_exit != 1U) { // Loop while NOT exit
		usbh_uvc_sw_status_dump();

		if (uvc->sw_dump_task_exit == 1U) {
			break;
		}
		usb_os_sleep_ms(USBH_UVC_DEBUG_LOOP_TIME_MS);
	}

	uvc->sw_dump_task_alive = 0U;
	rtos_task_delete(NULL);
}

static const char *usbh_uvc_frame_state_str(usbh_uvc_frame_state_t state)
{
	switch (state) {
	case UVC_FRAME_INIT:
		return "INIT";
	case UVC_FRAME_FLYING:
		return "FLYING";
	case UVC_FRAME_READY:
		return "READY";
	case UVC_FRAME_INUSE:
		return "USING";
	default:
		return "UNKNOWN";
	}
}

static u8 usbh_uvc_list_len(struct list_head *head)
{
	struct list_head *pos;
	u8 n = 0;

	list_for_each(pos, head) {
		n++;
	}
	return n;
}

static u8 usbh_uvc_in_list(struct list_head *node, struct list_head *head)
{
	struct list_head *pos;
	list_for_each(pos, head) {
		if (pos == node) {
			return 1;
		}
	}
	return 0;
}

static void usbh_uvc_dump_simple(usbh_uvc_stream_t *stream)
{
	usbh_uvc_frame_t *frame = NULL;
	u8 empty_len = usbh_uvc_list_len(&stream->frame_empty);
	u8 ready_len = usbh_uvc_list_len(&stream->frame_chain);
	u8 i;
	u8 in_empty;
	u8 in_ready;

	RTK_LOGS(TAG, RTK_LOG_INFO, "e=%d r=%d t=%d\n",
			 empty_len, ready_len, USBH_UVC_VIDEO_FRAME_NUMS);

	for (i = 0; i < USBH_UVC_VIDEO_FRAME_NUMS; i++) {
		frame = &stream->frame_buffer[i];

		in_empty = usbh_uvc_in_list(&frame->list, &stream->frame_empty);
		in_ready = usbh_uvc_in_list(&frame->list, &stream->frame_chain);

		RTK_LOGS(TAG, RTK_LOG_INFO,
				 "i=%d s=%s in_e=%d in_c=%d used=%u err=%u ts=%u\n",
				 i, usbh_uvc_frame_state_str(frame->state),
				 in_empty ? 1U : 0U,
				 in_ready ? 1U : 0U,
				 frame->byteused, frame->err, frame->timestamp);
	}
}
#endif// debug end
/**
  * @brief	Config uvc urb buffer
  * @param	stream: uvc stream interface
  * @retval None
  */
static int usbh_uvc_set_urb(usbh_uvc_stream_t *stream)
{
	u32 i;
	u32 j;
	u32 max_pkt_size;
	u32 pkt_cnt;
	u32 pkt_stride;
	u32 k;

	max_pkt_size = stream->cur_setting.xfer_len;
	if (max_pkt_size == 0U) {
		return -RTK_ERR_BADARG;
	}

	/* An IN transfer reserves whole packets, each adjusted to the DWORD boundary, so a slot
	 * holds that window, refer to usb_get_dma_len(); it equals xfer_len for a DWORD aligned MPS */
	pkt_stride = CACHE_LINE_ALIGNMENT(usb_get_dma_len(max_pkt_size, stream->cur_setting.pipe.ep_mps));
	pkt_cnt = USBH_UVC_URB_PACKET_NUM; /* single mps packet per URB slot */

	/*init urb*/
	stream->urb_buffer_size = pkt_cnt * pkt_stride;
	stream->urb_buffer = (u8 *)usb_os_malloc(USBH_UVC_URB_NUMS * stream->urb_buffer_size);
	if (stream->urb_buffer == NULL) {
		return -RTK_ERR_NOMEM;
	}

	for (i = 0U; i < USBH_UVC_URB_NUMS; i ++) {
		stream->urb[i] = (usbh_uvc_urb_t *)usb_os_malloc(sizeof(usbh_uvc_urb_t));
		if (stream->urb[i] == NULL) {

			k = i;
			while (k > 0U) {
				k--;
				usb_os_mfree((void *)stream->urb[k]);
				stream->urb[k] = NULL;
			}

			usb_os_mfree((void *)stream->urb_buffer);
			stream->urb_buffer = NULL;
			return -RTK_ERR_NOMEM;
		}
		stream->urb[i]->addr = stream->urb_buffer + (i * stream->urb_buffer_size);
		stream->urb[i]->packet_num = pkt_cnt;
		stream->urb[i]->index = i;

		for (j = 0U; j < pkt_cnt; j ++) {
			stream->urb[i]->packet_info[j].length = max_pkt_size;
			stream->urb[i]->packet_info[j].offset = j * pkt_stride;
		}
	}

	stream->cur_urb = 0U;
	stream->urb_head = 0U;
	stream->cur_packet = 0U;

	return RTK_SUCCESS;
}

/**
  * @brief	Reset uvc urb buffer
  * @param	stream: uvc stream interface
  * @retval None
  */
static void usbh_uvc_reset_urb(usbh_uvc_stream_t *stream)
{
	u8 i;

	for (i = 0U; i < USBH_UVC_URB_NUMS; i++) {
		if (stream->urb[i] != NULL) {
			stream->urb[i]->addr = NULL;
			stream->urb[i]->packet_num = 0U;
			stream->urb[i]->index = 0U;
#if USBH_UVC_DEBUG
			stream->urb[i]->owner = 0U;
#endif
			usb_os_mfree((void *)stream->urb[i]);
			stream->urb[i] = NULL;
		}
	}

	usb_os_mfree((void *)stream->urb_buffer);
	stream->urb_buffer = NULL;
	stream->urb_buffer_size = 0U;
}

/**
  * @brief	Hand off a completed URB slot to the combine thread via the SPSC ring.
  *           Called from ISR context. Non-blocking: if the ring is full, the
  *           current slot is reused (newest packet dropped) and NULL is returned.
  * @param	stream: uvc stream interface
  * @param	urb: the just-completed URB (== stream->urb[cur_urb])
  * @retval Next URB slot to fill (urb[new tail]), or NULL to reuse current slot
  */
static usbh_uvc_urb_t *usbh_uvc_urb_complete(usbh_uvc_stream_t *stream, usbh_uvc_urb_t *urb)
{
	u8 new_tail;
	u8 head;
	u8 ready_count;
#if USBH_UVC_DEBUG == 0
	UNUSED(urb);
#endif
	if (usbh_uvc_usb_status_check() != RTK_SUCCESS) {
		return NULL;
	}

	if ((stream->is_resource_safe == 0U) || (stream->complete_flag == 0U)) {
		return NULL;
	}

	if (stream->urb_ready_sema == NULL) {
		return NULL;
	}

	/* SPSC full check: ring is full when advancing tail would collide with head */
	new_tail = (stream->cur_urb + 1U) % USBH_UVC_URB_NUMS;
	head = stream->urb_head; /* single consumer: safe plain read */

	if (new_tail == head) {
#if USBH_UVC_DEBUG
		/* Ring full — drop incoming packet, caller will reuse current slot */
		usbh_uvc_host_t *uvc = &uvc_host;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Rx ring full, cost=%d urb=%d pkt=%d reuse=%d\n",
				 uvc->max_combine_cost_us, stream->cur_urb, stream->cur_packet, stream->reuse_cnt);
#endif
		return NULL;
	}

#if USBH_UVC_DEBUG
	/* Commit: mark current slot data-ready, advance SPSC tail */
	urb->owner = 2U; /* data ready */
#endif
	stream->cur_urb = new_tail;

	/* ready_count = filled slots in ring after this commit */
	ready_count = (new_tail - head + USBH_UVC_URB_NUMS) % USBH_UVC_URB_NUMS;

	/* Wake combine thread only at watermark (amortise OS overhead) */
	if (ready_count >= USBH_UVC_URB_WATERMARK) {
		usb_os_sema_give(stream->urb_ready_sema);
	}

	/* Return the new in-flight slot to the ISR */
#if USBH_UVC_DEBUG
	stream->urb[new_tail]->owner = 1U; /* in-flight */
#endif
	return stream->urb[new_tail];
}

/**
  * @brief	UVC combine thread
  * @param	param: task parameter
  * @retval None
  */
static void usbh_uvc_combine_thread(void *param)
{
	usbh_uvc_stream_t *stream = (usbh_uvc_stream_t *)param;
	usbh_uvc_urb_t *urb_tmp = NULL;
#if USBH_UVC_DEBUG
	usbh_uvc_host_t *uvc = &uvc_host;
	u32 batch_us;
	u32 batch_cnt;
	u32 coms_ts;
	u32 cost;
	u32 batch_elapsed_us;
#endif

	stream->complete_on = 1U;
	while (stream->complete_on == 1U) {
		if (stream->is_resource_safe == 0U) {
			/* Paused during URB free/alloc (format switch). Keep the
			 * thread alive; only complete_on==0 tears it down. */
			usb_os_sleep_ms(2U);
			continue;
		}

		if (usbh_uvc_usb_status_check() != RTK_SUCCESS) {
			usb_os_sleep_ms(1U);
			continue;
		}

		/* Block until watermark hit or flush-timeout; both paths fall through to drain */
		usb_os_sema_take(stream->urb_ready_sema, USBH_UVC_URB_FLUSH_TIMEOUT_MS);
		if (stream->complete_on == 0U) {
			/* real teardown */
			break;
		}

		/* Handshake with usbh_uvc_stream_pause_combine(): publish busy before reading the gate,
		 * so that either this batch sees the pause and skips, or the pauser waits for it */
		stream->combine_busy = 1U;
		usb_os_mem_sync();
		if (stream->is_resource_safe == 0U) {
			/* paused mid-realloc, not teardown */
			stream->combine_busy = 0U;
			continue;
		}

		/* A completion whose resubmit failed, e.g. while the port was being suspended, or that found the
		 * device not ready left the stream with no xfer: start it again, a no-op for a running stream */
#if USBH_UVC_DEBUG
		if ((stream->xfer_busy == USBH_UVC_XFER_IDLE) && (stream->next_xfer != 0U)) {
			uvc->isoc_rx_resume_cnt++;
		}
#endif
		if (usbh_uvc_stream_xfer_kick(stream) != RTK_SUCCESS) {
			/* Tried again on the next wakeup */
		}
#if USBH_UVC_DEBUG
		batch_us = usb_os_get_timestamp_us();
		batch_cnt = 0U;
#endif

		/* Batch-drain: consume all ready URB slots in one shot */
		while ((stream->urb_head != stream->cur_urb) && (stream->is_resource_safe == 1U)) {
			urb_tmp = stream->urb[stream->urb_head];
#if USBH_UVC_DEBUG
			coms_ts = usb_os_get_timestamp_us();
#endif
			usbh_uvc_combine_urb(stream, urb_tmp);

#if USBH_UVC_DEBUG
			cost = usb_os_get_timestamp_us() - coms_ts;
			if (cost > uvc->max_combine_cost_us) {
				uvc->max_combine_cost_us = cost;
			}
			batch_cnt++;

			urb_tmp->owner = 0U; /* free */
#endif

			stream->urb_head = (stream->urb_head + 1U) % USBH_UVC_URB_NUMS;
		}

		/* Every URB and frame access of this batch is done before the pauser may go on */
		usb_os_mem_sync();
		stream->combine_busy = 0U;

#if USBH_UVC_DEBUG
		batch_elapsed_us = usb_os_get_timestamp_us() - batch_us;
		if (batch_elapsed_us > uvc->max_batch_drain_us) {
			uvc->max_batch_drain_us = batch_elapsed_us;
		}
		if (batch_cnt > uvc->max_batch_cnt) {
			uvc->max_batch_cnt = batch_cnt;
		}
#endif
	}

	stream->combine_task = NULL;
	rtos_task_delete(NULL);
}

/**
  * @brief	Deinit UVC combine thread
  * @param	stream: uvc stream interface
  * @retval None
  */
static void usbh_uvc_combine_thread_deinit(usbh_uvc_stream_t *stream)
{
	stream->complete_flag = 0U;
	stream->complete_on = 0U;
	stream->is_resource_safe = 0U;

	if (stream->urb_ready_sema != NULL) {
		usb_os_sema_give(stream->urb_ready_sema);
	}
}

/**
  * @brief	Free UVC combine thread resources
  * @param	stream: uvc stream interface
  * @retval None
  */
static void usbh_uvc_free_combine_resources(usbh_uvc_stream_t *stream)
{
	u32 wait_ms = 0U;

	/* No upper bound: the thread still takes urb_ready_sema until it leaves, deleting it
	   earlier is a use-after-free */
	while (stream->combine_task != NULL) {
		usb_os_sleep_ms(10U);
		wait_ms += 10U;
		if (wait_ms >= USBH_UVC_COMBINE_EXIT_WARN_MS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Wait combine exit\n");
			wait_ms = 0U;
		}
	}

	if (stream->urb_ready_sema != NULL) {
		usb_os_sema_delete(stream->urb_ready_sema);
		stream->urb_ready_sema = NULL;
	}
}

/**
  * @brief	Init UVC combine thread
  * @param	stream: uvc stream interface
  * @retval Status
  */
static int usbh_uvc_combine_thread_init(usbh_uvc_stream_t *stream)
{
	if (usb_os_sema_create(&stream->urb_ready_sema) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Fail to create urb ready sema\n");
		return -RTK_ERR_NOMEM;
	}
	if (rtos_task_create(&stream->combine_task, "usbh_uvc_combine_thread", usbh_uvc_combine_thread, (void *)stream, USBH_UVC_COMBINE_TASK_STACK,
						 USBH_UVC_COMBINE_TASK_PRIORITY) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Fail to create combine task\n");
		usb_os_sema_delete(stream->urb_ready_sema);
		stream->urb_ready_sema = NULL;
		return -RTK_ERR_NOMEM;
	}

	stream->complete_flag = 1U;
	return RTK_SUCCESS;
}

/**
  * @brief	Discard the oldest frame in the frame_chain queue to reclaim a free buffer
  * @param	stream: uvc stream interface
  * @retval true: Successfully dropped the oldest ready frame and moved it to the frame_empty queue;
  *         false: frame_chain queue is empty or reclaim failed; no frame was discarded
  */
static int usbh_uvc_discard_oldest_frame(usbh_uvc_stream_t *stream)
{
	usbh_uvc_frame_t *target = NULL;
	usbh_uvc_frame_t *n = NULL;
	int ret = RTK_SUCCESS;

	if (list_empty(&stream->frame_chain)) {
		// Chain is empty, nothing to discard.
		return -RTK_ERR_IO;
	}

	/* Iterate through the frame_chain safely to find a victim */
	list_for_each_entry_safe(target, n, &stream->frame_chain, list, usbh_uvc_frame_t) {

		/* Critical Check: Skip frames that are currently transferring or held by user app */
		if ((target->state == UVC_FRAME_FLYING) || (target->state == UVC_FRAME_INUSE)) {
			continue;
		}

		/* Found 'target' is the oldest discardable frame. */
		/* Remove from ready chain */
		list_del_init(&target->list);
		usb_os_sema_take(stream->frame_sema, 0);
		/* Reset state and move to empty pool */
		usbh_uvc_reset_frame(target);
		target->state = UVC_FRAME_INIT;
		list_add_tail(&target->list, &stream->frame_empty);
#if USBH_UVC_DEBUG
		stream->drop_frame_cnt++;
#endif
		return ret;
	}

	return -RTK_ERR_IO;
}

/**
  * @brief	Get next frame buffer to fill video data
  * @param	stream: uvc stream interface
  * @param  buf: the frame which has been filled
  * @retval Pointer of next frame buffer to be filled
  */
static usbh_uvc_frame_t *usbh_uvc_next_frame_buffer(usbh_uvc_stream_t *stream, usbh_uvc_frame_t *buf)
{
	usbh_uvc_frame_t *frame_buffer;
	u8 notify_app = 0U;

	if (buf == NULL) {
		return NULL;
	}

	/* The lock gives up at once while the OS cannot switch tasks (PMU suspend, critical
	 * section). The lists are not touched then: this frame is dropped and its buffer kept
	 * for the next one, so no buffer leaves the pool. */
	if (usb_os_lock(stream->frame_mutex) != RTK_SUCCESS) {
		usbh_uvc_reset_frame(buf);
#if USBH_UVC_DEBUG
		stream->drop_frame_cnt++;
#endif
		return buf;
	}

	// handle current frame
	if ((buf->err == 1U) || (buf->byteused == 0U)) {
		/* drop it, add this buf in frame_empty */
		buf->state = UVC_FRAME_INIT;
		usbh_uvc_reset_frame(buf);
		list_add_tail(&buf->list, &stream->frame_empty);
	} else {
		/* Valid frame: Submit to Ready Chain for App consumption */
		buf->state = UVC_FRAME_READY;
		list_add_tail(&buf->list, &stream->frame_chain);
		notify_app = 1U;
	}

	/**
	  * Optimization Strategy:
	  * Prefetch only new empty frames when it is indeed necessary to write the next packet of data;
	  * When empty, first attempt to discard the oldest READY frame for recycling. If the oldest READY
	  * frame is still in using, continue to try recycling the second oldest READY frame;
	  * If it remains unavailable, do not preempt; return NULL and wait to acquire it again when the
	  * next actual write operation is needed.
	  */
	if (list_empty(&stream->frame_empty)) {
		if (usbh_uvc_discard_oldest_frame(stream) != RTK_SUCCESS) {
			usb_os_unlock(stream->frame_mutex);
#if USBH_UVC_DEBUG
			stream->next_no_buf_cnt++;
#endif
			// even get empty fail ,also submit valid frame
			if (notify_app == 1U) {
				usb_os_sema_give(stream->frame_sema);
			}
			return NULL;
		}
	}

	/* avoid accessing empty list */
	if (list_empty(&stream->frame_empty)) {
		/* should not reach here */
		usb_os_unlock(stream->frame_mutex);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Reclaim empty fail(next)\n");
		if (notify_app == 1U) {
			usb_os_sema_give(stream->frame_sema);
		}
		return NULL;
	}

	/* get a fresh buf from empty list */
	frame_buffer = list_first_entry(&stream->frame_empty, usbh_uvc_frame_t, list);
	list_del_init(&frame_buffer->list);

	usbh_uvc_reset_frame(frame_buffer);
	frame_buffer->state = UVC_FRAME_FLYING;

	usb_os_unlock(stream->frame_mutex);
#if USBH_UVC_DEBUG
	stream->rx_frame_cnt ++;
#endif
	/* don't give sema in lock*/
	if (notify_app == 1U) {
		usb_os_sema_give(stream->frame_sema);
	}

	return frame_buffer;
}

/**
  * @brief	COMBINE a given URB
  * @param  stream: uvc stream interface
  * @param  urb: URB to combine
  * @retval None
  */
static void usbh_uvc_combine_urb(usbh_uvc_stream_t *stream, usbh_uvc_urb_t *urb)
{
	u32 length;
	usbh_uvc_vs_payload_header_t *header;
	usbh_uvc_frame_t *frame_buffer = NULL;
	u8 *data;
	u32 bytes;
	u32 maxlen;
	u32 payload_len;
	u8 fid;
	u8 header_len;
	u8 i;

	if (usbh_uvc_usb_status_check() != RTK_SUCCESS) {
		return;
	}

	if (stream->next_xfer == 0U) {
		return;
	}

	/* avoid continue getting frame_buffer, only first enter combine urb should reach here */
	frame_buffer = stream->cur_frame_buf;
	if (frame_buffer == NULL) {
		/* No lock, no list access: drop this URB as when no buffer is free */
		if (usb_os_lock(stream->frame_mutex) != RTK_SUCCESS) {
#if USBH_UVC_DEBUG
			stream->dec_no_buf_cnt++;
#endif
			return;
		}

		/* Check if empty list has available buffers */
		if (list_empty(&stream->frame_empty)) {
			/* CRITICAL FIX: Try to discard the oldest frame to to prevent the deadlock loop. */
			if (usbh_uvc_discard_oldest_frame(stream) != RTK_SUCCESS) {
				/* Still no buffer (all buffers are held by user or flying). We must drop this packet. */
				usb_os_unlock(stream->frame_mutex);
#if USBH_UVC_DEBUG
				stream->dec_no_buf_cnt++;
#endif
				return;
			}

			/* should not reach here */
			if (list_empty(&stream->frame_empty)) {
				usb_os_unlock(stream->frame_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Rec err\n");
				return;
			}
		}

		/* Get a fresh buffer */
		frame_buffer = list_first_entry(&stream->frame_empty, usbh_uvc_frame_t, list);
		list_del_init(&frame_buffer->list);
		usbh_uvc_reset_frame(frame_buffer);

		usb_os_unlock(stream->frame_mutex);

		stream->cur_frame_buf = frame_buffer;
	}

	for (i = 0U; i < urb->packet_num; i ++) {

		data = urb->addr + urb->packet_info[i].offset;
		length = urb->packet_info[i].length;

		if (length == 0U) {
			continue;
		}

		header_len = data[0];
		header = (usbh_uvc_vs_payload_header_t *)data;

		if ((header_len < USBH_UVC_PAYLOAD_HEADER_MIN_LEN) || (length < header_len)) {
			/* Report once per streaming round: a device sending bad headers repeats them on
			 * every packet, and logging each one would stall this thread on the console */
			if (stream->header_warned == 0U) {
				stream->header_warned = 1U;
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Err: payload len(%d) < header len(%d)\n", length, header_len);
			}
			continue;
		}

		fid = ((header->bmHeaderInfo & USBH_UVC_PH_FID) != 0U) ? 1U : 0U;
		/* A: check FID. Error payloads take part as well: ERR only invalidates the payload
		 * data, the header itself stays valid (UVC 1.5 §2.4.3.3), so its FID still marks
		 * where a new frame starts. */
		if (fid != stream->last_fid) {
			if (frame_buffer->byteused != 0U) {
				/* Previous frame had data, submit it now */
				frame_buffer = usbh_uvc_next_frame_buffer(stream, frame_buffer);
				if (frame_buffer == NULL) {
					stream->cur_frame_buf = NULL;
#if USBH_UVC_DEBUG
					stream->foi_no_buf_cnt ++;
#endif
					return;
				}
				/* a new frame，update info*/
				stream->cur_frame_buf = frame_buffer;
				stream->last_fid = fid;
			} else {
				/* no data but fid changes: first urb after stream on, or the previous frame
				 * carried only error payloads - start the new frame clean */
				stream->last_fid = fid;
				frame_buffer->err = 0U;
			}
		}

		payload_len = length - header_len;
		if ((header->bmHeaderInfo & USBH_UVC_PH_ERR) != 0U) {
			/* Payload data is corrupt: drop it and mark the whole frame bad, so it is discarded
			 * on submit even when its EOF arrives in a later URB. */
			frame_buffer->err = 1U;
#if USBH_UVC_DEBUG
			stream->err_frame_cnt ++;
#endif
		} else if (payload_len > 0U) {
			/* For first payload of a frame arrival, record timestamp */
			/* Note: host monotonic tick; consider replacing with device PTS/SCR if available and realiable */
			if (frame_buffer->byteused == 0U) {
				frame_buffer->timestamp = usb_os_get_timestamp_ms();
			}

			maxlen = stream->frame_buffer_size - frame_buffer->byteused;
			bytes = MIN(maxlen, payload_len);

			if (bytes < payload_len) {
				/* The frame outgrew the application-supplied frame_buf_size, so its tail is
				 * being dropped. UVC 1.1 frame reassembly only allows a frame to be delivered
				 * once every payload of that FID has been collected; flag it as bad (same
				 * lifetime as the payload-header error bit, cleared on every frame change) so
				 * usbh_uvc_next_frame_buffer() discards it instead of handing the consumer a
				 * truncated bitstream that looks complete. Marked on the frame because the EOF
				 * payload may arrive in a later URB. */
				frame_buffer->err = 1U;
#if USBH_UVC_DEBUG
				stream->trunc_frame_cnt ++;
#endif
				/* Warn once per streaming round: this runs in the ISR callback, and an
				 * oversized frame repeats on every frame until the app enlarges the buffer. */
				if (stream->trunc_warned == 0U) {
					stream->trunc_warned = 1U;
					RTK_LOGS(TAG, RTK_LOG_WARN, "Frm > buf %d, truncated, enlarge frame_buf_size\n", stream->frame_buffer_size);
				}
			}

			usb_os_memcpy((void *)(frame_buffer->buf + frame_buffer->byteused), (const void *)(data + header_len), bytes);
			frame_buffer->byteused += bytes;
		}

		/* B: check EOF */
		if ((header->bmHeaderInfo & USBH_UVC_PH_EOF) != 0U) {
			if (frame_buffer->byteused > 0U) {
				/* Submit current frame and prepare a fresh one for the next frame */
				frame_buffer = usbh_uvc_next_frame_buffer(stream, frame_buffer);
				if (frame_buffer == NULL) {
#if USBH_UVC_DEBUG
					stream->eof_no_buf_cnt ++;
#endif
					stream->cur_frame_buf = NULL;
					return;
				}

				/* a new frame，update info*/
				stream->cur_frame_buf = frame_buffer;
				/* don't change fid here, logic A will handle it */
			} else {
				/* Frame carried only error payloads: nothing to submit, start the next one clean */
				frame_buffer->err = 0U;
			}
		}
	}

}

/**
  * @brief	Completion of the ISOC IN xfer of a stream: file the service interval in its URB slot and receive
  *			the next one.
  * @note	Channel ISR, inside the USB critical section: no blocking, allocation or logging. A failed interval
  *			is dropped and its slot received again; the core schedules the next interval bInterval after the
  *			previous one. A stream that does not resubmit is left IDLE: the combine thread starts it again within
  *			USBH_UVC_URB_FLUSH_TIMEOUT_MS, see usbh_uvc_stream_xfer_kick().
  * @param	host: Host handle
  * @param	xfer: The ISOC IN xfer of the stream
  * @retval None
  */
static void usbh_uvc_stream_isoc_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_uvc_stream_t *stream = (usbh_uvc_stream_t *)xfer->priv;
	usbh_uvc_urb_t *urb = stream->urb[stream->cur_urb];
	usbh_uvc_urb_t *next_urb;
#if USBH_UVC_DEBUG
	usbh_uvc_host_t *uvc = &uvc_host;
#endif
	u8 j;

	/* Gate per stream: stopping one stream must not silence the other one */
	if ((stream->stream_state != UVC_STREAM_ACTIVE) || (stream->next_xfer == 0U) || (stream->is_resource_safe == 0U) ||
		(stream->complete_flag == 0U) || (urb == NULL)) {
		if ((stream->cur_packet > 0U) && (urb != NULL)) {
			for (j = 0U; j < stream->cur_packet; j++) {
				urb->packet_info[j].length = 0U;
			}
			stream->cur_packet = 0U;
		}
		stream->xfer_busy = USBH_UVC_XFER_IDLE;
		return;
	}

	if (xfer->status == RTK_SUCCESS) {
#if USBH_UVC_DEBUG
		uvc->isoc_rx_done_cnt++;
		if (xfer->actual_len == 0U) {
			uvc->isoc_in_empty_cnt++;
		}
#endif
		/* All packets of the service interval, refer to usbh_uvc_set_urb() */
		urb->packet_info[stream->cur_packet].length = xfer->actual_len;
		stream->cur_packet++;

		if (stream->cur_packet >= urb->packet_num) {
			/* A filled urb */
			stream->cur_packet = 0U;
#if USBH_UVC_DEBUG
			urb->owner = 1U;
#endif
			next_urb = usbh_uvc_urb_complete(stream, urb);
			if (next_urb != NULL) {
				urb = next_urb;
#if USBH_UVC_DEBUG
				next_urb->owner = 1U; /* flying */
#endif
			} else {
				/* No free urb: reuse the current one, its data is dropped */
#if USBH_UVC_DEBUG
				stream->reuse_cnt++;
#endif
			}

			if (usbh_uvc_usb_status_check() != RTK_SUCCESS) {
				stream->xfer_busy = USBH_UVC_XFER_IDLE;
				return;
			}
		}
	} else {
		/* Failed interval: nothing filed, the same slot is received again */
#if USBH_UVC_DEBUG
		uvc->isoc_rx_err_cnt++;
#endif
	}

	xfer->buf = urb->addr + urb->packet_info[stream->cur_packet].offset;
	if (usbh_xfer_submit(host, xfer) == RTK_SUCCESS) {
#if USBH_UVC_DEBUG
		uvc->isoc_rx_start_cnt++;
#endif
		return;
	}

	stream->xfer_busy = USBH_UVC_XFER_IDLE;
}

/**
  * @brief	Stop the ISOC IN stream of a UVC stream and withdraw its xfer, from task context.
  * @note	No completion runs for a withdrawn xfer. The channel is not halted: an ISOC transaction already
  *			on the bus ends within its (micro)frame, and the URBs are freed only after usbh_pipe_close().
  *			A usbh_uvc_stream_xfer_kick() in progress on another task withdraws its xfer
  *			itself and is waited out, so on return no task uses the xfer any more.
  * @param	stream: uvc stream interface
  * @retval None
  */
static void usbh_uvc_stream_xfer_stop(usbh_uvc_stream_t *stream)
{
	usb_os_enter_critical();
	stream->next_xfer = 0U;
	if (stream->xfer_busy == USBH_UVC_XFER_ISR) {
		usbh_xfer_cancel(uvc_host.host, &stream->xfer);
		stream->xfer_busy = USBH_UVC_XFER_IDLE;
	}
	usb_os_exit_critical();

	/* A start between its claim and its submit, which never blocks for long */
	while (stream->xfer_busy == USBH_UVC_XFER_KICK) {
		usb_os_sleep_ms(1U);
	}
}

/**
  * @brief	Claim the ISOC IN stream of a UVC stream for a start, and bind its xfer to the current URB slot.
  * @note	Caller holds the USB critical section. A bound xfer never leaves its pipe IDLE outside the
  *			completion: one the core withdrew without completion, e.g. on a port reset, left the stream to
  *			nobody and is taken back here.
  * @param	stream: uvc stream interface
  * @retval true if the stream shall be started, the xfer ready to submit
  */
static bool usbh_uvc_stream_xfer_claim(usbh_uvc_stream_t *stream)
{
	usbh_pipe_t *pipe = &stream->cur_setting.pipe;
	usbh_xfer_t *xfer = &stream->xfer;
	usbh_uvc_urb_t *urb = stream->urb[stream->cur_urb];

	if ((stream->xfer_busy == USBH_UVC_XFER_ISR) && usbh_pipe_is_idle(pipe)) {
		stream->xfer_busy = USBH_UVC_XFER_IDLE;
	}

	if ((stream->xfer_busy != USBH_UVC_XFER_IDLE) || (stream->stream_state != UVC_STREAM_ACTIVE) || (stream->next_xfer == 0U) ||
		(stream->is_resource_safe == 0U) || (stream->complete_flag == 0U) || (urb == NULL) || (pipe->pipe_num == 0U) ||
		(usbh_uvc_usb_status_check() != RTK_SUCCESS)) {
		return false;
	}

	/* One service interval per URB slot, ep_mps * ep_trans at HS high bandwidth, refer to usbh_uvc_set_urb() */
	xfer->pipe = pipe;
	xfer->buf = urb->addr + urb->packet_info[stream->cur_packet].offset;
	xfer->len = stream->cur_setting.xfer_len;
	xfer->buf_len = stream->urb_buffer_size / USBH_UVC_URB_PACKET_NUM;
	xfer->timeout_ms = 0U;
	xfer->complete = usbh_uvc_stream_isoc_in_done;
	xfer->priv = (void *)stream;
	xfer->flags = USBH_XFER_CB_IN_ISR;

	return true;
}

/**
  * @brief	Start the ISOC IN stream of a UVC stream from task context, unless it already runs.
  * @note	The stream is owned by one party at a time, recorded in xfer_busy under the USB critical section:
  *			USBH_UVC_XFER_KICK while this function starts it, USBH_UVC_XFER_ISR once the completion keeps it
  *			going, USBH_UVC_XFER_IDLE when no xfer is bound. A stop while this runs leaves the stream to it: the
  *			next_xfer test below withdraws the xfer again.
  * @param	stream: uvc stream interface
  * @retval RTK_SUCCESS when started or nothing to do, otherwise the usbh_xfer_submit() error
  */
static int usbh_uvc_stream_xfer_kick(usbh_uvc_stream_t *stream)
{
	/* Read once: a detach in the host task on another core may clear it */
	usb_host_t *host = uvc_host.host;
	int ret;
	bool claimed;

	if (host == NULL) {
		return -RTK_ERR_IO;
	}

	usb_os_enter_critical();
	claimed = usbh_uvc_stream_xfer_claim(stream);
	if (claimed) {
		stream->xfer_busy = USBH_UVC_XFER_KICK;
	}
	usb_os_exit_critical();

	if (!claimed) {
		return RTK_SUCCESS;
	}

	ret = usbh_xfer_submit(host, &stream->xfer);

	usb_os_enter_critical();
	if ((ret == RTK_SUCCESS) && (stream->next_xfer == 0U)) {
		/* Stopped meanwhile: the stop left the stream to this call */
		usbh_xfer_cancel(host, &stream->xfer);
	}
	if ((ret != RTK_SUCCESS) || (stream->next_xfer == 0U)) {
		stream->xfer_busy = USBH_UVC_XFER_IDLE;
	} else if (stream->xfer_busy == USBH_UVC_XFER_KICK) {
		/* Not ended yet by a completion that did not resubmit */
		stream->xfer_busy = USBH_UVC_XFER_ISR;
	} else {
		/* Already IDLE again */
	}
	usb_os_exit_critical();

	return ret;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief	Withdraw the ISOC IN xfer, close the URB gate and wait until no ISR callback and no
  *			combine batch uses the URBs and frame lists any more, so that they may be freed or reset.
  * @note	Task context only. The gate is reopened by usbh_uvc_stream_alloc_urb_buffer() or
  *			usbh_uvc_stream_flush(), the xfer restarted by usbh_uvc_stream_start(). The wait is not
  *			bounded: going on under a running batch would be a use after free. A batch only ends once
  *			its URBs are combined, which does not wait on this caller.
  * @param	stream: uvc stream interface
  * @retval Void
  */
static void usbh_uvc_stream_pause_combine(usbh_uvc_stream_t *stream)
{
	usbh_uvc_stream_xfer_stop(stream);
	stream->is_resource_safe = 0U;

	/* No completion runs once usbh_xfer_cancel() returned. Order the gate store before the
	 * combine_busy load below, the handshake with the combine thread */
	usb_os_mem_sync();

	/* Sleep rather than spin: usb_os_delay_us() never yields, the combine thread could not
	 * finish its batch while we hold the CPU */
	while (stream->combine_busy != 0U) {
		usb_os_sleep_ms(1U);
	}
	usb_os_mem_sync();
}

/**
  * @brief	free URB buffers (sized for old altsetting MPS).
  * @retval Void
  */
void usbh_uvc_stream_free_urb_buffer(usbh_uvc_stream_t *stream)
{
	/* stop ISOC submission + combine-thread data path */
	usbh_uvc_stream_pause_combine(stream);

	usbh_uvc_reset_urb(stream);   /* free urb[i] + urb_buffer */

	stream->cur_urb = 0U;
	stream->urb_head = 0U;
	stream->cur_packet = 0U;
}

/**
  * @brief	alloc URB buffers sized to the new cur_setting.xfer_len
  * @retval Status
  */
int usbh_uvc_stream_alloc_urb_buffer(usbh_uvc_stream_t *stream)
{
	int ret = usbh_uvc_set_urb(stream);   /* uses cur_setting.xfer_len (new MPS) */
	if (ret == RTK_SUCCESS) {
		stream->is_resource_safe = 1U;
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "URB alloc fail\n");
	}
	return ret;
}

#endif

#if (USBH_UVC_USE_HW == 1)
/**
  * @brief  UVC HW Error Recorder
  * @param  err: Error type
  */
static void usbh_uvc_err_record(u32 err)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	usbh_uvc_err_t *curr = &uvc->hw_stats;
	usbh_hw_uvc_dec_t *dec = NULL;
	u8 err_flag = 0U;
	u8 ch0_active = 0U;
	u8 ch1_active = 0U;
	u8 i;

	/* Mirror the SW path: only accumulate a channel's errors while its
	 * stream is actively transferring (stream_state == UVC_STREAM_ACTIVE).
	 * Errors observed outside the active window (flush / teardown / before
	 * EPAuto is enabled) are transient and must not pollute the
	 * customer-visible statistics. Header errors that occur while the stream
	 * is already ACTIVE (e.g. cold-boot camera sync) are genuine and kept. */
	for (i = 0U; i < uvc->uvc_desc.vs_num; i++) {
		dec = uvc->stream[i].uvc_dec;
		if ((dec != NULL) && (uvc->stream[i].stream_state == UVC_STREAM_ACTIVE)) {
			if (dec->ch == 0U) {
				ch0_active = 1U;
			} else if (dec->ch == 1U) {
				ch1_active = 1U;
			} else {
				/* no other channel */
			}
		}
	}

	if (ch0_active != 0U) {
		if (err & USBH_HW_UVC_CH0_BUF0_OVERSIZE) {
			curr->err_ch0_buf0_ov++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH0_BUF1_OVERSIZE) {
			curr->err_ch0_buf1_ov++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH0_BUF0_HEADER) {
			curr->err_ch0_buf0_h++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH0_BUF1_HEADER) {
			curr->err_ch0_buf1_h++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH0_BUF0_FRM_LEN) {
			curr->err_ch0_buf0_fl++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH0_BUF1_FRM_LEN) {
			curr->err_ch0_buf1_fl++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH0_DMA_ERR) {
			curr->err_ch0_dma++;
			err_flag = 1U;
		}
	}

	if (ch1_active != 0U) {
		if (err & USBH_HW_UVC_CH1_BUF0_OVERSIZE) {
			curr->err_ch1_buf0_ov++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH1_BUF1_OVERSIZE) {
			curr->err_ch1_buf1_ov++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH1_BUF0_HEADER) {
			curr->err_ch1_buf0_h++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH1_BUF1_HEADER) {
			curr->err_ch1_buf1_h++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH1_BUF0_FRM_LEN) {
			curr->err_ch1_buf0_fl++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH1_BUF1_FRM_LEN) {
			curr->err_ch1_buf1_fl++;
			err_flag = 1U;
		}
		if (err & USBH_HW_UVC_CH1_DMA_ERR) {
			curr->err_ch1_dma++;
			err_flag = 1U;
		}
	}

#if USBH_UVC_DEBUG
	if ((err_flag != 0U) && (uvc->hw_dump_sema != NULL) && (uvc->hw_dump_task_exit == 0U)) {
		usb_os_sema_give(uvc->hw_dump_sema);
	}
#else
	UNUSED(err_flag);
#endif
}

#if USBH_UVC_DEBUG
static void usbh_uvc_hw_status_dump(void)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	usbh_uvc_err_t *curr = NULL;
	usbh_uvc_err_t *last = NULL;
	usbh_hw_uvc_dec_t *dec = NULL;
	u8 i;

	/* Print only between stream start and stream stop: idle rounds would just
	 * repeat the last counters. */
	for (i = 0U; i < uvc->uvc_desc.vs_num; i++) {
		if (uvc->stream[i].stream_state == UVC_STREAM_ACTIVE) {
			break;
		}
	}
	if (i >= uvc->uvc_desc.vs_num) {
		return;
	}

	curr = &uvc->hw_stats;
	last = &uvc->hw_stats_shadow;

	/* ov: the decoder's own oversize interrupt; fl: frame done reported a size past the buffer;
	 * dma: CH*_BUF*_DMA_ERR, per channel. Counted in the ISR, printed here only. */
	RTK_LOGS(TAG, RTK_LOG_WARN,
			 "CH0 ERR ov %d-%d h %d-%d fl %d-%d dma %d, CH1 ERR ov %d-%d h %d-%d fl %d-%d dma %d\n",
			 curr->err_ch0_buf0_ov, curr->err_ch0_buf1_ov,
			 curr->err_ch0_buf0_h,  curr->err_ch0_buf1_h,
			 curr->err_ch0_buf0_fl, curr->err_ch0_buf1_fl, curr->err_ch0_dma,
			 curr->err_ch1_buf0_ov, curr->err_ch1_buf1_ov,
			 curr->err_ch1_buf0_h,  curr->err_ch1_buf1_h,
			 curr->err_ch1_buf0_fl, curr->err_ch1_buf1_fl, curr->err_ch1_dma);
	*last = *curr;

	/* Per-stream frame stats so the customer can perceive dropped frames.
	 * Only the HW decoder's own struct is read here (one-way class->hw access);
	 * drops are counted by the ISR safe-drop path in usbh_hw_uvc.c (R4). */
	for (i = 0U; i < uvc->uvc_desc.vs_num; i++) {
		dec = uvc->stream[i].uvc_dec;
		if ((dec != NULL) && (uvc->stream[i].stream_state == UVC_STREAM_ACTIVE)) {
			/* ovr: frames dropped because the HW took their buffer before SW released it,
			 * counted apart from drop (which also covers no-spare and oversize). */
			RTK_LOGS(TAG, RTK_LOG_INFO, "S%d frm rx=%d drop=%d ovr=%d\n",
					 i, dec->frame_rx_cnt, dec->frame_drop_cnt,
					 dec->frame_ovr_cnt);
			if (dec->frame_oversize_cnt != 0U) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "S%d oversize=%u last=%u\n",
						 i, dec->frame_oversize_cnt, dec->frame_oversize_size);
			}
#if (USBH_HW_UVC_DEBUG == 1)
			/* Get fail requested a register snapshot: take it once for this round. */
			if (uvc->stream[i].get_fail_dumped == 1U) {
				uvc->stream[i].get_fail_dumped = 2U;
				usbh_hw_uvc_dump(dec);
			}
#endif
		}
	}
}

/**
  * @brief HW UVC status dump thread
  */
void usbh_uvc_hw_status_dump_thread(void *param)
{
	usbh_uvc_host_t *uvc = &uvc_host;

	UNUSED(param);

	uvc->hw_dump_task_alive = 1U;
	while (uvc->hw_dump_task_exit == 0U) {
		/* Wake on a HW error event (sema given) OR every USBH_UVC_DEBUG_LOOP_TIME_MS
		 * so per-stream frame/drop counters are dumped periodically even when no
		 * HW error occurs. */
		usb_os_sema_take(uvc->hw_dump_sema, USBH_UVC_DEBUG_LOOP_TIME_MS);
		if (uvc->hw_dump_task_exit != 0U) {
			break;
		}
		usbh_uvc_hw_status_dump();
	}

	if (uvc->hw_dump_sema != NULL) {
		usb_os_sema_delete(uvc->hw_dump_sema);
		uvc->hw_dump_sema = NULL;
	}

	uvc->hw_dump_task_alive = 0U;
	rtos_task_delete(NULL);
}
#endif
#endif /* USBH_UVC_USE_HW == 1 */

/**
  * @brief	Send SET_CUR request and wait for it
  * @note	Task context, under ctrl_lock: request_buf carries the data stage
  * @param	stream: uvc stream interface
  * @param	probe: indicate probe or commit
  * @retval Status
  */
int usbh_uvc_stream_ctrl_set_video(usbh_uvc_stream_t *stream, u8 probe)
{
	usbh_setup_req_t setup;
	usbh_uvc_host_t *uvc = &uvc_host;
	usb_host_t *host = uvc->host;
	usbh_uvc_stream_control_t *ctrl = &stream->stream_ctrl;
	u32 ctrl_struct_size;
	u16 size;

	if (uvc->uvc_desc.vc_intf.vcheader == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "VC header not parsed\n");
		return -RTK_ERR_BADARG;
	}
	size = usbh_uvc_get_ctrl_len_by_version(uvc->uvc_desc.vc_intf.vcheader->bcdUVC);
	ctrl_struct_size = sizeof(usbh_uvc_stream_control_t);

	/* minimal UVC 1.5 compat: zero buf so offset 34-47 are 0, then copy known fields */
	usb_os_memset((void *)uvc->request_buf, 0U, size);
	usb_os_memcpy((void *)uvc->request_buf, (const void *)ctrl, (size < ctrl_struct_size) ? size : ctrl_struct_size);

	if (USB_IS_MEM_DMA_ALIGNED(uvc->request_buf)) {
		DCache_Clean((u32)uvc->request_buf, size);
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Buf align err %x\n", (u32)uvc->request_buf);
		return -RTK_ERR_NOMEM;
	}

	setup.req.bmRequestType = USB_H2D | USB_REQ_RECIPIENT_INTERFACE | \
							  USB_REQ_TYPE_CLASS;
	setup.req.bRequest = USBH_UVC_SET_CUR;

	if (probe != 0U) {
		setup.req.wValue = USBH_UVC_VS_PROBE_CONTROL;
	} else {
		setup.req.wValue = USBH_UVC_VS_COMMIT_CONTROL;
	}

	setup.req.wLength = size;
	setup.req.wIndex = stream->cur_setting.bInterfaceNumber;

	return usbh_ctrl_xfer(host, &setup, uvc->request_buf, NULL, 0U);
}

/**
  * @brief	Send GET request, such as GET_CUR, GET_DEF, and wait for it
  * @note	Task context, under ctrl_lock: request_buf receives the data stage
  * @param	stream: uvc stream interface
  * @param	probe: indicate probe or commit
  * @param	request: indicate which request
  * @param	rx_len: Bytes received
  * @retval Status
  */
int usbh_uvc_stream_ctrl_get_video(usbh_uvc_stream_t *stream, u8 probe, u16 request, u32 *rx_len)
{
	usbh_setup_req_t setup;
	usbh_uvc_host_t *uvc = &uvc_host;
	usb_host_t *host = uvc->host;
	u16 size;

	if (uvc->uvc_desc.vc_intf.vcheader == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "VC header not parsed\n");
		return -RTK_ERR_BADARG;
	}
	size = usbh_uvc_get_ctrl_len_by_version(uvc->uvc_desc.vc_intf.vcheader->bcdUVC);

	setup.req.bmRequestType = USB_D2H | USB_REQ_RECIPIENT_INTERFACE | \
							  USB_REQ_TYPE_CLASS;
	setup.req.bRequest = request;

	if (probe != 0U) {
		setup.req.wValue = USBH_UVC_VS_PROBE_CONTROL;
	} else {
		setup.req.wValue = USBH_UVC_VS_COMMIT_CONTROL;
	}

	setup.req.wLength = size;
	setup.req.wIndex = stream->cur_setting.bInterfaceNumber;

	return usbh_ctrl_xfer(host, &setup, uvc->request_buf, rx_len, 0U);
}

/**
  * @brief  Allocate and initialize all runtime resources of a UVC stream.
  *         Creates the frame buffers, frame lists, semaphores/mutexes and the
  *         worker threads for one stream instance. This is the resource-layer
  *         (stream mechanic) back-end invoked by usbh_uvc_init(); on any step
  *         failure it rolls back whatever was already allocated.
  * @param	stream: uvc stream interface
  * @retval RTK_SUCCESS on success, non-zero on failure
  */
int usbh_uvc_stream_open(usbh_uvc_stream_t *stream)
{
	usbh_uvc_frame_t *frame = NULL;
	u32 frame_buf_size = CACHE_LINE_ALIGNMENT(stream->frame_buffer_size);
	int status;
	u8 i;
#if (USBH_UVC_USE_HW == 1)
	usbh_uvc_host_t *uvc;
	usbh_hw_uvc_dec_t *uvc_dec;
	u8 j;
#endif

#if (USBH_UVC_USE_HW == 0)
	INIT_LIST_HEAD(&stream->frame_chain);
	INIT_LIST_HEAD(&stream->frame_empty);

	/* Both handles are used without NULL guard on the frame paths (get_frame,
	 * next_frame_buffer, recycle), so a silently failed create would fault or
	 * stall the stream. Roll back through exit instead. */
	/* Counting: one count per frame queued on frame_chain */
	status = usb_os_sema_create_with_count(&stream->frame_sema, 0U, USBH_UVC_VIDEO_FRAME_NUMS);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create frame sema fail\n");
		stream->frame_sema = NULL;
		goto exit;
	}

	status = usb_os_lock_create(&stream->frame_mutex);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create frame lock fail\n");
		stream->frame_mutex = NULL;
		goto exit;
	}
#endif

	/*init frame buffer*/
	/* Frame data is always written by the receive path and read only up to
	 * byteused, so the buffers need no zero-fill. Freed by usb_os_mfree(). */
	stream->frame_buf = (u8 *)rtos_mem_malloc(USBH_UVC_VIDEO_FRAME_NUMS * frame_buf_size);
	if (stream->frame_buf == NULL) {
		goto exit;
	}

	for (i = 0; i < USBH_UVC_VIDEO_FRAME_NUMS; i++) {
		frame = &stream->frame_buffer[i];
		frame->buf = stream->frame_buf + (i * frame_buf_size);
		frame->state = UVC_FRAME_INIT;
		usbh_uvc_reset_frame(frame);
#if (USBH_UVC_USE_HW == 0)
		INIT_LIST_HEAD(&frame->list);
		list_add_tail(&frame->list, &stream->frame_empty);
#endif
	}
#if (USBH_UVC_USE_HW == 0)
	stream->cur_frame_buf = NULL;
	stream->last_fid = 0xFFU;
	stream->trunc_warned = 0U;
	stream->header_warned = 0U;

	/* init combine thread */
	status = usbh_uvc_combine_thread_init(stream);
	if (status != RTK_SUCCESS) {
		goto exit;
	}
#endif

#if (USBH_UVC_USE_HW == 1)
	uvc = &uvc_host;

	_Static_assert(USBH_UVC_VIDEO_FRAME_NUMS == USBH_HW_UVC_MAX_BUF_NUM,
				   "USBH_UVC_VIDEO_FRAME_NUMS must be 3");

	stream->uvc_dec = usbh_hw_uvc_hc_alloc();
	if (stream->uvc_dec == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Alloc ch err\n");
		goto exit;
	}

	uvc_dec = stream->uvc_dec;
	/* NOTE: dev_addr is NOT captured here. stream_open now runs at usbh_uvc_init()
	 * time (before enumeration), when the device address is not yet valid. The
	 * device address is captured in usbh_uvc_stream_start() (post-attach), right
	 * before usbh_hw_uvc_prepare(). */
	for (j = 0; j < USBH_UVC_VIDEO_FRAME_NUMS; j ++) {
		uvc_dec->buf[j].buf_start_addr = (u32)stream->frame_buffer[j].buf;
		uvc_dec->buf[j].buf_size = frame_buf_size;
	}

	uvc->hw_error = usbh_uvc_err_record;
	stream->uvc_dec->err_cb = uvc->hw_error;
	status = usbh_hw_uvc_init(stream->uvc_dec);	/* create dec_sema once; prepare+start deferred to stream_start */
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Dec init fail\n");
		goto exit;
	}

	usb_os_enter_critical();
	if (uvc->hw_irq_ref_cnt == 0U) {
		usbh_hw_uvc_irq_enable(uvc->hw_isr_pri);
	}
	uvc->hw_irq_ref_cnt++;
	usb_os_exit_critical();

#endif

	stream->stream_state = UVC_STREAM_READY;
	return RTK_SUCCESS;

exit:
	/* Set state so usbh_uvc_stream_close performs full cleanup; it skips cleanup
	 * when stream_state is UVC_STREAM_OFF (the initial state during init failure). */
	stream->stream_state = UVC_STREAM_READY;
	usbh_uvc_stream_close(stream);
	return -RTK_ERR_NOMEM;
}

/**
  * @brief  Wait until no thread is inside usbh_uvc_get_frame() or usbh_uvc_put_frame()
  * @note   The caller has moved stream_state away from ACTIVE and woken a blocked get_frame.
  *         Both sides publish their own flag before reading the other one, so either the call
  *         sees the stream stopped and leaves at once, or this waits for it. Not bounded:
  *         deleting the frame semaphore or lock under it would be a use after free. A blocked
  *         get_frame returns within USBH_UVC_GET_FRAME_TIMEOUT anyway.
  *         Must not be called from a thread inside get_frame or put_frame.
  * @param  stream: uvc stream interface
  * @retval None
  */
static void usbh_uvc_exit_get_frame(usbh_uvc_stream_t *stream)
{
	u32 wait_ms = 0U;

	usb_os_mem_sync();
	while ((stream->get_valid != 0U) || (stream->put_valid != 0U)) {
		usb_os_sleep_ms(1U);
		wait_ms++;
		if (wait_ms >= USBH_UVC_GET_FRAME_EXIT_WARN_MS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Wait get frame exit\n");
			wait_ms = 0U;
		}
	}
	/* Pairs with the barrier before the flags are cleared */
	usb_os_mem_sync();
}

/**
  * @brief  Release all runtime resources of a UVC stream.
  *         Stops the worker threads, frees the frame buffers/frame lists and
  *         destroys the semaphores/mutexes allocated by usbh_uvc_stream_open().
  *         Resource-layer (stream mechanic) back-end invoked by usbh_uvc_deinit().
  * @param	stream: uvc stream interface
  * @retval None
  */
void usbh_uvc_stream_close(usbh_uvc_stream_t *stream)
{
	usbh_uvc_frame_t *frame = NULL;
#if (USBH_UVC_USE_HW == 1)
	usbh_uvc_host_t *uvc;
	usbh_hw_uvc_dec_t *dec;
#endif
	u8 i = 0;

	if (stream->stream_state == UVC_STREAM_OFF) {
		return;
	}
#if (USBH_UVC_USE_HW == 0)
	usbh_uvc_stream_xfer_stop(stream);
#endif
	stream->stream_state = UVC_STREAM_OFF;

#if (USBH_UVC_USE_HW == 1)
	uvc = &uvc_host;
	dec = stream->uvc_dec;
	if (dec != NULL) {
		usb_os_enter_critical();
		if (uvc->hw_irq_ref_cnt > 0U) {
			uvc->hw_irq_ref_cnt--;
			if (uvc->hw_irq_ref_cnt == 0U) {
				usbh_hw_uvc_irq_disable();
			}
		}
		usb_os_exit_critical();

		usbh_hw_uvc_stop(dec);
		usbh_hw_uvc_deinit(dec);

		if (dec->dec_sema != NULL) {
			usb_os_sema_give(dec->dec_sema);
		}
		usbh_uvc_exit_get_frame(stream);

		usbh_hw_uvc_hc_free(dec);
		stream->uvc_dec = NULL;
	}
#else

	if (stream->frame_sema != NULL) {
		usb_os_sema_give(stream->frame_sema);
	}
	usbh_uvc_exit_get_frame(stream);

	/* delete combine task */
	usbh_uvc_combine_thread_deinit(stream);
	/* Sleep rather than spin: usb_os_delay_us() never yields, so the thread being
	 * torn down could not make progress during the wait. */
	usb_os_sleep_ms(2U);

	usbh_uvc_free_combine_resources(stream);

	if (stream->frame_sema != NULL) {
		usb_os_sema_delete(stream->frame_sema);
		stream->frame_sema = NULL;
	}

	if (stream->frame_mutex != NULL) {
		usb_os_lock_delete(stream->frame_mutex);
		stream->frame_mutex = NULL;
	}

	/* reset urb buffer */
	usbh_uvc_reset_urb(stream);
	INIT_LIST_HEAD(&stream->frame_chain);
	INIT_LIST_HEAD(&stream->frame_empty);

	stream->cur_urb = 0U;
	stream->last_fid = 0x0U;
	stream->cur_frame_buf = NULL;
	stream->urb_buffer_size = 0U;
#endif

	for (i = 0; i < USBH_UVC_VIDEO_FRAME_NUMS; i++) {
		frame = &stream->frame_buffer[i];
		INIT_LIST_HEAD(&frame->list);
		usbh_uvc_reset_frame(frame);
		frame->buf = NULL;
		frame->state = UVC_FRAME_INIT;
	}

	usb_os_mfree((void *)stream->frame_buf);
	stream->frame_buf = NULL;
}

/**
  * @brief  Synchronously flush all per-round runtime state.
  *         Pauses the data path, drains semaphores, resets frame lists and URB ring
  *         cursors. Called from stream_start before every round to ensure a clean
  *         start regardless of residual state from the previous round.
  * @param  stream: uvc stream interface
  * @retval None
  */
void usbh_uvc_stream_flush(usbh_uvc_stream_t *stream)
{
#if (USBH_UVC_USE_HW == 0)
	u8 i;

	usbh_uvc_stream_pause_combine(stream);

	/* Drain stale notification tokens */
	while (usb_os_sema_take(stream->frame_sema, 0) == RTK_SUCCESS) {
		;
	}
	while (usb_os_sema_take(stream->urb_ready_sema, 0) == RTK_SUCCESS) {
		;
	}

	/* Reset frame lists*/
	INIT_LIST_HEAD(&stream->frame_chain);
	INIT_LIST_HEAD(&stream->frame_empty);
	for (i = 0; i < USBH_UVC_VIDEO_FRAME_NUMS; i++) {
		usbh_uvc_frame_t *frame = &stream->frame_buffer[i];
		frame->state = UVC_FRAME_INIT;
		usbh_uvc_reset_frame(frame);
		INIT_LIST_HEAD(&frame->list);
		list_add_tail(&frame->list, &stream->frame_empty);
	}
	stream->cur_frame_buf = NULL;

	/* Reset URB ring cursors and decode state */
	stream->urb_head = 0;
	stream->cur_urb = 0;
	stream->cur_packet = 0;
	stream->last_fid = 0xFFU;
	/* Re-arm the once-per-round truncation warning: a new round may use a different
	 * resolution/format, so a previous round's warning must not silence this one. */
	stream->trunc_warned = 0U;
	stream->header_warned = 0U;

	stream->is_resource_safe = 1;
#else
#if (USBH_HW_UVC_DEBUG == 1)
	/* A new streaming round deserves one fresh first-failure snapshot. */
	stream->get_fail_dumped = 0U;
#endif

	/* HW path: per-round state reset only. The HW decode buffers must be reset to a
	 * known 3-buffer layout so the rotation in usbh_hw_uvc_frame_handle_done()
	 * starts from a known position, and stale dec_sema tokens are drained. */
	if (stream->uvc_dec != NULL) {
		/* usbh_hw_uvc_flush() discards any HW frame-done/error status latched in
		 * the previous round and resets the buffer rotation (analogous to the SW
		 * branch resetting decode cursors); then drain stale dec_sema tokens. */
		usbh_hw_uvc_flush(stream->uvc_dec);
		while ((stream->uvc_dec->dec_sema != NULL) &&
			   usb_os_sema_take(stream->uvc_dec->dec_sema, 0) == RTK_SUCCESS) {
			;
		}
	}
#endif
}

/**
  * @brief  Start the data path of a UVC stream (READY -> ACTIVE).
  *         Flushes residual per-round state, validates the streaming pipe, kicks
  *         off the isochronous transfer.
  *         Data-flow (stream mechanic) back-end of the public usbh_uvc_start().
  * @param	stream: uvc stream interface
  * @retval RTK_SUCCESS on success or if the stream is already active,
  *         -RTK_ERR_IO if the stream is not in the ready state or the pipe is invalid
  */
int usbh_uvc_stream_start(usbh_uvc_stream_t *stream)
{
	usbh_uvc_host_t *uvc = &uvc_host;
	usbh_uvc_setting_t *cur_setting = NULL;
	usbh_pipe_t *pipe = NULL;

	if (stream->stream_state == UVC_STREAM_ACTIVE) {
		return RTK_SUCCESS;
	}

	if (stream->stream_state != UVC_STREAM_READY) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "S%d start in wrong state(%d)\n", stream->stream_idx, stream->stream_state);
		return -RTK_ERR_IO;
	}

	/* A detached stream stays READY, but its host handle is gone */
	if (uvc->host == NULL) {
		return -RTK_ERR_IO;
	}

#if (USBH_UVC_USE_HW == 0)
	/* The ISOC IN xfer receives into the URBs once next_xfer is set: refuse without them, e.g.
	 * after a failed allocation, so that the flush below never marks absent resources as safe */
	if (stream->urb_buffer == NULL) {
		return -RTK_ERR_IO;
	}
#endif

	usbh_uvc_stream_flush(stream);

	cur_setting = &stream->cur_setting;
	pipe = &cur_setting->pipe;
	if (pipe->ep_mps == 0U) {
		return -RTK_ERR_IO;
	}

	stream->stream_state = UVC_STREAM_ACTIVE;
#if (USBH_UVC_USE_HW == 0)
	stream->next_xfer = 1U;
	/* The completion keeps the stream going from here on */
	if (usbh_uvc_stream_xfer_kick(stream) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "S%d RX start fail, retry\n", stream->stream_idx);
	}
#else
	/* Capture the enumerated device address here (post-attach). This used to be
	 * done in usbh_uvc_stream_open(), but that now runs at usbh_uvc_init() time
	 * when the device address is not yet assigned. */
	stream->uvc_dec->dev_addr = usbh_dev_get_address(uvc->host);
	usbh_hw_uvc_prepare(stream->uvc_dec, pipe);
	usbh_hw_uvc_start(stream->uvc_dec);
#endif

	return RTK_SUCCESS;
}

/**
  * @brief  Stop the data path of a UVC stream (ACTIVE -> READY).
  *         Halts the isochronous transfer but keeps all resources allocated, so
  *         the stream can be re-started without re-opening.
  *         Data-flow (stream mechanic) back-end of the public usbh_uvc_stop().
  * @param	stream: uvc stream interface
  * @retval RTK_SUCCESS on success or if the stream is not currently active
  */
int usbh_uvc_stream_stop(usbh_uvc_stream_t *stream)
{
	if (stream->stream_state != UVC_STREAM_ACTIVE) {
		return RTK_SUCCESS;
	}
#if (USBH_UVC_USE_HW == 0)
	usbh_uvc_stream_xfer_stop(stream);
#else
	usbh_hw_uvc_stop(stream->uvc_dec);
#endif
	stream->stream_state = UVC_STREAM_READY;

	/* Promptly wake any thread blocked in usbh_uvc_get_frame() WITHOUT freeing
	 * resources. stream_state is already READY above, so on waking get_frame
	 * re-checks (state != ACTIVE) and returns NULL immediately instead of waiting
	 * out USBH_UVC_GET_FRAME_TIMEOUT (up to 1000 ms) -- this is what makes hotplug
	 * detach return promptly. On a normal stop (device still attached) the give is
	 * harmless: no caller is blocked, and the stale token is drained by the next
	 * usbh_uvc_stream_flush() in start. usbh_uvc_exit_get_frame() then waits for
	 * that call to leave, so that the following flush does not rebuild the frame
	 * lists under it. Buffers/threads/HW channels stay allocated; they are freed
	 * only by deinit. */
#if (USBH_UVC_USE_HW == 0)
	if (stream->frame_sema != NULL) {
		usb_os_sema_give(stream->frame_sema);
	}
#else
	if ((stream->uvc_dec != NULL) && (stream->uvc_dec->dec_sema != NULL)) {
		usb_os_sema_give(stream->uvc_dec->dec_sema);
	}
#endif
	usbh_uvc_exit_get_frame(stream);
	return RTK_SUCCESS;
}
