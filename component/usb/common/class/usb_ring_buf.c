/*
 * Copyright (c) 2025 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONFIG_NON_OS

/* Includes ------------------------------------------------------------------*/

#include "usb_ring_buf.h"

/* Private defines -----------------------------------------------------------*/

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static u8 usb_ring_buf_next_index(const usb_ring_buf_t *handle, u8 index);

/* Private variables ---------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Get the index following a node, wrapping at the capacity
  * @note   Compare and wrap instead of a modulo: the producer runs in ISR, once per packet,
  *         and the capacity is only known at runtime, which would cost a division
  * @param  handle: Pointer to the ring buffer control structure, with a nonzero capacity
  * @param  index: Current index, below the capacity
  * @retval Next index
  */
static u8 usb_ring_buf_next_index(const usb_ring_buf_t *handle, u8 index)
{
	u8 next = (u8)(index + 1U);

	if (next >= handle->capacity) {
		next = 0U;
	}

	return next;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Get the valid frame count
  * @param  handle: Pointer to the ring buffer control structure
  * @retval return frame count
  */
u8 usb_ring_buf_get_count(usb_ring_buf_t *handle)
{
	u8 h, t;

	if (handle->capacity == 0) {
		return 0;
	}

	h = handle->head;
	t = handle->tail;

	if (t >= h) {
		return t - h;
	} else {
		/* t < h, so the sum stays below the capacity: no wrap needed */
		return t + handle->capacity - h;
	}
}

/**
  * @brief  Check the ring buffer is empty
  * @param  handle: Pointer to the ring buffer control structure
  * @retval true if empty, false otherwise
  */
bool usb_ring_buf_is_empty(usb_ring_buf_t *handle)
{
	return (handle->head == handle->tail);
}

/**
  * @brief  Check the ring buffer is full
  * @param  handle: Pointer to the ring buffer control structure
  * @retval true if full, false otherwise
  */
bool usb_ring_buf_is_full(usb_ring_buf_t *handle)
{
	if (handle->capacity == 0) {
		return true;
	}

	return (usb_ring_buf_next_index(handle, handle->tail) == handle->head);
}

/**
  * @brief  Add a new frame to the ring buffer tail
  * @param  handle: Pointer to the ring buffer control structure
  * @param  buf: write data handle
  * @param  size: write data size
  * @param  valid: write data is valid, not zero
  * @retval RTK_SUCCESS on success, -RTK_ERR_NOMEM when the ring buffer is full
  */
int usb_ring_buf_add_tail(usb_ring_buf_t *handle, const u8 *buf, u32 size, u8 valid)
{
	usb_ring_buf_node_t *target;
	u8 cur_tail;
	u8 next_tail;

	if (usb_ring_buf_is_full(handle)) {
		return -RTK_ERR_NOMEM;
	}

	cur_tail = handle->tail;
	next_tail = usb_ring_buf_next_index(handle, cur_tail);

	target = &(handle->list_node[cur_tail]);
	//check the size
	if (size > (u32)handle->node_size) {
		size = handle->node_size;
	}
	target->buf_len = (u16)size;
	target->data_valid = valid;
	if (valid && buf) {
		usb_os_memcpy((void *)(target->buf), (const void *)buf, target->buf_len);
	}

	usb_os_mem_sync();

	handle->tail = next_tail;

	return RTK_SUCCESS;
}

/**
  * @brief  Read a frame from the ring buffer head
  * @param  handle: Pointer to the ring buffer control structure
  * @param  buffer: read data handle
  * @param  size: read max data size
  * @retval return the copy data length
  */
u32 usb_ring_buf_remove_head(usb_ring_buf_t *handle, u8 *buffer, u32 size, u8 *valid)
{
	usb_ring_buf_node_t *target;
	u8 cur_head = handle->head;
	u32 copy_len = size;

	if (usb_ring_buf_is_empty(handle)) {
		return 0;
	}

	if (buffer == NULL || size == 0) {
		return 0;
	}

	/* Pairs with the barrier before the tail update in usb_ring_buf_add_tail(): the
	 * non-empty check above read the producer's tail, so the node contents must not be
	 * read before it, or another SMP core could hand out stale frame data. */
	usb_os_mem_sync();

	target = &(handle->list_node[cur_head]);

	if (copy_len > target->buf_len) {
		copy_len = target->buf_len;
	}

	usb_os_memcpy((void *)buffer, (const void *)(target->buf), copy_len);
	target->buf_len = 0;

	if (valid) {
		*valid = target->data_valid;
	}

	usb_os_mem_sync();

	handle->head = usb_ring_buf_next_index(handle, cur_head);

	return copy_len;
}

/**
  * @brief  Get the head frame in place, without dequeuing it
  * @param  handle: Pointer to the ring buffer control structure
  * @param  len: Returns the frame length, only valid when the return value is not NULL
  * @retval Pointer to the frame data, NULL if the ring buffer is empty
  */
u8 *usb_ring_buf_peek_head(usb_ring_buf_t *handle, u32 *len)
{
	usb_ring_buf_node_t *target;

	if (usb_ring_buf_is_empty(handle)) {
		return NULL;
	}

	/* Pairs with the barrier before the tail update in usb_ring_buf_add_tail(), as in
	   remove_head(). The node stays owned by the consumer until pop_head(). */
	usb_os_mem_sync();

	target = &(handle->list_node[handle->head]);
	*len = target->buf_len;

	return target->buf;
}

/**
  * @brief  Dequeue the head frame previously read by usb_ring_buf_peek_head()
  * @param  handle: Pointer to the ring buffer control structure
  * @retval None
  */
void usb_ring_buf_pop_head(usb_ring_buf_t *handle)
{
	u8 cur_head = handle->head;

	if (usb_ring_buf_is_empty(handle)) {
		return;
	}

	handle->list_node[cur_head].buf_len = 0;

	/* The node must be fully read before the producer may reuse it */
	usb_os_mem_sync();

	handle->head = usb_ring_buf_next_index(handle, cur_head);
}

/**
  * @brief  Discard every queued frame from the consumer side
  * @param  handle: Pointer to the ring buffer control structure
  * @retval None
  */
void usb_ring_buf_drop_all(usb_ring_buf_t *handle)
{
	/* Only head moves, so a producer running on another SMP core keeps sole ownership of
	   tail. The barrier orders the tail read before the head update, as in remove_head(). */
	u8 tail = handle->tail;

	usb_os_mem_sync();

	handle->head = tail;
}

int usb_ring_buf_reset(usb_ring_buf_t *handle)
{
	usb_ring_buf_node_t *pbuf_data;
	u32 idx;

	for (idx = 0U; idx < (u32)handle->capacity; idx++) {
		pbuf_data = &(handle->list_node[idx]);
		pbuf_data->buf_len = 0U;
		pbuf_data->data_valid = 0U;
		pbuf_data->buf = handle->buffer + ((u32)handle->node_size * idx);
	}

	handle->head = 0;
	handle->tail = 0;

	return RTK_SUCCESS;
}

int usb_ring_buf_mgr_init(usb_ring_buf_t *handle, u8 cnt, u16 size, u8 cache_align)
{
	u32 item_length = size;

	if ((cnt == 0U) || (size == 0U)) {
		return -RTK_ERR_BADARG;
	}

	if (cache_align != 0U) {
		item_length = CACHE_LINE_ALIGNMENT(size);
	}

	/* node_size is a u16: a size aligned up past 0xFFFF would wrap, and fail as a 0-byte alloc */
	if (item_length > 0xFFFFU) {
		return -RTK_ERR_BADARG;
	}

	handle->buffer = (u8 *)usb_os_malloc((u32)cnt * item_length);
	if (handle->buffer == NULL) {
		return -RTK_ERR_NOMEM;
	}

	handle->list_node = (usb_ring_buf_node_t *)usb_os_malloc((u32)cnt * sizeof(usb_ring_buf_node_t));
	if (handle->list_node == NULL) {
		usb_os_mfree((void *)handle->buffer);
		handle->buffer = NULL;
		return -RTK_ERR_NOMEM;
	}

	/* Commit only after both allocs succeed, else a failed init leaves a
	 * stale nonzero capacity paired with NULL buffer/list_node. */
	handle->capacity = cnt;
	handle->node_size = (u16)item_length;

	return usb_ring_buf_reset(handle);
}

int usb_ring_buf_mgr_deinit(usb_ring_buf_t *handle)
{
	usb_os_mfree((void *)handle->buffer);
	handle->buffer = NULL;

	usb_os_mfree((void *)handle->list_node);
	handle->list_node = NULL;

	handle->capacity = 0;
	handle->node_size = 0;
	handle->head = 0;
	handle->tail = 0;

	return RTK_SUCCESS;
}

#endif /* CONFIG_NON_OS */
