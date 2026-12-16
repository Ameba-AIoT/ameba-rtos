/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USB_OS_H
#define USB_OS_H

/* Includes ------------------------------------------------------------------*/

#include "platform_autoconf.h"
#include <string.h>
#include "basic_types.h"
#include "ameba.h"
#ifndef CONFIG_NON_OS
#include "os_wrapper.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup USB_Common_API USB Common API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Common_Constants USB Common Constants
 * @{
 */
/** @defgroup USB_Common_OS_Constants USB OS Constants
 *  @brief Timeout and alignment definitions of the USB OS abstraction.
 *  @{
 */

/**
 * @brief Timeout value making a queue or semaphore wait block until it is served.
 */
#ifndef CONFIG_NON_OS
#define USB_OS_WAIT_FOREVER		(RTOS_MAX_TIMEOUT)
#endif

/**
 * @brief Ensures a variable is aligned to the cache line size for DMA operations.
 * @details This is critical for DMA buffers to prevent data corruption due to
 *          cache coherency issues.
 */
#ifndef USB_DMA_ALIGNED
#define USB_DMA_ALIGNED		__attribute__((aligned(CACHE_LINE_SIZE)))
#endif

/** @} End of USB_Common_OS_Constants group */
/** @} End of USB_Common_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Common_Types USB Common Types
 * @{
 */
/** @defgroup USB_Common_OS_Types USB OS Types
 *  @brief Abstracted OS object types of the USB OS abstraction.
 *  @{
 */

/**
 * @brief Type definitions for abstracting OS objects.
 * @{
 */
#ifndef CONFIG_NON_OS
typedef rtos_mutex_t usb_os_lock_t;   /**< Abstracted type for a mutex or lock. */
typedef rtos_sema_t usb_os_sema_t;    /**< Abstracted type for a semaphore. */
typedef rtos_queue_t usb_os_queue_t;  /**< Abstracted type for a message queue. */
typedef rtos_task_t usb_os_task_t;    /**< Abstracted type for a task handle. */
#endif
/** @} */

/** @} End of USB_Common_OS_Types group */
/** @} End of USB_Common_Types group */

/* Exported macros -----------------------------------------------------------*/

/** @addtogroup USB_Common_Constants USB Common Constants
 * @{
 */
/** @defgroup USB_Common_OS_Macros USB OS Macros
 *  @brief Alignment and byte access helpers of the USB OS abstraction.
 *  @{
 */

/**
 * @brief Checks if a memory address is aligned to the cache line size.
 * @param x: The memory address to check.
 * @return Non-zero if aligned, 0 otherwise.
 */
#ifndef USB_IS_MEM_DMA_ALIGNED
#define USB_IS_MEM_DMA_ALIGNED(x)		(((u32)(x) & ((CACHE_LINE_SIZE)-1)) == 0)
#endif

/**
 * @brief Extracts the low byte from a 16-bit value.
 * @param x: The 16-bit value.
 * @return The low byte (u8).
 */
#ifndef USB_LOW_BYTE
#define USB_LOW_BYTE(x)		((u8)((x) & 0x00FFU))
#endif

/**
 * @brief Extracts the high byte from a 16-bit value.
 * @param x: The 16-bit value.
 * @return The high byte (u8).
 */
#ifndef USB_HIGH_BYTE
#define USB_HIGH_BYTE(x)	((u8)(((x) >> 8) & 0x00FFU))
#endif

/** @} End of USB_Common_OS_Macros group */
/** @} End of USB_Common_Constants group */

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Common_Functions USB Common Functions
 * @{
 */
/** @defgroup USB_Common_OS_Functions USB OS Functions
 *  @brief Memory, lock, semaphore, queue and timing wrappers of the USB OS abstraction.
 *  @{
 */

/**
 * @brief Delays execution for a specified number of milliseconds.
 * @param[in] ms: The duration to sleep in milliseconds.
 */
void usb_os_sleep_ms(u32 ms);

/**
 * @brief Delays execution for a specified number of microseconds.
 * @param[in] us: The duration to delay in microseconds.
 */
void usb_os_delay_us(u32 us);

/**
 * @brief Gets the current time stamp in milliseconds.
 * @return The current time stamp in milliseconds.
 */
u32 usb_os_get_timestamp_ms(void);

/**
 * @brief Gets the current time stamp in microseconds.
 * @return The current time stamp in microseconds.
 */
u64 usb_os_get_timestamp_us(void);

/**
  * @brief  Gets the current time tick.
  * @param  speed: Bus speed; a tick is 125 us at USB_SPEED_HIGH, 1 ms otherwise.
  * @retval The current time tick.
  */
u32 usb_os_get_time_tick(u8 speed);

/**
 * @brief Fills a block of memory with a specified value.
 * @param[out] buf: Pointer to the memory block to fill.
 * @param[in] val: The value to be set.
 * @param[in] size: The number of bytes to be set to the value.
 */
void usb_os_memset(void *buf, u8 val, u32 size);

/**
 * @brief Copies a block of memory from a source to a destination.
 * @param[out] dst: Pointer to the destination array where the content is to be copied.
 * @param[in] src: Pointer to the source of data to be copied.
 * @param[in] size: The number of bytes to copy.
 */
void usb_os_memcpy(void *dst, const void *src, u32 size);

/**
 * @brief Issues a full memory barrier.
 * @details Every memory access before the call completes before any access after it, as seen
 *          by other cores and bus masters. Use it to publish data shared between task and ISR
 *          contexts that may run on different SMP cores.
 */
void usb_os_mem_sync(void);

#ifndef CONFIG_NON_OS
/**
 * @brief Allocates a block of memory from the heap.
 * @param[in] size: The size of the memory block to allocate, in bytes.
 * @return A pointer to the allocated memory, or NULL if the request fails.
 */
void *usb_os_malloc(u32 size);

/**
 * @brief Frees a previously allocated block of memory.
 * @param[in] handle: A pointer to the memory block to be freed.
 */
void usb_os_mfree(void *handle);

/**
 * @brief Creates a new mutex.
 * @param[out] lock: Pointer to the mutex handle to be created.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_lock_create(usb_os_lock_t *lock);

/**
 * @brief Deletes a mutex.
 * @param[in] lock: The mutex handle to be deleted.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_lock_delete(usb_os_lock_t lock);

/**
 * @brief Acquires a mutex (locks it).
 * @param[in] lock: The mutex handle to be acquired.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_lock(usb_os_lock_t lock);

/**
 * @brief Releases a mutex (unlocks it).
 * @param[in] lock: The mutex handle to be released.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_unlock(usb_os_lock_t lock);

/**
 * @brief Enters the USB critical section (disables interrupts, and takes the USB spinlock under SMP).
 * @note  Usable in task and ISR context. Nests on the same core: calling it again while
 *        already inside, e.g. from a class callback of an ISR running with isr_in_critical,
 *        only counts the nesting. It cannot fail.
 */
void usb_os_enter_critical(void);

/**
 * @brief Exits the USB critical section, restoring interrupts on the outermost level only.
 */
void usb_os_exit_critical(void);

/**
 * @brief Tells whether the caller runs in interrupt context.
 * @return true in interrupt context, false in task context.
 */
bool usb_os_is_in_interrupt(void);

/**
 * @brief Atomically increments a counter shared across cores and contexts.
 * @note  Lock free and usable from any context, without the interrupt latency of
 *        @ref usb_os_enter_critical(). Full barrier on both sides.
 * @param[in,out] cnt: Counter to increment.
 */
void usb_os_atomic_inc(volatile u32 *cnt);

/**
 * @brief Atomically decrements a counter shared across cores and contexts.
 * @note  See @ref usb_os_atomic_inc().
 * @param[in,out] cnt: Counter to decrement.
 */
void usb_os_atomic_dec(volatile u32 *cnt);

/**
 * @brief Atomically reads a counter shared across cores and contexts.
 * @note  Full barrier: the stores the other core made before its last update are visible.
 * @param[in] cnt: Counter to read.
 * @return Current value.
 */
u32 usb_os_atomic_load(const volatile u32 *cnt);

/**
 * @brief Creates a new binary semaphore, initially empty.
 * @param[out] sema: Pointer to the semaphore handle to be created.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_sema_create(usb_os_sema_t *sema);

/**
 * @brief Creates a new counting semaphore.
 * @details The handle is released and used with the same calls as a binary semaphore:
 *          @ref usb_os_sema_delete, @ref usb_os_sema_take and @ref usb_os_sema_give.
 * @param[out] sema: Pointer to the semaphore handle to be created.
 * @param[in] init_count: Initial count, no greater than max_count.
 * @param[in] max_count: Maximum count, at least 1.
 * @return RTK_SUCCESS on success, -RTK_ERR_BADARG on invalid counts, RTK_FAIL if it cannot be created.
 */
int usb_os_sema_create_with_count(usb_os_sema_t *sema, u32 init_count, u32 max_count);

/**
 * @brief Deletes a semaphore.
 * @param[in] sema: The semaphore handle to be deleted.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_sema_delete(usb_os_sema_t sema);

/**
 * @brief Acquires a semaphore.
 * @param[in] sema: The semaphore handle to acquire.
 * @param[in] timeout_ms: The maximum time in milliseconds to wait for the semaphore.
 * @return RTK_SUCCESS on success, RTK_FAIL on failure or timeout.
 */
int usb_os_sema_take(usb_os_sema_t sema, u32 timeout_ms);

/**
 * @brief Releases a semaphore.
 * @param[in] sema: The semaphore handle to release.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_sema_give(usb_os_sema_t sema);

/**
 * @brief Creates a new message queue.
 * @param[out] queue: Pointer to the queue handle to be created.
 * @param[in] msg_num: The maximum number of messages the queue can hold.
 * @param[in] msg_size: The size of each message in bytes.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_queue_create(usb_os_queue_t *queue, u32 msg_num, u32 msg_size);

/**
 * @brief Deletes a message queue.
 * @param[in] queue: The queue handle to be deleted.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_queue_delete(usb_os_queue_t queue);

/**
 * @brief Sends a message to a queue.
 * @param[in] queue: The handle of the target queue.
 * @param[in] msg: A pointer to the message to be sent.
 * @param[in] wait_ms: The maximum time in milliseconds to wait if the queue is full.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_queue_send(usb_os_queue_t queue, void *msg, u32 wait_ms);

/**
 * @brief Receives a message from a queue.
 * @param[in] queue: The handle of the target queue.
 * @param[out] msg: A pointer to a buffer to store the received message.
 * @param[in] wait_ms: The maximum time in milliseconds to wait if the queue is empty.
 * @return RTK_SUCCESS on success, RTK_FAIL on failure or timeout.
 */
int usb_os_queue_receive(usb_os_queue_t queue, void *msg, u32 wait_ms);

/**
 * @brief Sends a message to the front of a queue, so it is received before the queued ones.
 * @param[in] queue: The handle of the target queue.
 * @param[in] msg: A pointer to the message to be sent.
 * @param[in] wait_ms: The maximum time in milliseconds to wait if the queue is full.
 * @return RTK_SUCCESS on success, non-zero on failure
 */
int usb_os_queue_send_to_front(usb_os_queue_t queue, void *msg, u32 wait_ms);

/**
 * @brief Gets the handle of the calling task.
 * @return The task handle, NULL before the scheduler runs.
 */
usb_os_task_t usb_os_task_get_current(void);

/**
 * @brief Gets the size of the free heap memory.
 * @return The number of free bytes in the heap.
 */
u32 usb_os_get_free_heap_size(void);
#endif

/** @} End of USB_Common_OS_Functions group */
/** @} End of USB_Common_Functions group */

/** @} End of USB_Common_API group */

#ifdef __cplusplus
}
#endif

#endif /* USB_OS_H */
