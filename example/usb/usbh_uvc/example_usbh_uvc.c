/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "example_usbh_uvc.h"
#include "platform_stdlib.h"
#include "basic_types.h"
#include "os_wrapper.h"
#include "usbh_uvc.h"
#include "atcmd_service.h"
#include "usb_app.h"

/* Private defines -----------------------------------------------------------*/

/*Just capture and abandon frame*/
#define USBH_UVC_APP_SIMPLE                        1

/*Capture frame and write it to SD card through vfs*/
#define USBH_UVC_APP_VFS                           2

/*Capture frame and write it to http server*/
#define USBH_UVC_APP_HTTPC                         3

/* User Configurations */

/* Supported application example: USBH_UVC_APP_SIMPLE, USBH_UVC_APP_VFS, USBH_UVC_APP_HTTPC */
#define USBH_UVC_APP                               USBH_UVC_APP_SIMPLE

/* Supported formats: USBH_UVC_FORMAT_MJPEG, USBH_UVC_FORMAT_YUV,
 *                    USBH_UVC_FORMAT_H264, USBH_UVC_FORMAT_H265
 * Note: Users must verify which formats their specific camera supports and
 * adjust the definition below accordingly. */
#define USBH_UVC_FORMAT_TYPE                       USBH_UVC_FORMAT_MJPEG

/* USBH_UVC_APP_SIMPLE supports all formats. HTTPC and VFS both support MJPEG, H264 and H265
 * (H265 reuses the H264 ring buffer streaming path). YUV is SIMPLE-only; VFS/HTTPC drop YUV frames. */
#if ((USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_YUV) && (USBH_UVC_APP != USBH_UVC_APP_SIMPLE))
#error "USBH_UVC_FORMAT_YUV is only supported by USBH_UVC_APP_SIMPLE. Select MJPEG, H264 or H265 for VFS/HTTPC, or set USBH_UVC_APP to USBH_UVC_APP_SIMPLE."
#endif

/* Target resolution and compression ratio.
 * If the specific camera device does not support
 * these values, the host stack will automatically select the closest match.
 * Always check the logs to confirm the actual parameters applied. */
#define USBH_UVC_WIDTH                             1280
#define USBH_UVC_HEIGHT                            720
#define USBH_UVC_FRAME_RATE                        30

/* Frame buffer size in bytes
 * Size depends on format, resolution, and scene complexity.
 * Formula:
 *   avg_frame_size (KB) = bitrate (kbps) / framerate (fps) / 8
 *   rec = avg x margin
 *
 * Margin by format:
 *   MJPEG: 3 x avg (peak frame fluctuation)
 *   H264:  5 x avg (peak I-frame; increase to 8x for high-motion)
 *   H265:  5 x avg (peak I-frame; increase to 8x for high-motion)
 *   YUY2:  no margin needed, set to width x height x 2 (uncompressed, fixed frame size)
 *
 * Examples:
 *   MJPEG @ 720p  30 fps, 10 Mbps : avg = 41 KB,  rec = 125 KB
 *   MJPEG @ 1080p 30 fps, 12 Mbps : avg = 50 KB,  rec = 150 KB
 *   H264  @ 720p  30 fps, 8 Mbps  : avg = 33 KB,  rec = 166 KB
 *   H264  @ 1080p 30 fps, 12 Mbps : avg = 50 KB,  rec = 250 KB
 *   H265  @ 720p  30 fps, 5 Mbps  : avg = 21 KB,  rec = 105 KB
 *   H265  @ 1080p 30 fps, 8 Mbps  : avg = 33 KB,  rec = 166 KB
 *   YUY2  @ 480p  30 fps : frame = 640 × 480 × 2 = 600 KB    (USB 2.0 bandwidth: 147 Mbps)
 *   YUY2  @ 720p  30 fps : frame = 1280 × 720 × 2 = 1,800 KB (USB 2.0 bandwidth: 442 Mbps)
 *   YUY2  @ 1080p 30 fps : not listed — exceeds USB 2.0 HS bandwidth (~480 Mbps theoretical);
 *                            1080p YUY2 @ 30 fps requires ~950 Mbps; use MJPEG or H264 instead.
 * Note: Increase this value if an oversize error occurs; Ensure the target hardware has
 *       sufficient heap memory for this buffer. A build may override it, e.g. for a board
 *       without PSRAM. */
#ifndef USBH_UVC_FRAME_BUF_SIZE
#define USBH_UVC_FRAME_BUF_SIZE                    (170 * 1024)
#endif

/* Most cameras have a single video stream interface, so use default 0.
 * If the camera supports dual streams, set this to 0 or 1.
 * Note: Current protocol stack supports a maximum of 2 video stream in HW UVC. */
#define USBH_UVC_STREAM_INDEX                      0

/* Hot plug / memory leak test */
#define USBH_UVC_HOT_PLUG                          1

/* Check image data validity (0: Disable, 1: Enable) */
#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
#define USBH_UVC_CHECK_MJEPG_DATA                  1
#else
#define USBH_UVC_CHECK_MJEPG_DATA                  0
#endif

/* Number of frames to capture in the loop. SIMPLE runs it as one cycle of a long run:
 * set param -> start -> capture -> stop, then again on the same device until it is gone. */
#define USBH_UVC_LOOP                              200

/* Maximum continuous error count before stopping */
#define USBH_UVC_MAX_FAIL_COUNT                    5

/* SIMPLE long run: idle time between a stop and the next cycle, also the back-off of a failed cycle */
#define USBH_UVC_CYCLE_DELAY_MS                    1000U

#define USBH_UVC_INIT_THREAD_PRIORITY                  1
#define USBH_UVC_ATTACH_THREAD_PRIORITY                1
#define USBH_UVC_MAIN_THREAD_PRIORITY                  3
#define USBH_UVC_HOTPLUG_THREAD_PRIORITY               6
#define USBH_UVC_TEST_THREAD_PRIORITY                  4
#define USBH_UVC_VFS_THREAD_PRIORITY                   1
#define USBH_UVC_HTTPC_THREAD_PRIORITY                 2
// Thread stack sizes
/* Init, attach and hotplug are sized for USBH_UVC_APP_SIMPLE. Recheck them for
 * USBH_UVC_APP_VFS or USBH_UVC_APP_HTTPC, which also use separate output tasks. */
#define USBH_UVC_INIT_THREAD_STACK_SIZE                  1024U
#define USBH_UVC_ATTACH_THREAD_STACK_SIZE                1024U
#define USBH_UVC_MAIN_TASK_STACK_SIZE                    1024U
#define USBH_UVC_HOTPLUG_THREAD_STACK_SIZE               1024U
#define USBH_UVC_TEST_THREAD_STACK_SIZE                  1024U
#define USBH_UVC_VFS_THREAD_STACK_SIZE                   3584U
#define USBH_UVC_HTTPC_THREAD_STACK_SIZE                 5200U

#if USBH_UVC_USE_HW
/* HW UVC IRQ PRIORITY*/
#define USBH_UVC_HW_IRQ_PRIORITY                   INT_PRI_LOWEST
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_VFS)
#include "vfs.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "ringbuffer.h"

#define USBH_UVC_VFS_WRITE_SIZE          (4 * 1024)
#define USBH_UVC_VFS_VIDEO_SIZE          (2 * 1024 * 1024)
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#include "httpc/httpc.h"
#include "lwipconf.h"
#include "lwip_netconf.h"

/* HTTPC buffer mode: 0 = ring buffer (per-frame MJPEG / streamed H264/H265), 1 = PSRAM.
 * The PSRAM path accumulates one continuous elementary stream and only handles H264/H265,
 * so mode 1 is used only for H264/H265 under HW UVC. MJPEG is ALWAYS uploaded per-frame via
 * the ring buffer path (mode 0), even with HW UVC -- the PSRAM path has no per-JPEG framing. */
#if (USBH_UVC_USE_HW && (USBH_UVC_FORMAT_TYPE != USBH_UVC_FORMAT_MJPEG))
#define USBH_UVC_HTTPC_BUFFER_MODE       1
#else
#define USBH_UVC_HTTPC_BUFFER_MODE       0
#endif

#if (USBH_UVC_HTTPC_BUFFER_MODE == 0)
#include "ringbuffer.h"
#endif

#define USBH_UVC_HTTPC_WRITE_SIZE        (4 * 1024)
#define USBH_UVC_HTTPC_VIDEO_SIZE        (2 * 1024 * 1024)
#define USBH_UVC_HTTPC_SERVER            "192.168.1.102"
#define USBH_UVC_HTTPC_SECURE            HTTPC_SECURE_NONE
#define USBH_UVC_HTTPC_PORT              5090
#define USBH_UVC_HTTP_TAG                "HTTP"
#define USBH_UVC_HTTPC_CONNECT_RETRY     10                  /* give up the upload after this many failed connect attempts */
/* httpc_conn_connect() timeout in seconds; it also sets the socket send/recv timeout, so a dead
   server can not block the worker (and the hotplug join waiting on it) forever. 0 = blocking. */
#define USBH_UVC_HTTPC_TIMEOUT           10U

#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
/* PSRAM buffer size (2 MB) — HW UVC only. Allocated from the PSRAM heap in uvc_httpc_start(). */
#define USBH_UVC_HTTPC_PSRAM_BUF_SIZE    0x200000U          /* 2 MB */
/* The PSRAM heap only exists when PSRAM is brought up: RLE1509 disables it by default,
 * add "CONFIG_DISABLE_PSRAM=n" to prj.conf to use this mode there. */
#if defined(CONFIG_DISABLE_PSRAM)
#error "HTTPC PSRAM buffer mode needs PSRAM: set CONFIG_DISABLE_PSRAM=n in prj.conf"
#endif
#endif
#endif
/* User Configurations */

/* Fixed workers joined through uvc_app: the attach thread, plus the hotplug thread */
#if USBH_UVC_HOT_PLUG
#define USBH_UVC_WORKERS                        2U
#else
#define USBH_UVC_WORKERS                        1U
#endif

/* Bound on joining one worker in a teardown. The frame worker joins its HTTPC upload thread,
   which may sit in one connect or response read of USBH_UVC_HTTPC_TIMEOUT seconds, and the
   hotplug thread may be joining the frame worker. */
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#define USBH_UVC_TEST_JOIN_TIMEOUT_MS           (USB_APP_JOIN_TIMEOUT_MS + 2U * USBH_UVC_HTTPC_TIMEOUT * 1000U)
#else
#define USBH_UVC_TEST_JOIN_TIMEOUT_MS           USB_APP_JOIN_TIMEOUT_MS
#endif

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int uvc_cb_init(void);
static void uvc_cb_deinit(void);
static void uvc_cb_attached(void);
static void uvc_cb_detached(void);
static void uvc_cb_setup(void);
static void uvc_cb_setparam(int status);
static void uvc_atcmd(u16 argc, char **argv);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UVC";

static rtos_sema_t uvc_attach_sema = NULL;
static rtos_sema_t uvc_detach_sema = NULL;
static rtos_sema_t uvc_start_sema = NULL;
static rtos_sema_t uvc_setparam_sema = NULL;
static rtos_mutex_t uvc_buf_mutex = NULL;

/* Start/stop state: example_usbh_uvc_stop(), or a worker that can not go on, sets quit, wakes
   the attach and hotplug threads and joins them, then stops and waits for the frame worker */
static usb_app_ctx_t uvc_app;

/* 1: usbh_init(), usbh_uvc_init() and usbh_start() are all done. Cleared by the hotplug thread
   before it tears the stack down, set again by its re-init. The only class API caller, the frame
   worker, is joined before any teardown, so this only tells a stop whether the stack is up. */
static volatile u8 uvc_stack_ready = 0U;
static usbh_uvc_s_ctx_t uvc_s_ctx;
/* Join handle for the frame worker, doubling as its liveness flag: the worker
   clears it as its last action and the hotplug thread spins on it before calling
   usbh_uvc_deinit(). Written by the worker, read by the hotplug thread, under SMP
   on another core - so volatile, or the compiler may hoist the load out of that
   spin loop and the teardown would free the stream while the worker still runs. */

static rtos_task_t uvc_task;

/* Liveness flag for the frame worker, kept separate from the uvc_task handle:
   the task creation API takes a non-volatile rtos_task_t *, so the handle itself
   can not carry the qualifier. The worker sets this before it runs and clears it as
   its last action; the hotplug thread spins on it before calling
   usbh_uvc_deinit(). Written by the worker, read by the hotplug thread, under SMP
   on another core - so volatile, or the compiler may hoist the load out of that
   spin loop and the teardown would free the stream while the worker still runs. */
static volatile u8 uvc_task_alive;
/* Written by uvc_cb_setparam (class/core context), read by the test thread after
   it takes uvc_setparam_sema. Under SMP those are different cores, so volatile
   keeps the reader from using a value cached before the callback ran. */
static volatile int uvc_setparam_status;
static __IO u8 uvc_task_exiting = 0;

static u64 rx_total_bytes;	/* total received bytes since rx_start; counted once per frame in the capture loop */
static u32 rx_start;
#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
/* Long run totals, kept across hotplug: cycles run, those that captured all frames, and the frames */
static u32 uvc_cycle_cnt;
static u32 uvc_cycle_pass;
static u32 uvc_frame_total;
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_VFS)
static rtos_sema_t uvc_vfs_save_img_sema = NULL;
static u8 uvc_vfs_is_init = 0;
/* Liveness flag the owner thread spins on before freeing what the worker uses, so
   volatile: the worker clears it from another core and the load must not be
   hoisted out of that wait loop. Raised by uvc_vfs_start() before the task exists and
   cleared by the worker as its last act, so uvc_vfs_stop() always joins the real exit. */
static volatile u8 uvc_vfs_thread_alive = 0;
static u32 uvc_buf_size = 0;
static RingBuffer *uvc_rb;
#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
/* Sequential JPEG file index; only the MJPEG VFS thread writes per-frame files.
 * The H264 VFS thread streams to a single file and never uses this counter. */
static int uvc_vfs_img_file_no = 0;
#endif
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
/* Two independent signals, both matter for hot-plug:
 *
 *   thread_alive - set at thread creation in uvc_httpc_start(), cleared by the worker thread
 *     as the LAST thing before it self-deletes. uvc_httpc_stop() and the post-capture wait in
 *     uvc_test() block on this so deinit / re-init on re-attach never runs while the thread is
 *     still alive (still owning uvc_rb / the http conn). The only safe "thread exited" signal.
 *   connected  - set after the server connect succeeds, cleared as soon as the upload target
 *     is reached (H264/H265) or at exit. Used ONLY as the capture gate and upload-loop
 *     condition; it clears early (before teardown), so it must never be used to decide the
 *     thread has finished. Declared only for the mode0 / MJPEG builds that gate capture. */
/* Spun on by other threads, see uvc_vfs_thread_alive for why this is volatile. */
static volatile u8 uvc_httpc_thread_alive = 0;
#if ((USBH_UVC_HTTPC_BUFFER_MODE == 0) || (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG))
static u8 uvc_httpc_connected = 0;
#endif
static char uvc_httpc_server_ip[48] = USBH_UVC_HTTPC_SERVER;

/* Multipart/form-data envelope of the HTTPC upload; formatted with the boundary
   and file name at send time. */
static char upload_request[] =
	"--%s\r\n"
	"Content-Disposition: form-data; name=\"filename\"; filename=\"%s\"\r\n"
	"Content-Type: application/octet-stream\r\n\r\n";
static char body_end[] =
	"\r\n--%s--\r\n";

#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
/* MJPEG: frame-by-frame upload via sema signal */
static rtos_sema_t uvc_httpc_save_img_sema = NULL;
static u8 uvc_httpc_img_file_no = 0;
static u32 uvc_buf_size = 0;
#if (USBH_UVC_HTTPC_BUFFER_MODE == 0)
/* Ring buffer mode: uvc_rb needed by img_prepare ring buffer branch,
 * which is compiled when BUFFER_MODE==0 regardless of format type. */
static RingBuffer *uvc_rb;
#endif
#elif (USBH_UVC_HTTPC_BUFFER_MODE == 0)
/* Ring buffer mode: H264 streaming + MJPEG per-frame upload.
 * uvc_buf_size and uvc_httpc_save_img_sema needed by MJPEG path
 * in uvc_img_prepare when fmt_type != H264. */
static RingBuffer *uvc_rb;
static u32 uvc_buf_size = 0;
static rtos_sema_t uvc_httpc_save_img_sema = NULL;
#endif
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
/* PSRAM buffer state — written by uvc_img_prepare, read by upload thread */
static u8 *uvc_httpc_psramp_write_ptr = NULL;
static u32 uvc_httpc_psramp_total_len = 0;
static u8 *uvc_httpc_psramp_base = NULL;
static u32 uvc_httpc_psramp_frame_cnt = 0;
static u8 uvc_httpc_psramp_full = 0U;
static rtos_sema_t uvc_httpc_done_sema = NULL;
#endif
#endif

/* uvc_buf is referenced whenever frames pass through a local frame buffer:
 *   - VFS: single-image (MJPEG) buffer / H264 ring buffer backing store
 *   - HTTPC ring buffer mode (USBH_UVC_HTTPC_BUFFER_MODE == 0): MJPEG buffer / H264 ring buffer
 *   - HTTPC MJPEG: the MJPEG upload thread copies each frame into uvc_buf and uploads it,
 *     regardless of buffer mode (it has no PSRAM branch).
 * The only case that never touches uvc_buf is HTTPC PSRAM mode (BUFFER_MODE == 1, HW UVC)
 * streaming H264, which writes directly to PSRAM, so it must not be compiled there. */
#if (USBH_UVC_APP == USBH_UVC_APP_VFS) || \
    ((USBH_UVC_APP == USBH_UVC_APP_HTTPC) && \
     ((USBH_UVC_HTTPC_BUFFER_MODE == 0) || (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)))
static u8 uvc_buf[USBH_UVC_FRAME_BUF_SIZE] USB_DMA_ALIGNED;
#endif

static const usbh_config_t usbh_cfg = {
	.speed = USB_SPEED_HIGH,
#if (USBH_UVC_USE_HW == 0)
	.ext_intr_enable = USBH_SOF_INTR,
	.tick_source = USBH_SOF_TICK,
#else
	.tick_source = USBH_SW_TICK,
#endif
	.isr_priority = INT_PRI_MIDDLE,
	.main_task_stack_size = USBH_UVC_MAIN_TASK_STACK_SIZE,
	.main_task_priority = USBH_UVC_MAIN_THREAD_PRIORITY,
#if defined(CONFIG_AMEBAGREEN2)
	/*FIFO total 1024 DWORD, resv 12 DWORD for DMA*/
	.rx_fifo_depth = 500U,
	.nptx_fifo_depth = 256U,
	.ptx_fifo_depth = 256U,
#elif defined(CONFIG_RLE1509)
	/*FIFO total 1024 DWORD, resv 48 DWORD */
	.rx_fifo_depth = 464U,
	.nptx_fifo_depth = 256U,
	.ptx_fifo_depth = 256U,
#elif defined (CONFIG_AMEBAPRO3)
	/*FIFO total depth is 2232 DWORD, resv 8 DWORD for DMA addr */
	.rx_fifo_depth = 1712U,
	.nptx_fifo_depth = 256U,
	.ptx_fifo_depth = 256U,
#endif
};

static const usbh_uvc_config_t uvc_cfg = {
	.frame_buf_size = USBH_UVC_FRAME_BUF_SIZE,
#if USBH_UVC_USE_HW
	.hw_isr_pri = USBH_UVC_HW_IRQ_PRIORITY,
#endif
};

static const usbh_uvc_cb_t uvc_cb = {
	.init = uvc_cb_init,
	.deinit = uvc_cb_deinit,
	.attached = uvc_cb_attached,
	.detached = uvc_cb_detached,
	.setup = uvc_cb_setup,
	.set_param = uvc_cb_setparam,
};

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not. Static and used:
   the section, kept by the linker, is the only user, and the name stays local in a usb_drd image */
ATCMD_TABLE_DATA_SECTION
__attribute__((used)) static const log_item_t uvc_cmd_table[] = {
	{"+USBHUVC", uvc_atcmd},
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

static int uvc_cb_init(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "INIT\n");
	return RTK_SUCCESS;
}

static void uvc_cb_deinit(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DEINIT\n");
}

static void uvc_cb_attached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "ATTACH\n");
	rtos_sema_give(uvc_attach_sema);
}

static void uvc_cb_detached(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "DETACH\n");
#if USBH_UVC_HOT_PLUG
	rtos_sema_give(uvc_detach_sema);
#endif
}

static void uvc_cb_setup(void)
{
	rtos_sema_give(uvc_start_sema);
}

static void uvc_cb_setparam(int status)
{
	uvc_setparam_status = status;
	rtos_sema_give(uvc_setparam_sema);
}

static void uvc_calculate_tp(u32 loop)
{
	u32 rx_elapse;		/* elapsed capture time, ms */
	u32 rx_fps;		/* frames per second */
	u32 rx_kbps;		/* throughput, KB/s */
	u32 rx_mbps_x100;	/* throughput, MB/s scaled x100 (2 decimals) */

	rx_elapse = SYSTIMER_GetPassTime(rx_start);
	if (rx_elapse == 0U) {
		rx_elapse = 1U;	/* guard against divide-by-zero on very fast/empty runs */
	}

	rx_fps = loop * 1000U / rx_elapse;

	/* rx_total_bytes is 64-bit and rx_total_bytes * 100000 overflows 32-bit, so the
	 * intermediates are computed in 64-bit; the final KB/s and MB/s results fit in u32.
	 * This is format/mode independent because rx_total_bytes is accumulated once per
	 * captured frame in the main loop (works for MJPEG/YUV/H264/H265 in every APP mode). */
	rx_kbps = (u32)(rx_total_bytes * 1000U / 1024U / rx_elapse);
	rx_mbps_x100 = (u32)(rx_total_bytes * 100000U / (1024U * 1024U) / rx_elapse);

	RTK_LOGS(TAG, RTK_LOG_INFO, "TP %u KB/s @ %u ms, fps %u/s\n", rx_kbps, rx_elapse, rx_fps);
	RTK_LOGS(TAG, RTK_LOG_INFO, "TP %u.%02u MB/s (%u bytes)\n",
			 rx_mbps_x100 / 100U, rx_mbps_x100 % 100U, (u32)rx_total_bytes);

	rx_total_bytes = 0U;
}

static void uvc_img_prepare(usbh_uvc_frame_t *frame)
{
	u32 len = frame->byteused;

#if USBH_UVC_CHECK_MJEPG_DATA
	//some camera may pad 0 to the end of image
	if (len == 0U) {
		return;
	}
	while (len > 2U && frame->buf[len - 1U] == 0U) {
		len--;
	}

	/* UVC Host only passes data through. */
	/* Invalid data from camera should be handled by application and must not stopping fetching the next frame. */
	if (len < 4U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "[mjpeg] image too short: %d\n", len);
		/* should not return */
	} else if (frame->buf[0] != 0xffU || frame->buf[1] != 0xd8U || frame->buf[len - 2] != 0xffU || frame->buf[len - 1] != 0xd9U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "[mjpeg] image error: %x %x %x %x\n", frame->buf[0], frame->buf[1], frame->buf[2], frame->buf[3]);
		RTK_LOGS(TAG, RTK_LOG_ERROR, "[mjpeg] image error: %x %x %x %x\n", frame->buf[len - 4U], frame->buf[len - 3U], frame->buf[len - 2U], frame->buf[len - 1U]);
		/* should not return */
		/* The application can adopt a drop mechanism here, discarding frames that do not comply with the specification without storing them */
	} else {
		/* Valid SOI/EOI: nothing to report */
	}
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
	/* SIMPLE: no local processing. Throughput is accounted for in the capture loop. */
	(void)len;
#endif

#if ((USBH_UVC_APP == USBH_UVC_APP_HTTPC) || (USBH_UVC_APP == USBH_UVC_APP_VFS))
	if (rtos_mutex_take(uvc_buf_mutex, 1000U / uvc_s_ctx.frame_rate / 2U + 50U) == RTK_SUCCESS) {
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
		/* PSRAM mode: H264 H265 only — write frames to PSRAM buffer for batch upload */
		if ((uvc_httpc_psramp_base != NULL) &&
			((uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_H264) ||
			 (uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_H265))) {
			if (uvc_httpc_psramp_total_len + len <= USBH_UVC_HTTPC_PSRAM_BUF_SIZE) {
				memcpy((void *)uvc_httpc_psramp_write_ptr, (const void *)(frame->buf), len);
				uvc_httpc_psramp_write_ptr += len;
				uvc_httpc_psramp_total_len += len;
				uvc_httpc_psramp_frame_cnt++;
			} else {
				RTK_LOGS(TAG, RTK_LOG_WARN, "%s: PSRAM full (%u bytes, %u frames), stop capture\n",
						 USBH_UVC_HTTP_TAG, uvc_httpc_psramp_total_len, uvc_httpc_psramp_frame_cnt);
				uvc_httpc_psramp_full = 1U;
			}
		}

		rtos_mutex_give(uvc_buf_mutex);
#else
		/* Ring buffer mode:
		 * - H264/H265: write to ring buffer for streaming upload
		 * - MJPEG: copy to uvc_buf + signal httpc thread for per-frame upload
		 * - YUV: not supported in HTTPC, drop frame */
		if ((uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_H264) ||
			(uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_H265)) {
			if ((uvc_rb != NULL) && ((u32)RingBuffer_Space(uvc_rb) > frame->byteused)) {
				RingBuffer_Write(uvc_rb, frame->buf, frame->byteused);
			}
			rtos_mutex_give(uvc_buf_mutex);
		} else if (uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_MJPEG) {
			memcpy((void *)uvc_buf, (const void *)(frame->buf), len);
			uvc_buf_size = len;
			rtos_mutex_give(uvc_buf_mutex);
			rtos_sema_give(uvc_httpc_save_img_sema);
		}
		/* YUV not supported in HTTPC ring buffer mode: drop frame */
#endif
#else
		if ((uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_H264) ||
			(uvc_s_ctx.fmt_type == USBH_UVC_FORMAT_H265)) {
			if ((uvc_rb != NULL) && ((u32)RingBuffer_Space(uvc_rb) > frame->byteused)) {
				RingBuffer_Write(uvc_rb, frame->buf, frame->byteused);
			}
			rtos_mutex_give(uvc_buf_mutex);

		} else {
			memcpy((void *)uvc_buf, (const void *)(frame->buf), len);
			uvc_buf_size = len;
			rtos_mutex_give(uvc_buf_mutex);
			rtos_sema_give(uvc_vfs_save_img_sema);
		}
#endif
	}
#endif
}

#if (USBH_UVC_APP == USBH_UVC_APP_VFS)

#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
static void example_usbh_uvc_vfs_thread(void *param)
{
	char path[128] = {0};
	char filename[64] = {0};
	char *prefix;
	FILE *finfo = NULL;
	int res = 0;

	UNUSED(param);

	res = vfs_target_register("sdcard", VFS_TARGET_SD, VFS_RW);
	if (res == 0) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "VFS-SDcard init done\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "VFS-SDcard init fail\n");
		goto exit;
	}

	uvc_vfs_is_init = 1;

	prefix = vfs_get_prefix(VFS_TARGET_SD);

	while (uvc_vfs_is_init != 0U) {
		if (rtos_sema_take(uvc_vfs_save_img_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Fail to take img_sema\n");
			continue;
		}
		if ((uvc_task_exiting != 0U) || (uvc_vfs_is_init == 0U)) {
			goto exit;
		}

		snprintf(filename, sizeof(filename), "img%d.jpeg", uvc_vfs_img_file_no);
		snprintf(path, sizeof(path), "%s:%s", prefix, filename);
		RTK_LOGS(TAG, RTK_LOG_INFO, "Create image file: %s\n", path);

		finfo = fopen(path, "wb+");
		if (finfo == NULL) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "fopen image fail\n");
			goto exit;
		}

		if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
			res = fwrite(uvc_buf, uvc_buf_size, 1, finfo);
			if (res != (int)uvc_buf_size) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "fwrite() failed, err: %d\n", res);
			} else {
				RTK_LOGS(TAG, RTK_LOG_INFO, "fwrite() ok, w %d\n", uvc_buf_size);
			}

			rtos_mutex_give(uvc_buf_mutex);
		}

		fclose(finfo);

		uvc_vfs_img_file_no++;
	}
exit:
	uvc_vfs_is_init = 0U;
	RTK_LOGS(TAG, RTK_LOG_INFO, "VFS MJPEG done, %d files written to SD\n", uvc_vfs_img_file_no);
	uvc_vfs_thread_alive = 0U;
	rtos_task_delete(NULL);
}

#else

static void example_usbh_uvc_vfs_thread(void *param)
{
	char path[128] = {0};
	char filename[64] = {0};
	char *prefix;
	FILE *finfo = NULL;
	int res = 0;
	u32 total_len = 0U;
	u8 *buffer_h264 = NULL;

	UNUSED(param);

	uvc_vfs_is_init = 1U;
	uvc_rb = RingBuffer_Create(uvc_buf, USBH_UVC_FRAME_BUF_SIZE, LOCAL_RINGBUFF, 0);
	buffer_h264 = rtos_mem_zmalloc(USBH_UVC_VFS_WRITE_SIZE);
	if ((uvc_rb == NULL) || (buffer_h264 == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "VFS buf alloc fail\n");
		goto exit;
	}

	res = vfs_target_register("sdcard", VFS_TARGET_SD, VFS_RW);
	if (res == 0) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "VFS-SDcard init done\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "VFS-SDcard init fail\n");
		goto exit;
	}

	prefix = vfs_get_prefix(VFS_TARGET_SD);

#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_H265)
	snprintf(filename, sizeof(filename), "stream.h265");
#else
	snprintf(filename, sizeof(filename), "stream.h264");
#endif

	snprintf(path, sizeof(path), "%s:%s", prefix, filename);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Create image file: %s\n", path);

	finfo = fopen(path, "wb+");
	if (finfo == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "fopen image fail\n");
		goto exit;
	}

	/* uvc_task_exiting guard: on a mid-stream detach the ring stops filling, so without this
	 * the loop would spin forever waiting for VFS_VIDEO_SIZE bytes and never reach exit: to
	 * clear uvc_vfs_is_init, close the file and destroy uvc_rb -> uvc_vfs_stop() would hang. */
	while ((total_len < USBH_UVC_VFS_VIDEO_SIZE) && (uvc_task_exiting == 0U)) {
		if (RingBuffer_Available(uvc_rb) >= USBH_UVC_VFS_WRITE_SIZE) {
			if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
				RingBuffer_Read(uvc_rb, buffer_h264, USBH_UVC_VFS_WRITE_SIZE);
				rtos_mutex_give(uvc_buf_mutex);
			}
			res = fwrite(buffer_h264, USBH_UVC_VFS_WRITE_SIZE, 1, finfo);
			if (res != (int)USBH_UVC_VFS_WRITE_SIZE) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "buf fwrite fail: %d\n", res);
				goto exit;
			}
			total_len += USBH_UVC_VFS_WRITE_SIZE;
		} else {
			rtos_time_delay_ms(2U);
		}
	}

	if (total_len >= USBH_UVC_VFS_VIDEO_SIZE) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "VFS %s done, %u bytes\n", filename, (unsigned int)total_len);
	}

exit:
	uvc_vfs_is_init = 0U;
	if (finfo != NULL) {
		fclose(finfo);
	}
	rtos_mem_free((void *)buffer_h264);
	/* The capture loop is still running: destroy uvc_rb under uvc_buf_mutex, as the HTTPC path does,
	 * so it cannot race with uvc_img_prepare(), which touches uvc_rb only while holding it */
	if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
		if (uvc_rb != NULL) {
			RingBuffer_Destroy(uvc_rb);
			uvc_rb = NULL;
		}
		rtos_mutex_give(uvc_buf_mutex);
	}
	uvc_vfs_thread_alive = 0U;
	rtos_task_delete(NULL);
}

#endif

static int uvc_vfs_start(void)
{
	int ret = RTK_SUCCESS;
	rtos_task_t task;

#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
	/* Restart JPEG file numbering each run (img0, img1, ...); overwrites the
	 * previous run's files on the SD card. */
	uvc_vfs_img_file_no = 0;
#endif
	ret = rtos_sema_create(&uvc_vfs_save_img_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create vfs sema fail\n");
		return ret;
	}

	/* Raised before the create, not inside the worker: the worker has a lower priority and,
	   under SMP, may run and leave on another core before this thread gets back here */
	uvc_vfs_thread_alive = 1U;
	ret = rtos_task_create(&task, "usbh_uvc_vfs_thread", example_usbh_uvc_vfs_thread, NULL,
						   USBH_UVC_VFS_THREAD_STACK_SIZE, USBH_UVC_VFS_THREAD_PRIORITY);

	if (ret != RTK_SUCCESS) {
		uvc_vfs_thread_alive = 0U;
		rtos_sema_delete(uvc_vfs_save_img_sema);
		uvc_vfs_save_img_sema = NULL;
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create vfs thread fail\n");
	}

	return ret;
}

static void uvc_vfs_stop(void)
{
	while (uvc_vfs_thread_alive == 1U) {
		if (uvc_task_exiting != 0U) {
			/* A detach or a stop: the MJPEG writer may wait for an image that never comes */
			rtos_sema_give(uvc_vfs_save_img_sema);
		}
		rtos_time_delay_ms(100U);
	}
	if (uvc_vfs_save_img_sema != NULL) {
		rtos_sema_delete(uvc_vfs_save_img_sema);
		uvc_vfs_save_img_sema = NULL;
	}
}
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)

#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)

/*
	"POST /cgi-bin/submit.py HTTP/1.1\r\n"
	"Host: 192.168.1.102\r\n"
	"Content-Type: multipart/form-data; boundary=rtkBoundaryXX\r\n"
	"Content-Length: %d\r\n\r\n"
	"Connection: keep-alive\r\n"
	"--rtkBoundaryXX\r\n"
	"Content-Disposition: form-data; name=\"filename\"; filename=\"imgX.jpeg\"\r\n"
	"Content-Type: application/octet-stream\r\n\r\n";
	img.jpeg
	"\r\n--rtkBoundaryXX--\r\n";
*/

static void example_usbh_uvc_httpc_thread(void *param)
{
	static u8 resp_drain[512];
	char post_end[256] = {0};
	char type[128] = {0};
	static char _boundary[64] = {0};
	char img_file[32];
	char post_end1[32] = {0};
	int ret = 0;
	struct httpc_conn *conn = NULL;
	u32 content_length;
	u32 post_end1_length;
	u32 ticknow = 0;
	u32 reconnect_cnt = 0;
	int drain_len;
	size_t drain_remain;
	size_t drain_want;

	UNUSED(param);

	conn = httpc_conn_new(USBH_UVC_HTTPC_SECURE, NULL, NULL, NULL);
	if (conn == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "httpc_conn_new failed\n");
		goto exit;
	}

	while (1) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Try to conn\n");
		ret = httpc_conn_connect(conn, uvc_httpc_server_ip, USBH_UVC_HTTPC_PORT, USBH_UVC_HTTPC_TIMEOUT);
		if (ret == 0) {
			break;
		}
		rtos_time_delay_ms(1000U);
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Start httpc\n");

	rtos_time_delay_ms(2000U);

	uvc_httpc_connected = 1U;

	while (1) {
		rtos_sema_take(uvc_httpc_save_img_sema, RTOS_MAX_TIMEOUT);
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
		ticknow = rtos_time_get_current_system_time_ms();
		snprintf(_boundary, sizeof(_boundary), "rtkBoundary%d", (int)ticknow);
		snprintf(img_file, sizeof(img_file), "img%d.jpeg", uvc_httpc_img_file_no);
		snprintf(type, sizeof(type), "multipart/form-data; boundary=%s", _boundary);
		memset((void *)post_end1, 0x0, sizeof(post_end1));
		content_length = snprintf(post_end1, sizeof(post_end1), body_end, _boundary);
		post_end1_length = strlen(post_end1);
		memset((void *)post_end, 0x0, sizeof(post_end));
		content_length += snprintf(post_end, sizeof(post_end), upload_request, _boundary, img_file);

		/* Header and body under one hold of uvc_buf_mutex: the capture thread may replace the frame
		 * at any time, and a Content-Length taken from another frame than the body breaks the
		 * keep-alive stream */
		if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
			// start a header and add Host (added automatically), Content-Type and Content-Length (added by input param)
			httpc_request_write_header_start(conn, "POST", "/cgi-bin/submit.py", type, uvc_buf_size + content_length);
			// add other header fields if necessary
			httpc_request_write_header(conn, (char *)"Connection", (char *)"keep-alive");
			// finish and send header
			httpc_request_write_header_finish(conn);

			httpc_request_write_data(conn, (u8 *) post_end, content_length - post_end1_length);

			ret = httpc_request_write_data(conn, uvc_buf, uvc_buf_size);
			rtos_mutex_give(uvc_buf_mutex);
		} else {
			ret = -1;
		}
		if (ret < 0) {
			reconnect_cnt++;
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Send %s request fail: %d reconn=%d\n", USBH_UVC_HTTP_TAG, ret, (int)reconnect_cnt);
			httpc_conn_close(conn);
			rtos_time_delay_ms(2);
			/* Reconnect and re-send header before retrying this frame's data */
			ret = httpc_conn_connect(conn, uvc_httpc_server_ip, USBH_UVC_HTTPC_PORT, USBH_UVC_HTTPC_TIMEOUT);
			if (ret == 0) {
				/* Re-take mutex to resend header and frame data on the new connection */
				if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
					httpc_request_write_header_start(conn, "POST", "/cgi-bin/submit.py", type, uvc_buf_size + content_length);
					httpc_request_write_header(conn, (char *)"Connection", (char *)"keep-alive");
					httpc_request_write_header_finish(conn);
					httpc_request_write_data(conn, (u8 *) post_end, content_length - post_end1_length);
					ret = httpc_request_write_data(conn, uvc_buf, uvc_buf_size);
					rtos_mutex_give(uvc_buf_mutex);
				} else {
					ret = -1;
				}
				if (ret < 0) {
					continue;  /* retry next frame */
				}
			} else {
				continue;  /* reconnect failed, retry next iteration */
			}
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "Send image%d request ok\n", uvc_httpc_img_file_no);

		ret = httpc_request_write_data(conn, (u8 *)post_end1, post_end1_length);
		if (ret < 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: end write fail: %d\n", USBH_UVC_HTTP_TAG, ret);
			goto exit;
		}

		// receive response header, then drain body to keep the keep-alive stream byte-aligned
		if (httpc_response_read_header(conn) == 0) {
			if (conn->response.trans_enc != NULL) {
				do {
					drain_len = httpc_response_read_data(conn, resp_drain, sizeof(resp_drain));
				} while (drain_len > 0);
			} else {
				drain_remain = conn->response.content_len;
				while (drain_remain > 0U) {
					drain_want = (drain_remain < sizeof(resp_drain)) ? drain_remain : sizeof(resp_drain);
					drain_len = httpc_response_read_data(conn, resp_drain, drain_want);
					if (drain_len <= 0) {
						break;
					}
					drain_remain -= (size_t)drain_len;
				}
			}
		} else {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: read resp fail\n", USBH_UVC_HTTP_TAG);
		}

		uvc_httpc_img_file_no ++;
	}

exit:
	/* Free, not just close: the conn and its header buffers were allocated by httpc_conn_new() */
	httpc_conn_free(conn);
	uvc_httpc_connected = 0U;
	uvc_httpc_thread_alive = 0U;
	rtos_task_delete(NULL);
}

#else

/*
	"POST /cgi-bin/submit.py HTTP/1.1\r\n"
	"Host: 192.168.1.102\r\n"
	"Content-Type: multipart/form-data; boundary=rtkBoundaryXX\r\n"
	"Content-Length: %d\r\n\r\n"
	"Connection: keep-alive\r\n"
	"--rtkBoundaryXX\r\n"
	"Content-Disposition: form-data; name=\"filename\"; filename=\"img.h264\"\r\n"
	"Content-Type: application/octet-stream\r\n\r\n";
	img.h264
	"\r\n--rtkBoundaryXX--\r\n";
*/

static void example_usbh_uvc_httpc_thread(void *param)
{
	char post_end[256] = {0};
	char type[128] = {0};
	static char _boundary[64] = {0};
	char post_end1[32] = {0};
	int ret = 0;
	struct httpc_conn *conn = NULL;
	u32 content_length;
	u32 post_end1_length;
	u32 ticknow = 0U;
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_H265)
	char filename[32] = "stream.h265";
#else
	char filename[32] = "stream.h264";
#endif
	u32 send_len = 0U;
	u32 send_offset;
	u8 *send_buf = NULL;
	u32 send_frames = 0U;
	u32 retry;
	u32 chunk;
#else
	u32 total_len = 0;
	u8 *buffer_h264 = NULL;
#endif

	UNUSED(param);

#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
	/* PSRAM buffer mode: wait for capture to finish, then upload.
	 * PSRAM buffer state and the is_init "thread alive" flag are both set by
	 * uvc_httpc_start() before/at thread creation, because uvc_test (priority 4) may
	 * reach img_prepare and the post-capture wait before this thread (priority 2) runs. */

	/* Wait for uvc_test() to finish writing all frames to PSRAM */
	rtos_sema_take(uvc_httpc_done_sema, RTOS_SEMA_MAX_COUNT);
	if (uvc_task_exiting != 0U) {
		goto exit;
	}
	/* Acquire mutex to read final total_len safely */
	if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
		send_len = uvc_httpc_psramp_total_len;
		send_frames = uvc_httpc_psramp_frame_cnt;
		rtos_mutex_give(uvc_buf_mutex);
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: mutex take failed\n", USBH_UVC_HTTP_TAG);
		goto exit;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s: PSRAM has %u bytes from %u frames\n",
			 USBH_UVC_HTTP_TAG, send_len, send_frames);

	if (send_len == 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: Nothing to upload\n", USBH_UVC_HTTP_TAG);
		goto exit;
	}

	conn = httpc_conn_new(USBH_UVC_HTTPC_SECURE, NULL, NULL, NULL);
	if (conn == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: httpc_conn_new failed\n", USBH_UVC_HTTP_TAG);
		goto exit;
	}

	for (retry = 0U; retry < USBH_UVC_HTTPC_CONNECT_RETRY; retry++) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Try to connect %s server\n", USBH_UVC_HTTP_TAG);
		ret = httpc_conn_connect(conn, uvc_httpc_server_ip, USBH_UVC_HTTPC_PORT, USBH_UVC_HTTPC_TIMEOUT);
		if (ret == 0) {
			break;
		}
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
		rtos_time_delay_ms(1000U);
	}
	if (ret != 0) {
		/* Server unreachable: report the failure honestly and abort instead of retrying
		 * forever. The thread still exits cleanly (is_init cleared at exit:). */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: connect failed after %d attempts, upload aborted\n",
				 USBH_UVC_HTTP_TAG, USBH_UVC_HTTPC_CONNECT_RETRY);
		goto exit;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Start %s\n", USBH_UVC_HTTP_TAG);

	ticknow = rtos_time_get_current_system_time_ms();
	snprintf(_boundary, sizeof(_boundary), "rtkBoundary%d", (int)ticknow);
	snprintf(type, sizeof(type), "multipart/form-data; boundary=%s", _boundary);
	memset((void *)post_end1, 0x0U, sizeof(post_end1));
	post_end1_length = content_length = snprintf(post_end1, sizeof(post_end1), body_end, _boundary);
	memset((void *)post_end, 0x0U, sizeof(post_end));
	content_length += snprintf(post_end, sizeof(post_end), upload_request, _boundary, filename);
	post_end1_length = strlen(post_end1);

	httpc_request_write_header_start(conn, "POST", "/cgi-bin/submit.py", type,
									 send_len + content_length);
	httpc_request_write_header(conn, (char *)"Connection", (char *)"keep-alive");
	httpc_request_write_header_finish(conn);

	ret = httpc_request_write_data(conn, (u8 *)post_end, content_length - post_end1_length);
	if (ret < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: header write fail: %d\n", USBH_UVC_HTTP_TAG, ret);
	}

	send_buf = rtos_mem_zmalloc(USBH_UVC_HTTPC_WRITE_SIZE);
	if (send_buf == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: send_buf malloc fail\n", USBH_UVC_HTTP_TAG);
		goto exit;
	}

	/* Send PSRAM data in chunks */
	send_offset = 0;
	while (send_offset < send_len) {
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
		chunk = send_len - send_offset;
		if (chunk > USBH_UVC_HTTPC_WRITE_SIZE) {
			chunk = USBH_UVC_HTTPC_WRITE_SIZE;
		}

		memcpy((void *)send_buf, (const void *)(uvc_httpc_psramp_base + send_offset), chunk);
		ret = httpc_request_write_data(conn, send_buf, chunk);
		if (ret < 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: data write fail at offset %u: %d\n",
					 USBH_UVC_HTTP_TAG, send_offset, ret);
			goto exit;
		}
		send_offset += chunk;
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "%s: Upload complete: %u bytes (%u frames)\n",
			 USBH_UVC_HTTP_TAG, send_len, send_frames);

	ret = httpc_request_write_data(conn, (u8 *)post_end1, post_end1_length);
	if (ret < 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: end write fail: %d\n", USBH_UVC_HTTP_TAG, ret);
		goto exit;
	}
	ret = httpc_response_read_header(conn);
	if (ret != 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: read resp fail: %d\n", USBH_UVC_HTTP_TAG, ret);
	}

exit:
	/* Free, not just close: the conn and its header buffers were allocated by httpc_conn_new() */
	httpc_conn_free(conn);
	conn = NULL;
	rtos_mem_free((void *)send_buf);
	uvc_httpc_thread_alive = 0;
	rtos_task_delete(NULL);

#else
	/* Ring buffer mode: stream upload frame by frame (H264) or image by image (non-H264) */
	uvc_rb = RingBuffer_Create(uvc_buf, USBH_UVC_FRAME_BUF_SIZE, LOCAL_RINGBUFF, 0);
	buffer_h264 = rtos_mem_zmalloc(USBH_UVC_HTTPC_WRITE_SIZE);
	if ((uvc_rb == NULL) || (buffer_h264 == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: buf alloc fail\n", USBH_UVC_HTTP_TAG);
		goto exit;
	}

	conn = httpc_conn_new(USBH_UVC_HTTPC_SECURE, NULL, NULL, NULL);
	if (conn == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: httpc_conn_new failed\n", USBH_UVC_HTTP_TAG);
		goto exit;
	}

	while (1) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Try to connect http server\n");
		ret = httpc_conn_connect(conn, uvc_httpc_server_ip, USBH_UVC_HTTPC_PORT, USBH_UVC_HTTPC_TIMEOUT);
		if (ret == 0) {
			break;
		}
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
		rtos_time_delay_ms(1000);
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Start httpc\n");
	rtos_time_delay_ms(2000);
	uvc_httpc_connected = 1;

	/* Wait until capture has produced the first chunk before sending the HTTP header.
	 * The header declares a fixed 2 MB Content-Length; if it is sent while the ring is
	 * still empty (capture only starts after this thread sets connected=1, then runs
	 * usbh_uvc_set_param/usbh_uvc_start), the header/body idle gap can make a strict server reset
	 * the connection -- after which every write below fails and nothing is received. */
	while (uvc_httpc_connected && (RingBuffer_Available(uvc_rb) < USBH_UVC_HTTPC_WRITE_SIZE)) {
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
		rtos_time_delay_ms(2);
	}

	ticknow = rtos_time_get_current_system_time_ms();
	snprintf(_boundary, sizeof(_boundary), "rtkBoundary%d", (int)ticknow);
	snprintf(type, sizeof(type), "multipart/form-data; boundary=%s", _boundary);
	memset((void *)post_end1, 0x0, sizeof(post_end1));
	post_end1_length = content_length = snprintf(post_end1, sizeof(post_end1), body_end, _boundary);
	memset((void *)post_end, 0x0, sizeof(post_end));
#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_H265)
	content_length += snprintf(post_end, sizeof(post_end), upload_request, _boundary, "stream.h265");
#else
	content_length += snprintf(post_end, sizeof(post_end), upload_request, _boundary, "stream.h264");
#endif

	post_end1_length = strlen(post_end1);
	// start a header and add Host (added automatically), Content-Type and Content-Length (added by input param)
	httpc_request_write_header_start(conn, "POST", "/cgi-bin/submit.py", type, USBH_UVC_HTTPC_VIDEO_SIZE + content_length);
	// add other header fields if necessary
	httpc_request_write_header(conn, (char *)"Connection", (char *)"keep-alive");
	// finish and send header
	httpc_request_write_header_finish(conn);

	ret = httpc_request_write_data(conn, (u8 *)post_end, content_length - post_end1_length);

	while (uvc_httpc_connected && total_len < USBH_UVC_HTTPC_VIDEO_SIZE) {

		if (RingBuffer_Available(uvc_rb) >= USBH_UVC_HTTPC_WRITE_SIZE) {
			if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
				RingBuffer_Read(uvc_rb, buffer_h264, USBH_UVC_HTTPC_WRITE_SIZE);
				rtos_mutex_give(uvc_buf_mutex);
			}
			ret = httpc_request_write_data(conn, buffer_h264, USBH_UVC_HTTPC_WRITE_SIZE);
			if (ret < 0) {
				/* H264 is a continuous stream under a fixed 2 MB Content-Length: reconnecting
				 * mid-stream (as the MJPEG per-frame path does) would break that byte contract,
				 * so abort honestly instead of counting failed writes as progress. */
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Send %s data fail: %d, abort upload at %d bytes\n",
						 USBH_UVC_HTTP_TAG, ret, (int)total_len);
				goto exit;
			}
			total_len += USBH_UVC_HTTPC_WRITE_SIZE;
		} else {
			if (uvc_task_exiting != 0U) {
				break;
			}
			rtos_time_delay_ms(2);
		}
	}

	/* Upload target reached (or detached): stop the capture loop now, before finalizing and
	 * logging, so no further "Captured frame" is logged or counted after "Upload complete".
	 * uvc_rb is torn down later under uvc_buf_mutex in the exit path. */
	uvc_httpc_connected = 0;

	/* Only finalize on a real 2 MB completion. On a detach (uvc_task_exiting) the fixed 2 MB
	 * Content-Length promised in the header can no longer be met, so skip post_end1 and the
	 * response read entirely: sending a short body and then blocking in read_header would
	 * stall teardown until the server times out, delaying release of uvc_rb / the conn. */
	if (uvc_task_exiting == 0U) {
		ret = httpc_request_write_data(conn, (u8 *)post_end1, post_end1_length);
		if (ret < 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: end write fail: %d\n", USBH_UVC_HTTP_TAG, ret);
			goto exit;
		}
		ret = httpc_response_read_header(conn);
		if (ret != 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: read resp fail: %d\n", USBH_UVC_HTTP_TAG, ret);
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "%s: Upload complete: %d bytes\n", USBH_UVC_HTTP_TAG, (int)total_len);
	}
	goto exit;

exit:
	rtos_mem_free((void *)buffer_h264);
	buffer_h264 = NULL;
	/* Stop the capture loop from fetching more frames before the ring is torn down,
	 * then destroy uvc_rb under uvc_buf_mutex so it cannot race with uvc_img_prepare,
	 * which also touches uvc_rb only while holding that mutex. Without this, capture could
	 * call RingBuffer_Space/Write on a just-freed (NULL) uvc_rb and take a data abort. */
	uvc_httpc_connected = 0;
	if (rtos_mutex_take(uvc_buf_mutex, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
		if (uvc_rb != NULL) {
			RingBuffer_Destroy(uvc_rb);
			uvc_rb = NULL;
		}
		rtos_mutex_give(uvc_buf_mutex);
	}
	/* Free, not just close: the conn and its header buffers were allocated by httpc_conn_new() */
	httpc_conn_free(conn);
	/* Cleared LAST -- after uvc_rb is destroyed and the conn freed -- so uvc_httpc_stop()'s
	 * "while thread_alive" only returns once every resource this thread owned is released. */
	uvc_httpc_thread_alive = 0U;
	rtos_task_delete(NULL);

#endif
}


#endif

static int uvc_httpc_start(void)
{
	int ret = 0;
	rtos_task_t task;

	// Delay to check successful WiFi connection and obtain of an IP address
	while (lwip_check_connectivity(NETIF_WLAN_STA_INDEX) != CONNECTION_VALID) {
		/* A detach must not wait for WiFi, or the hotplug join never finishes */
		if (uvc_task_exiting != 0U) {
			return -RTK_ERR_IO;
		}
		rtos_time_delay_ms(2000);
	}

#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
	/* From the PSRAM heap, never a fixed address: the PSRAM is heap-managed, so any fixed
	 * window would overlap the blocks other users got from it. On failure nothing is
	 * uploaded this time. */
	if (!ChipInfo_PsramExists()) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: no PSRAM, upload skipped\n", USBH_UVC_HTTP_TAG);
		return -RTK_ERR_IO;
	}
	uvc_httpc_psramp_base = (u8 *)rtos_heap_types_malloc(USBH_UVC_HTTPC_PSRAM_BUF_SIZE, TYPE_DRAM);
	if (uvc_httpc_psramp_base == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "%s: PSRAM buffer alloc fail, upload skipped\n", USBH_UVC_HTTP_TAG);
		return -RTK_ERR_NOMEM;
	}
	ret = rtos_sema_create(&uvc_httpc_done_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create %s client sema fail\n", USBH_UVC_HTTP_TAG);
		rtos_mem_free(uvc_httpc_psramp_base);
		uvc_httpc_psramp_base = NULL;
		return ret;
	}
	/* Initialize PSRAM buffer state before creating the thread,
	 * because uvc_test (priority 4) may reach img_prepare before
	 * the httpc thread (priority 2) gets scheduled. */
	uvc_httpc_psramp_write_ptr = uvc_httpc_psramp_base;
	uvc_httpc_psramp_total_len = 0;
	uvc_httpc_psramp_frame_cnt = 0;
	uvc_httpc_psramp_full = 0U;
#else
	ret = rtos_sema_create(&uvc_httpc_save_img_sema, 0, 1);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create %s client sema fail\n", USBH_UVC_HTTP_TAG);
		return ret;
	}
#endif
	ret = rtos_task_create(&task, "usbh_uvc_httpc_thread", example_usbh_uvc_httpc_thread, NULL,
						   USBH_UVC_HTTPC_THREAD_STACK_SIZE, USBH_UVC_HTTPC_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
		rtos_sema_delete(uvc_httpc_done_sema);
		uvc_httpc_done_sema = NULL;
		rtos_mem_free(uvc_httpc_psramp_base);
		uvc_httpc_psramp_base = NULL;
		uvc_httpc_psramp_write_ptr = NULL;
#else
		rtos_sema_delete(uvc_httpc_save_img_sema);
		uvc_httpc_save_img_sema = NULL;
#endif
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create %s client thread fail\n", USBH_UVC_HTTP_TAG);
	} else {
		/* Mark the worker thread alive from the creating (higher-priority) thread, before
		 * capture starts, so uvc_test()'s post-capture wait and uvc_httpc_stop() reliably
		 * block until the thread exits. The thread clears it at its exit: path. Set here
		 * (not after connect) so a never-reachable server no longer makes those waits fall
		 * through. Applies to every mode: the mode0 (ring buffer/MJPEG) worker and the mode1
		 * (PSRAM) worker all clear thread_alive as their last act before self-deleting. */
		uvc_httpc_thread_alive = 1U;
	}

	return ret;
}


#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
static void uvc_httpc_stop(void)
{
	while (uvc_httpc_thread_alive != 0U) {
		if (uvc_task_exiting != 0U) {
			/* A detach or a stop: the upload thread may wait for a capture that never ends */
			rtos_sema_give(uvc_httpc_done_sema);
		}
		rtos_time_delay_ms(100);
	}
	if (uvc_httpc_done_sema != NULL) {
		rtos_sema_delete(uvc_httpc_done_sema);
		uvc_httpc_done_sema = NULL;
	}
	/* The upload thread has left, and the only writer, uvc_img_prepare(), runs on the
	 * calling thread, which is past its capture loop: nothing reads or writes the buffer now */
	if (uvc_httpc_psramp_base != NULL) {
		rtos_mem_free(uvc_httpc_psramp_base);
		uvc_httpc_psramp_base = NULL;
		uvc_httpc_psramp_write_ptr = NULL;
	}
}
#else
static void uvc_httpc_stop(void)
{
	/* Wait on thread_alive, NOT connected: the H264/H265 worker clears connected early (as
	 * soon as 2 MB is sent) while it may still be blocked in httpc_response_read_header and
	 * still owns uvc_rb. Waiting on connected here would return too early and let the caller
	 * deinit / re-init on re-attach while the old thread is alive -> uvc_rb use-after-free. */
	while (uvc_httpc_thread_alive != 0U) {
		if (uvc_task_exiting != 0U) {
			/* A detach or a stop: the MJPEG upload thread may wait for an image that never comes */
			rtos_sema_give(uvc_httpc_save_img_sema);
		}
		rtos_time_delay_ms(100);
	}
	if (uvc_httpc_save_img_sema != NULL) {
		rtos_sema_delete(uvc_httpc_save_img_sema);
		uvc_httpc_save_img_sema = NULL;
	}
}
#endif

#endif

/**
  * @brief  Free the semas and the buffer mutex created by uvc_start()
  * @retval None
  */
static void uvc_free_resource(void)
{
	if (uvc_buf_mutex != NULL) {
		rtos_mutex_delete(uvc_buf_mutex);
		uvc_buf_mutex = NULL;
	}
	if (uvc_attach_sema != NULL) {
		rtos_sema_delete(uvc_attach_sema);
		uvc_attach_sema = NULL;
	}
	if (uvc_detach_sema != NULL) {
		rtos_sema_delete(uvc_detach_sema);
		uvc_detach_sema = NULL;
	}
	if (uvc_start_sema != NULL) {
		rtos_sema_delete(uvc_start_sema);
		uvc_start_sema = NULL;
	}
	if (uvc_setparam_sema != NULL) {
		rtos_sema_delete(uvc_setparam_sema);
		uvc_setparam_sema = NULL;
	}
}

/**
  * @brief  Finish a teardown claimed through uvc_app: join every worker, deinit the stack and free
  * @param  workers: Fixed workers (attach/hotplug thread) still to join, the caller excluded
  * @retval RTK_SUCCESS, or -RTK_ERR_TIMEOUT if a worker did not leave, with everything kept
  */
static int uvc_teardown(u32 workers)
{
	u32 waited = 0U;
	u32 i;

	uvc_task_exiting = 1U;
	/* Attach thread: parked on attach. Hotplug thread: parked on detach, or inside a rebuild that checks quit. */
	rtos_sema_give(uvc_attach_sema);
#if USBH_UVC_HOT_PLUG
	rtos_sema_give(uvc_detach_sema);
#endif
	/* Not usb_app_ctx_join(): the hotplug thread may itself be joining the frame worker */
	for (i = 0U; i < workers; i++) {
		if (rtos_sema_take(uvc_app.join_sema, USBH_UVC_TEST_JOIN_TIMEOUT_MS) != RTK_SUCCESS) {
			return -RTK_ERR_TIMEOUT;
		}
	}

	/* Nothing can create a frame worker any more. Raised again: a rebuild may have cleared it. */
	uvc_task_exiting = 1U;
	if (uvc_task_alive != 0U) {
		/* Same sequence as the hotplug thread: let the current frame finish, halt ISOC to wake
		   usbh_uvc_get_frame(), then wake the start and set_param waits of the frame worker */
		rtos_time_delay_ms(200);
		if (uvc_stack_ready != 0U) {
			usbh_uvc_stop(USBH_UVC_STREAM_INDEX);
		}
		rtos_sema_give(uvc_start_sema);
		uvc_setparam_status = -RTK_ERR_IO;
		rtos_sema_give(uvc_setparam_sema);
		/* The frame worker wakes and joins its VFS/HTTPC thread before it leaves */
		while (uvc_task_alive != 0U) {
			if (waited >= USBH_UVC_TEST_JOIN_TIMEOUT_MS) {
				return -RTK_ERR_TIMEOUT;
			}
			rtos_time_delay_ms(100);
			waited += 100U;
		}
	}

	/* Every worker is gone. The stack is down already if the hotplug thread left mid-rebuild. */
	if (uvc_stack_ready != 0U) {
		uvc_stack_ready = 0U;
		usbh_stop();
		usbh_uvc_deinit();
		usbh_deinit();
	}
	uvc_free_resource();
	uvc_task_exiting = 0U;
	usb_app_ctx_end(&uvc_app);

	return RTK_SUCCESS;
}

#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
/**
  * @brief  Schedule the next long run cycle on the device in place
  * @note   Waits the cycle delay first, then gives the start sema the setup callback gives, unless
  *         a detach began meanwhile: the hotplug thread then wakes the worker itself, to leave.
  * @retval None
  */
static void uvc_cycle_retry(void)
{
	rtos_time_delay_ms(USBH_UVC_CYCLE_DELAY_MS);
	if (uvc_task_exiting == 0U) {
		rtos_sema_give(uvc_start_sema);
	}
}

#endif

#if USBH_UVC_HOT_PLUG
/**
 * Hotplug handling:
 * 1) Set uvc_task_exiting flag so uvc_test checks it on next loop iteration.
 * 2) Wait a short interval for uvc_test to finish processing the current frame
 *    (img_prepare + put_frame). During this window, uvc_test may still call
 *    UVC APIs on valid resources — do NOT tear down resources yet.
 * 3) Call usbh_uvc_stop() to halt ISOC transfer and move the stream out of ACTIVE.
 *    stop() also wakes a blocked usbh_uvc_get_frame() (gives the frame/dec sema)
 *    so it returns NULL promptly instead of waiting out its timeout; any later
 *    call returns NULL immediately (stream_state != ACTIVE). Resources are kept.
 * 4) Wait for uvc_test to detect flag/NULL, break out of loop, and self-delete.
 * 5) Deinit UVC (frees the stream resources) and USB host, then re-init for next attach.
 * 6) Thread priority: The hotplug handling thread MUST have higher priority than the UVC
 *    get-frame thread to ensure detach is processed promptly.
*/
static void example_usbh_uvc_hotplug_thread(void *param)
{
	int ret = 0;
	u8 fatal = 0U;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* The USB OTG ISR is delivered on CPU0: the GIC pins every SPI to core 0
	   (ITARGETSR is written to 0x01010101 in arm_gic.c gic_dist_init). Pinning the
	   hotplug/deinit thread to CPU0 puts it on the same core as the ISR, so the
	   local interrupt disables inside the teardown are meaningful again. The frame
	   worker stays unaffined: it is excluded from the teardown by the join above,
	   not by core.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	while (1) {
		if (rtos_sema_take(uvc_detach_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (uvc_app.quit != 0U) {
				/* Stop requested: the stack is still up, the stop owner joins the frame worker and tears it down */
				break;
			}

			uvc_task_exiting = 1;

			/* Let uvc_test finish processing any frame it already retrieved
			 * (img_prepare + put_frame) before we tear down stream resources. */
			rtos_time_delay_ms(200);

			/* Halt ISOC transfer and move the stream out of ACTIVE. stop() also
			 * gives the frame/dec sema, so a blocked usbh_uvc_get_frame() wakes and
			 * returns NULL promptly (no ~1000 ms timeout wait); any subsequent call
			 * returns NULL immediately (stream_state != ACTIVE), so uvc_test observes
			 * uvc_task_exiting and exits. The stream resources themselves are kept and
			 * freed later by usbh_uvc_deinit(). */
			usbh_uvc_stop(USBH_UVC_STREAM_INDEX);

			/* Wake uvc_test if it is waiting for the next attach in the outer loop. */
			rtos_sema_give(uvc_start_sema);
			/* Wake uvc_test if it is waiting for the set_param result, which a detached
			   device never delivers: it would otherwise hold the join for up to 5 s. */
			uvc_setparam_status = -RTK_ERR_IO;
			rtos_sema_give(uvc_setparam_sema);
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC) && (USBH_UVC_HTTPC_BUFFER_MODE == 0)
			/* MJPEG upload thread runs while(1); give its sema so it checks uvc_task_exiting and exits. */
			if (uvc_httpc_save_img_sema != NULL) {
				rtos_sema_give(uvc_httpc_save_img_sema);
			}
#endif

			/* Wait for uvc_test to detect flag, break out of loop, and self-delete.
			 * No timeout: must not deinit while uvc_test is still running,
			 * as it may call usbh_uvc_put_frame() on already-freed memory.
			 * This join is what makes a state lock unnecessary here - the worker is
			 * provably gone before any resource it touches is freed, which is a
			 * stronger guarantee than excluding it by lock. */
			while (uvc_task_alive != 0U) {
				rtos_time_delay_ms(100);
			}

			RTK_LOGS(TAG, RTK_LOG_INFO, "Test thread exit\n");

			uvc_stack_ready = 0U;
			usbh_stop();
			usbh_uvc_deinit();
			usbh_deinit();

			/* Drop the wake-up tokens nobody took above (the worker may not have been
			   waiting on them), or the next session would consume a stale start or
			   set_param result. Done after deinit, when no class callback can give again. */
			while (rtos_sema_take(uvc_start_sema, 0U) == RTK_SUCCESS) {
				/* drain */
			}
			while (rtos_sema_take(uvc_setparam_sema, 0U) == RTK_SUCCESS) {
				/* drain */
			}

			rtos_time_delay_ms(10);
			RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap: 0x%x\n", rtos_mem_get_free_heap_size());

			if (uvc_app.quit != 0U) {
				/* Stop requested: leave the stack down, uvc_stack_ready tells the stop owner it is gone */
				break;
			}

			uvc_task_exiting = 0;

			ret = usbh_init(&usbh_cfg, NULL);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail\n");
				fatal = 1U;
				break;
			}

			ret = usbh_uvc_init(&uvc_cb, &uvc_cfg);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail\n");
				usbh_deinit();
				fatal = 1U;
				break;
			}

			/* Re-arm USB TRX after the re-init. */
			ret = usbh_start();
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Reinit fail\n");
				usbh_uvc_deinit();
				usbh_deinit();
				fatal = 1U;
				break;
			}
			uvc_stack_ready = 1U;
			RTK_LOGS(TAG, RTK_LOG_INFO, "Reinit done\n");
		}
	}

	if (fatal != 0U) {
		/* A re-init failed, so the stack is gone for good (uvc_stack_ready stays 0) */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Hotplug thread exit\n");
		if (usb_app_ctx_claim_stop(&uvc_app) != 0U) {
			/* No stop is in flight: wake and join the attach thread and any frame worker, then free.
			   On a timeout everything is kept, a worker may still touch it. */
			if (uvc_teardown(USBH_UVC_WORKERS - 1U) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Teardown timeout\n");
			}
			rtos_task_delete(NULL);
		}
	}
	usb_app_ctx_leave(&uvc_app);
	rtos_task_delete(NULL);
}
#endif

/*
 * API semantics -- read before use:
 *   usbh_uvc_init  BUFFER ALLOC : malloc frame buffers (cfg.frame_buf_size x USBH_UVC_VIDEO_FRAME_NUMS)
 *                               for every stream and bring them to READY. Called once at startup.
 *   usbh_uvc_set_param NEGOTIATE: send PROBE/COMMIT/SET_INTERFACE to camera (non-blocking).
 *                               Result via cb_setparam; wait uvc_setparam_sema before usbh_uvc_start.
 *   usbh_uvc_start DATA ON      : flush stale frames then begin ISOC transfer -- frames available via get_frame.
 *   usbh_uvc_stop  DATA OFF     : halt ISOC transfer; frame buffer memory stays allocated
 *                               (contents are flushed on the next usbh_uvc_start, not preserved).
 *   usbh_uvc_deinit  BUFFER FREE: free frame buffers for every stream; also unblocks any pending
 *                               get_frame. Called once at shutdown / on detach (hotplug).
 *
 * Typical single session (per attach):
 *   [usbh_uvc_init done at startup] -> usbh_uvc_set_param -> [wait sema] -> usbh_uvc_start ->
 *   [capture] -> usbh_uvc_stop
 *
 * Switch format/resolution mid-session (buffers already allocated at init -- no re-malloc):
 *   usbh_uvc_stop -> update uvc_s_ctx -> usbh_uvc_set_param -> [wait sema] -> usbh_uvc_start
 */
static void example_usbh_uvc_test(void *param)
{
	usbh_uvc_frame_t *buf;
	const char *fmt_name = NULL;
	int ret = 0;
	int img_cnt = 0;
	int fail_cnt = 0;
	u32 len;

	UNUSED(param);

	/* Re-runs each attach; uvc_start_sema is given by cb_attached after device enumeration. */
	while (uvc_task_exiting == 0U) {
		if (rtos_sema_take(uvc_start_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		/* cppcheck-suppress oppositeInnerCondition ; volatile: the hotplug thread sets this from another core while we block on the sema above */
		/* hotplug handler gives this sema to unblock us after normal test completion. */
		if (uvc_task_exiting != 0U) {
			goto exit;
		}

		uvc_s_ctx.fmt_type = USBH_UVC_FORMAT_TYPE;
		uvc_s_ctx.width = USBH_UVC_WIDTH;
		uvc_s_ctx.height = USBH_UVC_HEIGHT;
		uvc_s_ctx.frame_rate = USBH_UVC_FRAME_RATE;
		/* frame_buf_size is configured once via uvc_cfg at usbh_uvc_init(); the
		 * frame buffers for every stream are already allocated by then. */

		/* fmt_name is only a log label.
		* The UVC driver streams whatever fmt_type the camera negotiates -- these names are just
		* the formats this example can save/upload (gated at compile time above).
		* Unknown types still stream in SIMPLE mode and only get a label here. */
		switch (uvc_s_ctx.fmt_type) {
		case USBH_UVC_FORMAT_MJPEG:
			fmt_name = "MJPEG";
			break;
		case USBH_UVC_FORMAT_H264:
			fmt_name = "H264";
			break;
		case USBH_UVC_FORMAT_YUV:
			fmt_name = "YUV";
			break;
		case USBH_UVC_FORMAT_H265:
			/* H.265 is fully supported: SIMPLE stream, VFS save (stream.h265) and HTTPC
			 * upload (mode0 ring buffer) all reuse the H.264 code path. */
			fmt_name = "H265";
			break;
		default:
			fmt_name = "OTHER";
			RTK_LOGS(TAG, RTK_LOG_WARN, "Unrecognized fmt %d: stream only, no save/check\n", uvc_s_ctx.fmt_type);
			break;
		}

#if (USBH_UVC_APP == USBH_UVC_APP_VFS)
		RTK_LOGS(TAG, RTK_LOG_INFO, "Start vfs service\n");
		ret = uvc_vfs_start();
		if (ret != 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Start vfs err\n");
			goto exit;
		}

		/* The worker also leaves on its own when the SD card or a buffer is unavailable */
		while ((uvc_vfs_is_init == 0U) && (uvc_vfs_thread_alive != 0U) && (uvc_task_exiting == 0U)) {
			rtos_time_delay_ms(500);
		}
		if ((uvc_task_exiting != 0U) || (uvc_vfs_is_init == 0U)) {
			goto exit;
		}
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
		RTK_LOGS(TAG, RTK_LOG_INFO, "Start %s client (PSRAM buffer mode)\n", USBH_UVC_HTTP_TAG);
#else
		RTK_LOGS(TAG, RTK_LOG_INFO, "Start %s client (ring buffer mode)\n", USBH_UVC_HTTP_TAG);
#endif
		ret = uvc_httpc_start();
		if (ret != 0) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Start httpc err\n");
			goto exit;
		}

#if (USBH_UVC_HTTPC_BUFFER_MODE == 0)
		while ((uvc_httpc_connected == 0U) && (uvc_task_exiting == 0U)) {
			rtos_time_delay_ms(500);
		}
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
#endif
#endif
		img_cnt = 0;
		fail_cnt = 0;

		/* Stream resources (frame buffers/semaphores/threads) were allocated for every
		 * stream in usbh_uvc_init(); no per-session open is needed here.
		 * To switch parameters (fmt_type/width/height/frame_rate):
		 * usbh_uvc_stop -> update uvc_s_ctx fields -> usbh_uvc_set_param -> [wait sema] -> usbh_uvc_start */

#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
		/* A set_param result that came after the last cycle gave up waiting must not answer this one */
		rtos_sema_take(uvc_setparam_sema, 0);
		if (uvc_task_exiting != 0U) {
			goto exit;
		}
#endif
		/* Trigger the UVC parameter setting process */
		ret = usbh_uvc_set_param(&uvc_s_ctx, USBH_UVC_STREAM_INDEX);
		/* Check if the request itself failed immediately */
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Set param req: %d\n", ret);
#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
			uvc_cycle_retry();
			continue;
#else
			goto exit;
#endif
		}

		/* Wait for the semaphore indicating the setting is actually completed */
		if (rtos_sema_take(uvc_setparam_sema, 5000) == RTK_SUCCESS) {
			if (uvc_setparam_status != RTK_SUCCESS) {
				/* A detach wakes this wait with an error on purpose, refer to the hotplug thread */
				if (uvc_task_exiting == 0U) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Set paras err: %s %d*%d@%dfps status=%d\n",
							 fmt_name, uvc_s_ctx.width, uvc_s_ctx.height, uvc_s_ctx.frame_rate, uvc_setparam_status);
				}
#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
				uvc_cycle_retry();
				continue;
#else
				goto exit;
#endif
			}
			RTK_LOGS(TAG, RTK_LOG_INFO, "Set paras ok: %s %d*%d@%dfps\n",
					 fmt_name, uvc_s_ctx.width, uvc_s_ctx.height, uvc_s_ctx.frame_rate);
		} else {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Set paras timeout: %s %d*%d@%dfps\n",
					 fmt_name, uvc_s_ctx.width, uvc_s_ctx.height, uvc_s_ctx.frame_rate);
#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
			uvc_cycle_retry();
			continue;
#else
			goto exit;
#endif
		}

		/* Begin ISOC transfer; state: READY -> ACTIVE. */
		usbh_uvc_start(USBH_UVC_STREAM_INDEX);
		rx_start = SYSTIMER_TickGet();
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
		/* Save 2s stream.h264 to psram */
		while ((img_cnt < (USBH_UVC_FRAME_RATE * 2)) && (uvc_task_exiting == 0U) && (uvc_httpc_psramp_full == 0U)) {
#else
#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
		/* MJPEG: per-frame upload, stop after USBH_UVC_LOOP frames. */
		while ((uvc_httpc_connected != 0U) && (img_cnt < USBH_UVC_LOOP) && (uvc_task_exiting == 0U)) {
#else
		/* H264/H265: continuous stream with a FIXED 2 MB Content-Length. The upload thread
		 * clears uvc_httpc_connected once 2 MB has been sent, which stops this loop -- no
		 * frame-count cap, so a low-bitrate stream still fills the declared 2 MB body. */
		while ((uvc_httpc_connected != 0U) && (uvc_task_exiting == 0U)) {
#endif
#endif
#elif (USBH_UVC_APP == USBH_UVC_APP_VFS)
#if (USBH_UVC_FORMAT_TYPE == USBH_UVC_FORMAT_MJPEG)
		/* MJPEG: per-frame JPEG files, stop after USBH_UVC_LOOP frames. */
		while ((uvc_vfs_is_init != 0U) && (img_cnt < USBH_UVC_LOOP) && (uvc_task_exiting == 0U)) {
#else
		/* H264/H265: single stream file. The writer clears uvc_vfs_is_init once 2 MB has
		 * been written, which stops this loop -- no frame-count cap, so a low-bitrate
		 * stream still reaches the 2 MB target. */
		while ((uvc_vfs_is_init != 0U) && (uvc_task_exiting == 0U)) {
#endif
#else
		while ((img_cnt < USBH_UVC_LOOP) && (uvc_task_exiting == 0U)) {
#endif
			buf = usbh_uvc_get_frame(USBH_UVC_STREAM_INDEX);

			if (buf == NULL) {
				fail_cnt++;
				if (fail_cnt >= USBH_UVC_MAX_FAIL_COUNT) {
					RTK_LOGS(TAG, RTK_LOG_INFO, "Stop (fail:%d)\n", fail_cnt);
					break;
				}

				rtos_time_delay_ms(1);
				continue;
			}

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC) && (USBH_UVC_HTTPC_BUFFER_MODE == 0)
			/* Upload thread finished 2 MB and cleared uvc_httpc_connected: stop capturing now so
			 * no frame is logged or counted after "Upload complete". Return this frame unused. */
			if (uvc_httpc_connected == 0U) {
				if (usbh_uvc_put_frame(buf, USBH_UVC_STREAM_INDEX) != RTK_SUCCESS) {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Put frame fail\n");
				}
				break;
			}
#endif

			len = buf->byteused;
			/* MAX_FAIL_COUNT counts the misses in a row, refer to its definition */
			fail_cnt = 0;

			/* No truncation check needed here: the host stack now flags an over-sized frame
			 * (frame->err) and usbh_uvc_get_frame() never returns such a frame, so a frame
			 * that arrives here is always complete. */
			if (len > 0U) {
				/* Account for throughput here, once per captured frame, so the TP figure is
				 * correct for every APP mode and pixel format (MJPEG/YUV/H264/H265). */
				rx_total_bytes += len;
				RTK_LOGS(TAG, RTK_LOG_INFO, "Captured frame %d, len=%d\n", img_cnt + 1, len);
				uvc_img_prepare(buf);
			}

			if (usbh_uvc_put_frame(buf, USBH_UVC_STREAM_INDEX) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Put frame fail\n");
			}

			img_cnt ++;
		}

		/* Halt ISOC; state: ACTIVE -> READY. Frame buffers remain (freed only by usbh_uvc_deinit). */
		usbh_uvc_stop(USBH_UVC_STREAM_INDEX);
		uvc_calculate_tp(img_cnt);

#if (USBH_UVC_APP == USBH_UVC_APP_VFS)
		/* Normal completion (MJPEG reached the frame count; H264/H265 already cleared
		 * uvc_vfs_is_init at 2 MB). Clear it and wake the MJPEG writer so it leaves its
		 * sema-wait and self-deletes -- symmetric with the H264/H265 writer -- so no
		 * writer thread is left hung and uvc_vfs_start() is not double-invoked on the
		 * next attach. No-op for H264/H265 (is_init already 0; sema unused). */
		if (uvc_task_exiting == 0U) {
			uvc_vfs_is_init = 0U;
			if (uvc_vfs_save_img_sema != NULL) {
				rtos_sema_give(uvc_vfs_save_img_sema);
			}
		}
#endif

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
		/* Signal the HTTP upload thread to start uploading PSRAM data */
		RTK_LOGS(TAG, RTK_LOG_INFO, "%s: %u frames (%u bytes) ready for upload\n",
				 USBH_UVC_HTTP_TAG, uvc_httpc_psramp_frame_cnt, uvc_httpc_psramp_total_len);
		rtos_sema_give(uvc_httpc_done_sema);

		/* Block until the upload thread has fully exited (is_init stays 1 for its whole
		 * lifetime now). The thread logs the real outcome itself: "Upload complete: N bytes"
		 * on success, or a connect/write-fail error otherwise -- so no success message is
		 * printed here, which previously fired even when nothing was ever uploaded. */
		while (uvc_httpc_thread_alive == 1U) {
			rtos_time_delay_ms(100);
		}
#endif
#endif

		if (uvc_task_exiting == 1U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Test exit on detach\n");
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
#if (USBH_UVC_HTTPC_BUFFER_MODE == 1)
			/* Wake up httpc thread so it can exit, even if capture was interrupted */
			if (uvc_httpc_done_sema != NULL) {
				rtos_sema_give(uvc_httpc_done_sema);
			}
#else
			/* Wake up httpc thread (MJPEG/ring buffer) so it can check uvc_task_exiting */
			if (uvc_httpc_save_img_sema != NULL) {
				rtos_sema_give(uvc_httpc_save_img_sema);
			}
#endif
#endif
#if (USBH_UVC_APP == USBH_UVC_APP_VFS)
			/* Do NOT clear uvc_vfs_is_init here -- let the vfs thread clear it at its own exit
			 * so uvc_vfs_stop() blocks until the file is closed and uvc_rb is destroyed (safe
			 * hot-plug). The MJPEG thread exits via its uvc_task_exiting check after this sema
			 * give; the H264/H265 thread exits via the uvc_task_exiting loop guard. */
			if (uvc_vfs_save_img_sema != NULL) {
				rtos_sema_give(uvc_vfs_save_img_sema);
			}
#endif
			goto exit;
		}
		/* Normal completion: halt ISOC before waiting for the next start. Stream
		 * resources stay allocated (freed only by usbh_uvc_deinit). */
		usbh_uvc_stop(USBH_UVC_STREAM_INDEX);
#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
		uvc_cycle_cnt++;
		uvc_frame_total += (u32)img_cnt;
		if (img_cnt >= USBH_UVC_LOOP) {
			uvc_cycle_pass++;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "Cycle %u %s: frames %d, total pass %u fail %u frames %u, heap 0x%x\n", uvc_cycle_cnt,
				 (img_cnt >= USBH_UVC_LOOP) ? "PASS" : "FAIL", img_cnt, uvc_cycle_pass, uvc_cycle_cnt - uvc_cycle_pass,
				 uvc_frame_total, rtos_mem_get_free_heap_size());
		/* Next cycle on the same device: set param, start, capture, stop again */
		uvc_cycle_retry();
#endif
	}

exit:
	/* Halt ISOC on every terminal exit path (detach, frame truncation, init
	 * failure). Stream resources (frame buffers/semaphores/threads) are NOT freed
	 * here -- they were allocated once in usbh_uvc_init() and are released by
	 * usbh_uvc_deinit() (called by the hotplug handler on detach, or by the main
	 * task on shutdown). usbh_uvc_stop is idempotent (no-op once not ACTIVE). */
	usbh_uvc_stop(USBH_UVC_STREAM_INDEX);

	/* Clean up worker thread resources after the thread has exited.
	* Worker threads set *_is_init=0 before self-deleting. */
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
	uvc_httpc_stop();
#elif (USBH_UVC_APP == USBH_UVC_APP_VFS)
	uvc_vfs_stop();
#endif

	uvc_task = NULL;
	/* Last action before self-deleting: the hotplug thread is allowed to free the
	   stream resources the moment this reads back as 0. */
	uvc_task_alive = 0U;
	rtos_task_delete(NULL);
}

/* Attach thread: creates one frame worker per attach until stopped */
static void example_usbh_uvc_attach_thread(void *param) {
	int ret = 0;

	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A failed worker creation tears the stack down here through usbh_deinit(), which waits for no ISR
	   on another core: run on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	while (uvc_app.quit == 0U) {
		if (rtos_sema_take(uvc_attach_sema, RTOS_SEMA_MAX_COUNT) == RTK_SUCCESS) {
			if (uvc_app.quit != 0U) {
				break;
			}
			/* One worker at a time: an attach seen while the previous worker is still alive
			   or the teardown is running belongs to the stack being torn down. The re-init
			   re-enumerates a device still plugged in and attaches again. */
			if ((uvc_task_alive != 0U) || (uvc_task_exiting != 0U)) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "Attach during teardown, skip\n");
				continue;
			}
			/* Raised before the create, not inside the thread body: the new task may
			   not run immediately, and a detach arriving in that window must still
			   see a live worker and join it rather than tear the stream down. */
			uvc_task_alive = 1U;
			ret = rtos_task_create(&uvc_task, "usbh_uvc_test_thread", example_usbh_uvc_test, NULL,
								   USBH_UVC_TEST_THREAD_STACK_SIZE, USBH_UVC_TEST_THREAD_PRIORITY);
			if (ret != RTK_SUCCESS) {
				uvc_task_alive = 0U;
				RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH UVC demo aborted\n");
				if (usb_app_ctx_claim_stop(&uvc_app) != 0U) {
					/* No stop is in flight: join the hotplug thread and tear the stack down here.
					   On a timeout everything is kept, a worker may still touch it. */
					if (uvc_teardown(USBH_UVC_WORKERS - 1U) != RTK_SUCCESS) {
						RTK_LOGS(TAG, RTK_LOG_ERROR, "Teardown timeout\n");
					}
					rtos_task_delete(NULL);
				}
				break;
			}
		}
	}

	usb_app_ctx_leave(&uvc_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Bring the stack, the attach thread and the hotplug thread up
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if running, or the first error, with everything already created rolled back
  */
static int uvc_start(void) {
	rtos_task_t task;
	int ret = 0;

	ret = usb_app_ctx_begin(&uvc_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}
	uvc_task_exiting = 0U;
#if (USBH_UVC_APP == USBH_UVC_APP_SIMPLE)
	uvc_cycle_cnt = 0U;
	uvc_cycle_pass = 0U;
	uvc_frame_total = 0U;
#endif

	ret = rtos_sema_create(&uvc_attach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uvc_detach_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uvc_start_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto free_sema_exit;
	}

	ret = rtos_sema_create(&uvc_setparam_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		goto free_sema_exit;
	}

	ret = rtos_mutex_create(&uvc_buf_mutex);
	if (ret != RTK_SUCCESS) {
		goto free_sema_exit;
	}

	ret = usbh_init(&usbh_cfg, NULL);
	if (ret != RTK_SUCCESS) {
		goto free_sema_exit;
	}

	ret = usbh_uvc_init(&uvc_cb, &uvc_cfg);
	if (ret != RTK_SUCCESS) {
		goto usb_deinit_exit;
	}

	/* All class drivers registered; start USB TRX so enumeration can run. */
	usbh_start();
	uvc_stack_ready = 1U;

	ret = rtos_task_create(&task, "usbh_uvc_attach_thread", example_usbh_uvc_attach_thread, NULL,
						   USBH_UVC_ATTACH_THREAD_STACK_SIZE, USBH_UVC_ATTACH_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		goto uvc_deinit_exit;
	}

#if USBH_UVC_HOT_PLUG
	/* Created last: it owns the stack once running, so nothing after it can fail */
	ret = rtos_task_create(&task, "usbh_uvc_hotplug_thread",
						   example_usbh_uvc_hotplug_thread, NULL,
						   USBH_UVC_HOTPLUG_THREAD_STACK_SIZE, USBH_UVC_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH UVC demo aborted\n");
		if (usb_app_ctx_claim_stop(&uvc_app) == 0U) {
			/* The attach thread found it can not go on and finishes the teardown itself.
			   It joins the hotplug thread too: leave in place of the one never created. */
			usb_app_ctx_leave(&uvc_app);
			if (usb_app_ctx_wait_idle(&uvc_app) != RTK_SUCCESS) {
				return -RTK_ERR_TIMEOUT;
			}
			return ret;
		}
		/* Join the attach thread and the frame worker it may have created, as a stop does */
		if (uvc_teardown(1U) != RTK_SUCCESS) {
			return -RTK_ERR_TIMEOUT;
		}
		return ret;
	}
#endif

	return RTK_SUCCESS;

uvc_deinit_exit:
	uvc_stack_ready = 0U;
	usbh_stop();
	usbh_uvc_deinit();

usb_deinit_exit:
	usbh_deinit();

free_sema_exit:
	uvc_free_resource();
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBH UVC demo aborted\n");
	usb_app_ctx_end(&uvc_app);

	return ret;
}

/* Standalone entry thread: brings the demo up and leaves */
static void example_usbh_uvc_task(void *param) {
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbh_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	if (uvc_start() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Start fail\n");
	}
	rtos_task_delete(NULL);
}

#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
/* Dotted-quad IPv4 check: four decimal fields 0..255, no leading sign, nothing else */
static int uvc_check_ip(const char *ip) {
	u32 field = 0U;
	u32 digits = 0U;
	u32 dots = 0U;
	const char *p;

	for (p = ip; *p != '\0'; p++) {
		if ((*p >= '0') && (*p <= '9')) {
			field = (field * 10U) + (u32)(*p - '0');
			digits++;
			if ((digits > 3U) || (field > 255U)) {
				return -RTK_ERR_BADARG;
			}
		} else if ((*p == '.') && (digits != 0U) && (dots < 3U)) {
			dots++;
			field = 0U;
			digits = 0U;
		} else {
			return -RTK_ERR_BADARG;
		}
	}

	return ((dots == 3U) && (digits != 0U)) ? RTK_SUCCESS : -RTK_ERR_BADARG;
}
#endif

static void uvc_cmd_usage(void) {
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBHUVC=<cmd>[,<args>]\n");
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
	RTK_LOGS(TAG, RTK_LOG_INFO, "  ip,<a.b.c.d>  IPv4 address of the HTTP server the frames are posted to,\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "                default %s; set it before the WiFi/HTTPC connection is up\n", USBH_UVC_HTTPC_SERVER);
#endif
	RTK_LOGS(TAG, RTK_LOG_INFO, "  status        Print the app and the camera state\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  help          Print this help\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "ip needs USBH_UVC_APP USBH_UVC_APP_HTTPC\n");
}

static int uvc_cmd(u16 argc, char *argv[]) {
	const char *cmd = (argc != 0U) ? argv[0] : NULL;

	if ((cmd == NULL) || (_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		uvc_cmd_usage();
		return (cmd == NULL) ? -RTK_ERR_BADARG : RTK_SUCCESS;
	}
	if (uvc_app.state != USB_APP_STATE_RUNNING) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not running\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "status") == 0) {
		if (argc != 1U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUVC=status\n");
			return -RTK_ERR_BADARG;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "app: %d\n", USBH_UVC_APP);
		RTK_LOGS(TAG, RTK_LOG_INFO, "device: %s\n", ((uvc_stack_ready != 0U) && (uvc_task_alive != 0U)) ? "streaming" : "idle");
		RTK_LOGS(TAG, RTK_LOG_INFO, "format: %dx%d@%d\n", USBH_UVC_WIDTH, USBH_UVC_HEIGHT, USBH_UVC_FRAME_RATE);
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
		RTK_LOGS(TAG, RTK_LOG_INFO, "server: %s\n", uvc_httpc_server_ip);
#endif
		return RTK_SUCCESS;
	}

	if (_stricmp(cmd, "ip") != 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBHUVC=help\n", cmd);
		return -RTK_ERR_BADARG;
	}
#if (USBH_UVC_APP == USBH_UVC_APP_HTTPC)
	if ((argc != 2U) || (uvc_check_ip(argv[1]) != RTK_SUCCESS)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBHUVC=ip,<a.b.c.d>\n");
		return -RTK_ERR_BADARG;
	}

	snprintf(uvc_httpc_server_ip, sizeof(uvc_httpc_server_ip), "%s", argv[1]);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Server %s\n", uvc_httpc_server_ip);

	return RTK_SUCCESS;
#else
	RTK_LOGS(TAG, RTK_LOG_ERROR, "Not support\n");
	return -RTK_ERR_BADARG;
#endif
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void uvc_atcmd(u16 argc, char **argv) {
	int ret = uvc_cmd((argc != 0U) ? (u16)(argc - 1U) : 0U, &argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Start the UVC host, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbh_uvc_start(void) {
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UVC demo start\n");

	return uvc_start();
}

/**
  * @brief  Stop the UVC host and release everything it owns
  * @note   Task context only. Safe to call when not running.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbh_uvc_stop(void) {
	if (usb_app_ctx_claim_stop(&uvc_app) == 0U) {
		/* Idle, or a worker found it can not go on and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&uvc_app);
	}

	if (uvc_teardown(USBH_UVC_WORKERS) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UVC demo stop\n");

	return RTK_SUCCESS;
}

void example_usbh_uvc(void) {
	int ret;
	rtos_task_t task;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBH UVC demo start\n");

	ret = rtos_task_create(&task, "example_usbh_uvc_thread", example_usbh_uvc_task, NULL,
						   USBH_UVC_INIT_THREAD_STACK_SIZE, USBH_UVC_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create USBH UVC thread fail\n");
	}
}
