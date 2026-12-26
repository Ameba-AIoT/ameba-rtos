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
#include "usbd_dfu.h"
#include "usb_app.h"
#include "example_usbd_dfu.h"

/* Private defines -----------------------------------------------------------*/

#define USBD_DFU_DEMO_BUF_SIZE      (USBD_DFU_DEFAULT_XFER_SIZE * 4U)  /* 4 KB */
#define USBD_DFU_DEMO_WRITE_POLL_MS 1U  /* write_task needs a scheduler tick even for RAM memcpy */

// Thread priorities
#define DFU_INIT_THREAD_PRIORITY                  5
#define DFU_RECONF_THREAD_PRIORITY                4

// Thread stack sizes
#define DFU_INIT_THREAD_STACK_SIZE                768U
#define DFU_RECONF_THREAD_STACK_SIZE              768U
#define DFU_WRITE_TASK_STACK_SIZE                 1024U
#define DFU_MANIFEST_TASK_STACK_SIZE              1024U
#define DFU_REENUM_TASK_STACK_SIZE                1024U

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int dfu_cb_init(void);
static int dfu_cb_deinit(void);
static int dfu_cb_write(u16 block_num, u8 *buf, u32 len);
static int dfu_cb_read(u16 block_num, u8 *buf, u32 max_len);
static void dfu_cb_manifest(void);
static void dfu_cb_detach(void);
#ifdef CONFIG_USBD_DFU_WILL_DETACH
static void dfu_cb_reconf(void);
#endif

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "DFU";

static const usbd_config_t dfu_cfg = {
	.isr_priority = INT_PRI_MIDDLE,
	.diag_enable = 1,
	.info = {
		.prod_str = "Realtek DFU Device",
	},
#if defined(CONFIG_AMEBASMART) || defined(CONFIG_AMEBAD) || defined(CONFIG_AMEBADPLUS)
	.nptx_max_epmis_cnt = 1U,
#elif defined(CONFIG_AMEBAGREEN2)
	/* DFIFO total 1024 DWORD, resv 12 DWORD for DMA addr, EP0 fixed 32 DWORD */
	.rx_fifo_depth  = 980U,
	.ptx_fifo_depth = {0U, 0U, 0U, 0U, 0U,},
#elif defined(CONFIG_RLE1509)
	/*DFIFO total 1024 DWORD, resv 48 DWORD and EP0 fixed 32 DWORD*/
	.rx_fifo_depth  = 944U,
	.ptx_fifo_depth = {0U, 0U, 0U, 0U, 0U,},
#elif defined(CONFIG_AMEBAPRO3)
	.rx_fifo_depth  = 1664U,
	.ptx_fifo_depth = {256U, 32U, 16U,},
#endif
};

static u8  dfu_demo_fw_buf[USBD_DFU_DEMO_BUF_SIZE];
/* Written by write() (write_task context), read by read() (ISR context), i.e.
 * two different cores under SMP: never cache it across the two reads below */
static volatile u32 dfu_demo_fw_len;

#ifdef CONFIG_USBD_DFU_WILL_DETACH
static rtos_sema_t dfu_reconf_sema;
/* Set by the reconf thread while the stack is torn down, so that a stop racing a failed
   reinit does not deinit it twice */
static volatile u8 dfu_stack_down;
#endif

/* Start/stop state: the reconf thread (or, without it, the start entry) owns the running
   stack, example_usbd_dfu_stop() asks it to leave through quit and joins it */
static usb_app_ctx_t dfu_app;

static const usbd_dfu_cb_t dfu_cb = {
	.init           = dfu_cb_init,
	.deinit         = dfu_cb_deinit,
	.write          = dfu_cb_write,
	.read           = dfu_cb_read,
	.manifest       = dfu_cb_manifest,
	.detach         = dfu_cb_detach,
#ifdef CONFIG_USBD_DFU_WILL_DETACH
	.reconf         = dfu_cb_reconf,
#endif
};

static const usbd_dfu_config_t dfu_class_cfg = {
	/* Sized for the demo RAM-buffer callbacks. Recheck for a flash-backed writer or a new
	 * manifest callback. The re-enumeration callback is enabled by CONFIG_USBD_DFU_WILL_DETACH. */
	.write_task_stack_size = DFU_WRITE_TASK_STACK_SIZE,
	.manifest_task_stack_size = DFU_MANIFEST_TASK_STACK_SIZE,
	.reenum_task_stack_size = DFU_REENUM_TASK_STACK_SIZE,
	/* Use class defaults for the remaining fields. */
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

static int dfu_cb_init(void)
{
	memset((void *)dfu_demo_fw_buf, 0, USBD_DFU_DEMO_BUF_SIZE);
	dfu_demo_fw_len = 0U;
	RTK_LOGS(TAG, RTK_LOG_INFO, "Init\n");
	return RTK_SUCCESS;
}

static int dfu_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Deinit\n");
	return RTK_SUCCESS;
}

/*
 * write() is called from the DFU write_task context — blocking is permitted.
 */
static int dfu_cb_write(u16 block_num, u8 *buf, u32 len)
{
	u32 offset = (u32)block_num * USBD_DFU_DEFAULT_XFER_SIZE;
	u32 end;

	if (offset + len > USBD_DFU_DEMO_BUF_SIZE) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Write out of range: blk=%u len=%u\n", block_num, len);
		return -RTK_ERR_BADARG;
	}
	memcpy((void *)(dfu_demo_fw_buf + offset), (const void *)buf, len);
	end = offset + len;
	if (end > dfu_demo_fw_len) {
		dfu_demo_fw_len = end;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Write blk %u offset %u len %u (total %u B)\n",
			 block_num, offset, len, dfu_demo_fw_len);
	return RTK_SUCCESS;
}

/*
 * read() is called from ISR context (UPLOAD SETUP handler) — must not block.
 */
static int dfu_cb_read(u16 block_num, u8 *buf, u32 max_len)
{
	u32 offset = (u32)block_num * USBD_DFU_DEFAULT_XFER_SIZE;
	u32 remaining;
	/* Snapshot the length once: write() may extend it concurrently on another
	 * core, and re-reading it between the bound check and the subtraction below
	 * could underflow remaining into a huge memcpy */
	u32 len = dfu_demo_fw_len;

	if (offset >= len) {
		return 0;  /* EOF */
	}
	remaining = len - offset;
	if (remaining > max_len) {
		remaining = max_len;
	}
	memcpy((void *)buf, (const void *)(dfu_demo_fw_buf + offset), remaining);
	return (int)remaining;
}

/*
 * manifest() is called from manifest_task context — blocking is permitted.
 */
static void dfu_cb_manifest(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Manifest OK (%u B in RAM)\n", dfu_demo_fw_len);
}

/*
 * detach() is called from ISR context when the host issues DFU_DETACH in
 * Run-Time mode (appIDLE), so it only records minimal state; nothing to do in this demo.
 * reconf() logs the re-enumeration in task context.
 */
static void dfu_cb_detach(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DFU detach\n");
}

#ifdef CONFIG_USBD_DFU_WILL_DETACH
/*
 * reconf() is called from the driver's reconf_task (task context) after the
 * GETSTATUS response has been transmitted.  Signal dfu_reconf_thread to
 * perform the deinit/init re-enumeration cycle.
 */
static void dfu_cb_reconf(void)
{
	rtos_sema_give(dfu_reconf_sema);
}
#endif /* CONFIG_USBD_DFU_WILL_DETACH */

#ifdef CONFIG_USBD_DFU_WILL_DETACH
static void dfu_reconf_thread(void *param)
{
	int ret;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* C-2: the USB OTG ISR is delivered on CPU0 (GIC ITARGETSR pins every SPI to
	   core 0). Pinning the thread that deinits/reinits the stack to CPU0 puts it on
	   the same core as the ISR, so deinit's local interrupt disable is meaningful
	   again under SMP.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		ret = rtos_sema_take(dfu_reconf_sema, RTOS_SEMA_MAX_COUNT);
		if (dfu_app.quit != 0U) {
			/* Stop requested: the stack is still up, example_usbd_dfu_stop() tears it down */
			break;
		}
		if (ret != RTK_SUCCESS) {
			/* Unexpected: tear the stack down here as well, so that the sema has
			   no producer left when it is freed */
			usbd_dfu_deinit();
			usbd_deinit();
			dfu_stack_down = 1U;
			break;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "Reconf: re-enumerating\n");
		usbd_dfu_deinit();
		usbd_deinit();
		dfu_stack_down = 1U;
		//RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());
		ret = usbd_init(&dfu_cfg);
		if (ret != RTK_SUCCESS) {
			break;
		}
		ret = usbd_dfu_init(&dfu_cb, &dfu_class_cfg);
		if (ret != RTK_SUCCESS) {
			usbd_deinit();
			break;
		}
		usbd_dfu_set_write_poll_ms(USBD_DFU_DEMO_WRITE_POLL_MS);
		dfu_stack_down = 0U;
	}

	if (dfu_stack_down != 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Reconf thread fail\n");
		/* The stack is fully deinited here, no reconf() can give the sema any more */
		if (usb_app_ctx_claim_stop(&dfu_app) != 0U) {
			/* No stop is in flight: this thread is the only worker, finish the teardown */
			rtos_sema_delete(dfu_reconf_sema);
			dfu_reconf_sema = NULL;
			usb_app_ctx_end(&dfu_app);
			rtos_task_delete(NULL);
		}
	}
	usb_app_ctx_leave(&dfu_app);
	rtos_task_delete(NULL);
}
#endif /* CONFIG_USBD_DFU_WILL_DETACH */

/**
  * @brief  Bring the stack and the worker thread up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int dfu_start(void)
{
	int ret;
#ifdef CONFIG_USBD_DFU_WILL_DETACH
	rtos_task_t reconf_task;
#endif

	ret = usb_app_ctx_begin(&dfu_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

#ifdef CONFIG_USBD_DFU_WILL_DETACH
	dfu_stack_down = 0U;
	ret = rtos_sema_create(&dfu_reconf_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto exit;
	}
#endif

	ret = usbd_init(&dfu_cfg);
	if (ret != RTK_SUCCESS) {
		goto exit;
	}

	ret = usbd_dfu_init(&dfu_cb, &dfu_class_cfg);
	if (ret != RTK_SUCCESS) {
		usbd_deinit();
		goto exit;
	}

	usbd_dfu_set_write_poll_ms(USBD_DFU_DEMO_WRITE_POLL_MS);

#ifdef CONFIG_USBD_DFU_WILL_DETACH
	/* Created last: it owns the stack once running, so nothing after it can fail */
	ret = rtos_task_create(&reconf_task, "dfu_reconf_thread", dfu_reconf_thread, NULL,
						   DFU_RECONF_THREAD_STACK_SIZE, DFU_RECONF_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		usbd_dfu_deinit();
		usbd_deinit();
		goto exit;
	}
#endif

	return RTK_SUCCESS;

exit:
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBD DFU demo aborted\n");
#ifdef CONFIG_USBD_DFU_WILL_DETACH
	rtos_sema_delete(dfu_reconf_sema);
	dfu_reconf_sema = NULL;
#endif
	usb_app_ctx_end(&dfu_app);

	return ret;
}

static void example_usbd_dfu_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbd_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	if (dfu_start() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Start fail\n");
	}
	rtos_task_delete(NULL);
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the DFU device, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbd_dfu_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD DFU demo start\n");

	return dfu_start();
}

/**
  * @brief  Stop the DFU device and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if the worker did not leave in time
  */
int example_usbd_dfu_stop(void)
{
	if (usb_app_ctx_claim_stop(&dfu_app) == 0U) {
		/* Idle, or the worker found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&dfu_app);
	}

#ifdef CONFIG_USBD_DFU_WILL_DETACH
	rtos_sema_give(dfu_reconf_sema);
	if (usb_app_ctx_join(&dfu_app, 1U) != RTK_SUCCESS) {
		/* The worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}
	/* The worker lost the claim after a failed reinit: the stack is already down */
	if (dfu_stack_down == 0U)
#endif
	{
		/* Stops the driver's reconf_task, the last producer of dfu_reconf_sema */
		usbd_dfu_deinit();
		usbd_deinit();
	}
#ifdef CONFIG_USBD_DFU_WILL_DETACH
	rtos_sema_delete(dfu_reconf_sema);
	dfu_reconf_sema = NULL;
#endif
	usb_app_ctx_end(&dfu_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD DFU demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Example entry: start the DFU device from its own thread
  * @retval None
  */
void example_usbd_dfu(void)
{
	int status;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD DFU demo start\n");

	status = rtos_task_create(&task, "usbd_dfu_thread", example_usbd_dfu_thread, NULL,
							  DFU_INIT_THREAD_STACK_SIZE, DFU_INIT_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBD DFU thread fail\n");
	}
}
