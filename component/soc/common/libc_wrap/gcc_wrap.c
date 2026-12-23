/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**************************************************
 * malloc/free/realloc wrap for gcc compiler
 *
 **************************************************/
#if defined(__GNUC__)
#include <stdint.h>
#include <stddef.h> /* for size_t */
#include <stdarg.h>
#include "diag.h"
#include "os_wrapper.h"

#ifdef CONFIG_ARM_CORE_CA32
#include "cmsis_cpu.h"
#endif

void *__wrap_malloc(size_t size)
{
	return rtos_heap_types_malloc(size, 0);
}

void *__wrap_realloc(void *p, size_t size)
{
	return rtos_heap_types_realloc(p, size, 0);
}

void __wrap_free(void *p)
{
	rtos_mem_free(p);
}

void *__wrap_calloc(size_t xWantedCnt, size_t xWantedSize)
{
	return rtos_heap_types_calloc(xWantedCnt, xWantedSize, 0);
}

/* For GCC stdlib */
void *__wrap__malloc_r(void *reent, size_t size)
{
	(void) reent;
	return __wrap_malloc(size);
}

void *__wrap__realloc_r(void *reent, void *p, size_t size)
{
	(void) reent;
	return __wrap_realloc(p, size);
}

void __wrap__free_r(void *reent, void *p)
{
	(void) reent;
	__wrap_free(p);
}

void *__wrap__calloc_r(void *reent, size_t xWantedCnt, size_t xWantedSize)
{
	(void) reent;
	return __wrap_calloc(xWantedCnt, xWantedSize);
}

extern u32 CPU_InInterrupt(void);
extern int vprintf(const char *fmt, va_list ap);

__weak int rtk_printf_hook(const char *fmt, va_list ap)
{
	(void)fmt;
	(void)ap;
	return -1;
}

int __wrap_printf(const char *__restrict fmt, ...)
{
	int ret;
	va_list ap;

#if defined(CONFIG_LIBC_WRAP_NO_OS)
	/* image3: no OS mutex/scheduler and no newlib stdio locks, use the ROM print */
	va_start(ap, fmt);
	ret = DiagVprintf(fmt, ap);
	va_end(ap);
	return ret;
#else

#ifdef CONFIG_ARM_CORE_CA32
	extern rtos_mutex_t log_mutex;
	u32 irq_masked = __get_CPSR() & CPSR_I_Msk;
	u32 in_isr = CPU_InInterrupt();
	/* Only lock when the scheduler is running: taking a mutex while it is
	 * suspended asserts/hangs. Snapshot so give mirrors take exactly. */
	u32 mutex_taken = 0;
	if ((!irq_masked) && (!in_isr) && (log_mutex != NULL) && (rtos_sched_get_state() == RTOS_SCHED_RUNNING) && (rtos_get_critical_state() == 0)) {
		mutex_taken = (rtos_mutex_take(log_mutex, RTOS_MAX_DELAY) == RTK_SUCCESS);
	}
#endif

	va_start(ap, fmt);
	ret = rtk_printf_hook(fmt, ap);
	if (ret < 0) {
		/* hook not installed or declined; fall back to UART / libc.
		 * vprintf()/fflush() take newlib's stdout lock (blocking); avoid it when
		 * suspended / in a critical section / ISR - use lock-free DiagVprintf. */
#ifdef CONFIG_ARM_CORE_CA32
		if (irq_masked || in_isr || rtos_sched_get_state() != RTOS_SCHED_RUNNING || rtos_get_critical_state() > 0) {
			ret = DiagVprintf(fmt, ap);
		}
#else
		if (CPU_InInterrupt() || rtos_sched_get_state() != RTOS_SCHED_RUNNING || rtos_get_critical_state() > 0) {
			ret = DiagVprintf(fmt, ap);
		}
#endif
		else {
			ret = vprintf(fmt, ap);
			fflush(stdout);
		}
	}
	va_end(ap);

#ifdef CONFIG_ARM_CORE_CA32
	if (mutex_taken) {
		rtos_mutex_give(log_mutex);
	}
#endif

	return ret;
#endif
}
#endif
