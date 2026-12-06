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
#include "usbh_dfu.h"
#include "usb_app.h"
#include "example_usbh_dfu.h"

/* Private defines -----------------------------------------------------------*/

/* Fixed firmware size for DFU download/upload test */
#define USBH_DFU_DEMO_FW_SIZE                    2048U

/* Long run: download, upload and verify again on the same device until it is gone, with this idle
   time between two cycles. A device that is not manifestation tolerant resets after the download,
   its next attach starts the next cycle. */
#define USBH_DFU_CYCLE_DELAY_MS                   1000U

// Thread priorities
#define USBH_DFU_INIT_THREAD_PRIORITY             1
#define USBH_DFU_TEST_THREAD_PRIORITY             1
#define USBH_DFU_MAIN_TASK_PRIORITY               5
// Thread stack sizes
#define USBH_DFU_INIT_THREAD_STACK_SIZE           768U
/* The transfers, their control requests and the block callbacks run in this thread */
#define USBH_DFU_TEST_THREAD_STACK_SIZE           1024U
#define USBH_DFU_MAIN_TASK_STACK_SIZE             1024U

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static void dfu_cb_attached(void);
static void dfu_cb_detached(void);
static int dfu_cb_get_block(u16 block_num, u8 *buf, u32 max_len);
static int dfu_cb_recv_block(u16 block_num, u8 *buf, u32 len);
static void dfu_cb_process(usb_host_t *host, u8 msg);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "DFU";

static const usbh_config_t usbh_cfg = {
	.speed                = USB_SPEED_HIGH,
	.isr_priority         = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_DFU_MAIN_TASK_STACK_SIZE,
	.main_task_priority   = USBH_DFU_MAIN_TASK_PRIORITY,
	.tick_source          = USBH_SOF_TICK,
#if defined(CONFIG_AMEBAGREEN2)
	/* FIFO total 1024 DWORD, resv 12 DWORD for DMA */
	.rx_fifo_depth   = 500,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth  = 256,
#elif defined(CONFIG_RLE1509)
	/* FIFO total 1024 DWORD, resv 48 DWORD */
	.rx_fifo_depth   = 464,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth  = 256,
#elif defined(CONFIG_AMEBAL2)
	/* FIFO total depth is 1024 DWORD, reserve 11 DWORD for DMA addr */
	.rx_fifo_depth   = 501,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth  = 256,
#elif defined(CONFIG_AMEBAPRO3)
	/* FIFO total depth is 2232 DWORD, resv 8 DWORD for DMA addr */
	.rx_fifo_depth   = 1712,
	.nptx_fifo_depth = 256,
	.ptx_fifo_depth  = 256,
#endif
};

static u8  dfu_demo_fw[USBH_DFU_DEMO_FW_SIZE];
static u32 dfu_demo_fw_size;
/* Upload block size, learned from block 0. Blocks are wTransferSize bytes, which the device
   chooses and may be smaller than USBH_DFU_DEFAULT_XFER_SIZE; only the last one is short. */
static u32 dfu_demo_up_blk_size;

static rtos_sema_t dfu_attach_sema;
/* 1 from the attach to the detach callback */
static volatile u8 dfu_is_attached;
/* Long run totals, kept across replugs */
static u32 dfu_cycle_cnt;
static u32 dfu_cycle_pass;
/* Set by recv_block, which runs in the test thread, on a block that does not match the downloaded image */
static u8 dfu_verify_err;

/* Start/stop state: example_usbh_dfu_stop() asks the test thread to leave through quit, joins it
   and tears the stack down */
static usb_app_ctx_t dfu_app;

static const usbh_dfu_cb_t dfu_cb = {
	.attached        = dfu_cb_attached,
	.detached        = dfu_cb_detached,
	.get_block       = dfu_cb_get_block,
	.recv_block      = dfu_cb_recv_block,
};

static const usbh_dfu_config_t dfu_class_cfg = {
	/* xfer_size left 0 takes the class default. */
};

static const usbh_cb_t usbh_usr_cb = {
	.event = dfu_cb_process
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

static void dfu_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACH\n");
	dfu_is_attached = 1U;
	rtos_sema_give(dfu_attach_sema);
}

static void dfu_cb_detached(void)
{
	/* A transfer in progress returns -RTK_ERR_IO to the test thread */
	RTK_LOGS(TAG, RTK_LOG_INFO, "DETACH\n");
	dfu_is_attached = 0U;
}

static int dfu_cb_get_block(u16 block_num, u8 *buf, u32 max_len)
{
	/* max_len is the negotiated wTransferSize, the same for every block of a download, and
	   every block but the last is full, so it also gives the image offset. */
	u32 offset = (u32)block_num * max_len;
	u32 remaining;

	if (offset >= dfu_demo_fw_size) {
		return 0;  /* EOF */
	}
	remaining = dfu_demo_fw_size - offset;
	if (remaining > max_len) {
		remaining = max_len;
	}
	memcpy((void *)buf, (const void *)(dfu_demo_fw + offset), remaining);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Send blk %u offset %u/%u B\n",
			 block_num, offset, dfu_demo_fw_size);
	return (int)remaining;
}

static int dfu_cb_recv_block(u16 block_num, u8 *buf, u32 len)
{
	u32 offset;

	/* A short block 0 ends the upload, so no later block depends on its length. */
	if (block_num == 0U) {
		dfu_demo_up_blk_size = len;
	}
	offset = (u32)block_num * dfu_demo_up_blk_size;

	RTK_LOGS(TAG, RTK_LOG_DEBUG, "Recv blk %u len %u\n", block_num, len);
	/* Verify the uploaded data matches what was downloaded. Data past the end of the image
	   is a mismatch too: the device returned more than it was given. */
	if ((offset + len > dfu_demo_fw_size) || (memcmp(buf, dfu_demo_fw + offset, len) != 0)) {
		dfu_verify_err = 1U;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Verify blk %u FAIL\n", block_num);
	} else {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Verify blk %u OK\n", block_num);
	}
	return RTK_SUCCESS;
}

static void dfu_cb_process(usb_host_t *host, u8 msg)
{
	UNUSED(host);

	switch (msg) {
	case USBH_EVENT_DISCONNECTED:
		break;
	case USBH_EVENT_CONNECTED:
		break;
	default:
		break;
	}
}

/**
  * @brief  Delete the semaphores, safe on the ones never created
  * @retval None
  */
static void dfu_free_resource(void)
{
	rtos_sema_delete(dfu_attach_sema);
	dfu_attach_sema = NULL;
}

/**
  * @brief  Tear the stack down, then the semaphores the class callbacks give
  * @retval None
  */
static void dfu_teardown(void)
{
	usbh_stop();
	usbh_dfu_deinit();
	usbh_deinit();
	dfu_free_resource();
}

/**
  * @brief  One long run cycle: download a new pattern, then upload it back and verify it
  * @param  attr: DFU functional attributes of the device
  * @retval RTK_SUCCESS, or the failure
  */
static int dfu_cycle(u8 attr)
{
	int ret;
	u32 i;

	/* A pattern of its own per cycle, so an upload can not pass on what an earlier cycle left */
	for (i = 0U; i < dfu_demo_fw_size; i++) {
		dfu_demo_fw[i] = (u8)((i + dfu_cycle_cnt) & 0xFFU);
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Downloading %u bytes...\n", dfu_demo_fw_size);
	/* Runs the whole download in this thread. A stop meanwhile aborts it through usbh_dfu_abort() */
	ret = usbh_dfu_download();
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Download fail: %d, skip upload\n", ret);
		return ret;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Download OK\n");

	/* Upload firmware back from device for verification.
	 * Only possible when device supports upload AND is manifestation tolerant
	 * (TOL=1: device returns to dfuIDLE after manifest; TOL=0: device enters
	 * MANIFEST-WAIT-RESET and detaches, upload not possible). */
	if (((attr & USB_DFU_ATTR_MANIFEST_TOL) == 0U) || ((attr & USB_DFU_ATTR_CAN_UPLOAD) == 0U)) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Skip upload: %s\n",
				 (attr & USB_DFU_ATTR_CAN_UPLOAD) ? "non-tolerant device" : "no upload support");
		return RTK_SUCCESS;
	}
	if (dfu_app.quit != 0U) {
		return -RTK_ERR_IO;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Uploading for verification...\n");
	dfu_verify_err = 0U;
	ret = usbh_dfu_upload();
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Upload fail: %d\n", ret);
	} else if (dfu_verify_err != 0U) {
		/* The transfer itself succeeded, so the class reported OK: only the data differs. */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Upload verify fail\n");
		ret = RTK_FAIL;
	} else {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Upload OK\n");
	}

	return ret;
}

/**
  * @brief  Test thread: one long run per attached device, until a stop
  * @param  param: Unused
  * @retval None
  */
static void example_usbh_dfu_test_thread(void *param)
{
	int ret;
	u8 attr;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* The USB OTG ISR is delivered on CPU0: the GIC pins every SPI to core 0
	   (ITARGETSR is written to 0x01010101 in arm_gic.c gic_dist_init). This thread
	   drives the transfers, so pinning it to CPU0 puts it on the same core as the ISR.
	   No state lock is needed in this example: this thread runs the transfers, stop only
	   calls usbh_dfu_abort(), which the class serializes, and joins it before the teardown.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	RTK_LOGS(TAG, RTK_LOG_INFO, "Wait for device attach\n");
	for (;;) {
		/* Unbounded: no device costs no CPU. Stop wakes this wait through the sema. A count left by a
		   device that already left just finds it gone and waits again. */
		rtos_sema_take(dfu_attach_sema, RTOS_SEMA_MAX_COUNT);
		if (dfu_app.quit != 0U) {
			break;
		}
		if (dfu_is_attached == 0U) {
			continue;
		}

		/* Check if device supports download */
		attr = usbh_dfu_get_attr();
		if (!(attr & USB_DFU_ATTR_CAN_DNLOAD)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Device does not support DFU_DNLOAD\n");
			continue;
		}

		while ((dfu_is_attached != 0U) && (dfu_app.quit == 0U)) {
			ret = dfu_cycle(attr);
			if (dfu_app.quit != 0U) {
				break;
			}
			if ((ret != RTK_SUCCESS) && (dfu_is_attached == 0U)) {
				/* Cut short by an unplug: not a verdict on the device */
				break;
			}
			dfu_cycle_cnt++;
			if (ret == RTK_SUCCESS) {
				dfu_cycle_pass++;
			}
			RTK_LOGS(TAG, RTK_LOG_INFO, "Cycle %u %s: total pass %u fail %u, heap 0x%x\n", dfu_cycle_cnt, (ret == RTK_SUCCESS) ? "PASS" : "FAIL",
					 dfu_cycle_pass, dfu_cycle_cnt - dfu_cycle_pass, rtos_mem_get_free_heap_size());
			if ((attr & USB_DFU_ATTR_MANIFEST_TOL) == 0U) {
				/* The device resets to run the new image: the next cycle waits for its next attach */
				break;
			}
			rtos_time_delay_ms(USBH_DFU_CYCLE_DELAY_MS);
		}
		if (dfu_app.quit != 0U) {
			break;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "Wait for device re-attach\n");
	}

	usb_app_ctx_leave(&dfu_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Bring the stack and the test thread up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int dfu_start(void)
{
	int ret;
	rtos_task_t task;

	ret = usb_app_ctx_begin(&dfu_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ret = rtos_sema_create(&dfu_attach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create sema fail\n");
		goto exit;
	}

	/* Use fixed firmware size for DFU download/upload test, each cycle fills its own pattern */
	dfu_demo_fw_size = USBH_DFU_DEMO_FW_SIZE;
	RTK_LOGS(TAG, RTK_LOG_INFO, "FW size: %u B\n", dfu_demo_fw_size);
	dfu_is_attached = 0U;
	dfu_cycle_cnt = 0U;
	dfu_cycle_pass = 0U;

	ret = usbh_init(&usbh_cfg, &usbh_usr_cb);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH init fail\n");
		goto exit;
	}

	ret = usbh_dfu_init(&dfu_cb, &dfu_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "DFU init fail\n");
		usbh_deinit();
		goto exit;
	}

	/* All class drivers registered; start USB TRX so enumeration can run. */
	ret = usbh_start();
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH start fail\n");
		usbh_dfu_deinit();
		usbh_deinit();
		goto exit;
	}

	/* Created last: it owns the test once running, so nothing after it can fail */
	ret = rtos_task_create(&task, "usbh_dfu_test_thread", example_usbh_dfu_test_thread, NULL,
						   USBH_DFU_TEST_THREAD_STACK_SIZE, USBH_DFU_TEST_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create test thread fail\n");
		dfu_teardown();
		usb_app_ctx_end(&dfu_app);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH DFU demo aborted\n");
		return ret;
	}

	return RTK_SUCCESS;

exit:
	dfu_free_resource();
	usb_app_ctx_end(&dfu_app);
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH DFU demo aborted\n");

	return ret;
}

static void example_usbh_dfu_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbh_deinit(), which waits for no ISR on another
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
  * @brief  Start the DFU host test, used by the USB app manager
  * @note   Task context only. The test runs in its own thread until stopped.
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_dfu_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH DFU demo start\n");

	return dfu_start();
}

/**
  * @brief  Stop the DFU host test and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if the test thread did not leave in time
  */
int example_usbh_dfu_stop(void)
{
	if (usb_app_ctx_claim_stop(&dfu_app) == 0U) {
		/* Idle, or another stop is in flight */
		return usb_app_ctx_wait_idle(&dfu_app);
	}

	/* Wake the test thread whichever wait it is in, it sees quit and leaves: the attach wait, or a
	   transfer, which stops after its current step. An abort refused because no transfer runs yet is
	   harmless, quit is tested again before the next one starts. */
	rtos_sema_give(dfu_attach_sema);
	if (usbh_dfu_abort() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_DEBUG, "No transfer to abort\n");
	}
	if (usb_app_ctx_join(&dfu_app, 1U) != RTK_SUCCESS) {
		/* The test thread is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* The test thread is gone: this caller is the only one left on the stack */
	dfu_teardown();
	usb_app_ctx_end(&dfu_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH DFU demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Example entry: start the DFU host test from its own thread
  * @retval None
  */
void example_usbh_dfu(void)
{
	int status;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH DFU demo start\n");

	status = rtos_task_create(&task, "usbh_dfu_thread", example_usbh_dfu_thread, NULL,
							  USBH_DFU_INIT_THREAD_STACK_SIZE, USBH_DFU_INIT_THREAD_PRIORITY);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH DFU thread fail\n");
	}
}
