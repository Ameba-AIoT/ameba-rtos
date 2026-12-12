/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_UVC_H
#define USBH_UVC_H

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"
#include "dlist.h"
#include "usbh_uvc_desc.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup USB_Host_API USB Host API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Host_Constants USB Host Constants
 * @{
 */
/** @addtogroup Host_UVC_Constants Host UVC Constants
 * @{
 */

#ifdef CONFIG_SUPPORT_USBH_UVC_HW_DEC
#define USBH_UVC_USE_HW                               1U      /**< Enable usage of UVC hardware decoder. */
#else
#define USBH_UVC_USE_HW                               0U      /**< Disable usage of UVC hardware decoder. */
#endif

#if USBH_UVC_USE_HW
#include "usbh_hw_uvc.h"
#endif

/* Video format selectors for usbh_uvc_s_ctx_t.fmt_type.
 * MJPEG/YUV/H264 values coincide with the UVC VS Format bDescriptorSubtype.
 * H.264 and H.265 both arrive as frame-based (subtype 0x10) and are told
 * apart by the driver via guidFormat, so H265 uses a driver-private selector
 * value (there is no dedicated UVC subtype for it). */
#define USBH_UVC_FORMAT_MJPEG                         0x6U    /**< Motion-JPEG format. */
#define USBH_UVC_FORMAT_YUV                           0x4U    /**< Uncompressed YUV format. */
#define USBH_UVC_FORMAT_H264                          0x10U   /**< H.264 (frame-based) format. */
#define USBH_UVC_FORMAT_H265                          0x30U   /**< H.265/HEVC (frame-based) format (driver-private selector). */

/* Configuration */
/*
 * Number of VideoStreaming (VS) streams the driver instantiates. This macro
 * bounds two things at once:
 *   1. How many streams usbh_uvc_init()/usbh_uvc_deinit() allocate/release.
 *      init/deinit take NO stream_index: they prepare/free ALL streams in one call.
 *   2. The valid range of the stream_index argument on the data-flow APIs
 *      (set_param/start/get_frame/put_frame/stop): 0 .. USBH_UVC_VS_DESC_MAX_NUM-1.
 * Single-stream camera: keep this at 1 -> the only valid stream_index is 0.
 * Dual-stream  camera : set this to 2 -> stream_index may be 0 or 1.
 * Maximum supported value is 2.
 */
#define USBH_UVC_VS_DESC_MAX_NUM                      1U

/* Maximum number of VideoStreaming alternate settings supported.
 * The actual number of alternate settings depends on the capabilities
 * of the connected UVC camera.
 */
#define USBH_UVC_VS_ALTS_MAX_NUM                      12U

/* USB Vedio Frame Configuration */
#define USBH_UVC_GET_FRAME_TIMEOUT                    1000U   /**< Timeout for getting a frame in ms. */
#define USBH_UVC_VIDEO_FRAME_NUMS                     3U      /**< Number of video frame buffers. Fixed to 3 if using HW decoder. */

/* Max retries for SET_INTERFACE(intf, alt) when STATUS IN is NAKed. */
#define USBH_UVC_SET_ALT_RETRY_MAX                    15U      /**< Max retries for SET_ALT (SET_INTERFACE) failures. */

#if (USBH_UVC_USE_HW == 0)
/* USB Request Block (URB) Configuration
 * SW path uses a lock-free SPSC ring of single-packet URBs: each URB slot holds
 * exactly one mps (cur_setting.xfer_len) isoc packet. Depth = USBH_UVC_URB_NUMS
 * (usable depth is NUMS-1; one slot is always the in-flight tail). The ISR (producer)
 * gives urb_ready_sema only once the ready-count reaches USBH_UVC_URB_WATERMARK; the
 * combine thread (consumer) then batch-drains the whole ring. Both are tunable. */
#define USBH_UVC_URB_NUMS                             12U     /**< Ring depth: number of single-packet URB slots (usable = NUMS-1). */
#define USBH_UVC_URB_WATERMARK                        6U      /**< ISR wakes combine thread when ready URB count >= this. Must be < USBH_UVC_URB_NUMS. */
#define USBH_UVC_URB_PACKET_NUM                       1U      /**< Payload packets per URB slot; also the packet_info[] entry count. */

/* Task Configuration */
#define USBH_UVC_COMBINE_TASK_STACK                    768U   /**< Stack size for the combine task in bytes. */
#define USBH_UVC_COMBINE_TASK_PRIORITY                 5U      /**< Priority of the combine task. */
#endif

/* Debug / Error Handling */
#define USBH_UVC_DEBUG                                 0U

/** @} End of Host_UVC_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 * @{
 */
/** @addtogroup Host_UVC_Types Host UVC Types
 * @{
 */

/**
 * @brief UVC Streaming State.
 */
typedef enum {
	UVC_STREAM_OFF = 0U,  /**< No streaming resources: before usbh_uvc_stream_open() / after usbh_uvc_stream_close(). */
	UVC_STREAM_READY,     /**< Resources ready, idle: after usbh_uvc_stream_open() / after usbh_uvc_stream_stop(). */
	UVC_STREAM_ACTIVE,    /**< Actively transferring: after usbh_uvc_stream_start(). */
} usbh_uvc_streaming_state_t;

/**
 * @brief UVC Frame Buffer State.
 */
typedef enum  {
	UVC_FRAME_INIT = 0U,   /**< Frame buffer initialized / empty. */
	UVC_FRAME_FLYING,      /**< Frame is being filled (memcpying/receiving). */
	UVC_FRAME_READY,       /**< Frame is complete and ready to commit to application. */
	UVC_FRAME_INUSE        /**< Frame is currently held by the application. */
} usbh_uvc_frame_state_t;

/**
 * @brief UVC Stream Context / Parameters.
 */
typedef struct  {
	u32 frame_buf_size;    /**< Size of a single video frame buffer in bytes. */
	u16 width;             /**< Video frame width in pixels. */
	u16 height;            /**< Video frame height in pixels. */
	u8 frame_rate;         /**< Video frame rate (fps), 0 for the default frame rate of the device. */
	u8 fmt_type;           /**< Video format type (e.g., USBH_UVC_FORMAT_MJPEG). */
} usbh_uvc_s_ctx_t;

/**
 * @brief Configuration for the UVC host class.
 * @details Carries every UVC host option: the per-stream frame buffer size and, on SoCs with
 *          the hardware decoder, its ISR priority. Host-global parameters (speed, FIFO depths,
 *          main task stack and priority, ISR priority) live in @ref usbh_config_t instead.
 * @note  The structure is stored by pointer, not copied, so it shall remain valid until
 *        @ref usbh_uvc_deinit.
 */
typedef struct  {
	u32 frame_buf_size;    /**< Size of a single video frame buffer in bytes (applied to every stream at init). */
#if USBH_UVC_USE_HW
	u8 hw_isr_pri;         /**< UVC hardware ISR priority. */
#endif
} usbh_uvc_config_t;

/**
 * @brief UVC Host User Callback Interface.
 */
typedef struct {
	/**
	 * @brief Callback invoked during UVC driver initialization.
	 *        Used for application-specific resource setup.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*init)(void);

	/**
	 * @brief Callback invoked during UVC driver de-initialization.
	 *        Used for application-specific resource cleanup.
	 */
	void (*deinit)(void);

	/**
	 * @brief Callback invoked when a UVC device is attached.
	 */
	void (*attached)(void);

	/**
	 * @brief Callback invoked when a UVC device is detached.
	 */
	void (*detached)(void);

	/**
	 * @brief Callback invoked when the device setup phase is complete.
	 */
	void (*setup)(void);

	/**
	 * @brief Callback invoked when the UVC parameter-setting sequence
	 *        (Probe/Commit/SET_INTERFACE) completes; status is RTK_SUCCESS
	 *        on success, -RTK_ERR_NOMEM if the streaming buffers cannot be
	 *        allocated, or -RTK_ERR_IO on any other failure.
	 * @note  Called from the usbh_uvc_set_param() caller before it returns the same status.
	 */
	void (*set_param)(int status);
} usbh_uvc_cb_t;

/**
 * @brief UVC Video Frame Structure.
 *        Represents a single video frame node in the queue.
 */
typedef struct {
	u8 *buf;                    /**< Pointer to the data buffer containing the frame. */
	u32 byteused;               /**< Actual number of bytes used in the buffer (frame size). */
	u32 timestamp;              /**< Presentation timestamp of the frame. */
#if USBH_UVC_DEBUG
	u32 get_frame_ts;           /**< Timestamp recorded when consumer gets this frame. */
#endif
	struct list_head list;      /**< Linked list node for queue management. */
	u8 err;                     /**< Error flags associated with this frame. */
	u8 state;                   /**< Current state of this frame buffer, @ref usbh_uvc_frame_state_t. */
} usbh_uvc_frame_t;

/** @} End of Host_UVC_Types group */
/** @} End of USB_Host_Types group */

/*
 * The types below are internal to the UVC host driver (shared across the
 * class / parse / stream modules). They are not part of the application-facing
 * API but live in this single public header so it stays the one include every
 * UVC translation unit needs, mirroring the sibling class convention.
 */

/* --- Descriptor-parse module types (usbh_uvc_parse.c) --- */

typedef struct {
	u32 dwDefaultFrameInterval;
	u32 *dwFrameInterval;
	u16 wWidth;
	u16 wHeight;
	u8  bFrameIndex;
	u8  bFrameIntervalType;
} __PACKED usbh_uvc_vs_frame_t;

typedef struct {
	usbh_uvc_vs_frame_t *frame;
	u32 frame_num;
	u8 type;
	u8 index;
} usbh_uvc_vs_format_t;

typedef struct {
	usbh_uvc_vc_header_desc_t *vcheader;
	u8 bInterfaceNumber;
} usbh_uvc_vc_t;

typedef struct {
	void *p;
	usbh_ep_desc_t *endpoint;
} usbh_uvc_alt_t;

typedef struct {
	usbh_uvc_vs_format_t *format;
	u32 format_num;
	usbh_uvc_alt_t altsetting[USBH_UVC_VS_ALTS_MAX_NUM];
	u8 bInterfaceNumber;
	u8 alt_num;
} usbh_uvc_vs_t;

typedef struct {
	usbh_uvc_vs_t vs_intf[USBH_UVC_VS_DESC_MAX_NUM];
	usbh_uvc_vc_t vc_intf;
	u8 vs_num;
} usbh_uvc_cfg_t;

/* --- Streaming module types (usbh_uvc_stream.c) --- */

typedef struct {
	usbh_uvc_alt_t *altsetting;
	usbh_uvc_vs_t *cur_vs_intf;
	usbh_pipe_t pipe;
	u32 xfer_len;                           /**< Bytes of one service interval of the endpoint, mps * mult */
	u8 bAlternateSetting;
	u8 bInterfaceNumber;
	u8 valid;
} usbh_uvc_setting_t;

#if USBH_UVC_USE_HW == 0
typedef struct {
	u32 offset;
	u32 length;
} usbh_uvc_packet_desc_t;

typedef struct {
	u8 *addr;
	usbh_uvc_packet_desc_t packet_info[USBH_UVC_URB_PACKET_NUM];
	u8 index;
	u8 packet_num;
#if USBH_UVC_DEBUG
	__IO u8 owner;
#endif
} usbh_uvc_urb_t;
#endif

#if USBH_UVC_USE_HW
typedef struct {
	u8 err_ch0_buf0_ov;
	u8 err_ch0_buf1_ov;
	u8 err_ch0_buf0_h;
	u8 err_ch0_buf1_h;
	u8 err_ch1_buf0_ov;
	u8 err_ch1_buf1_ov;
	u8 err_ch1_buf0_h;
	u8 err_ch1_buf1_h;
	u8 err_ch0_buf0_fl;
	u8 err_ch0_buf1_fl;
	u8 err_ch1_buf0_fl;
	u8 err_ch1_buf1_fl;
	u8 err_ch0_dma;     /**< Channel 0: CH0_BUF*_DMA_ERR interrupts (buffer overrun or bus error). */
	u8 err_ch1_dma;     /**< Channel 1: CH1_BUF*_DMA_ERR interrupts (buffer overrun or bus error). */
} usbh_uvc_err_t;
#endif

typedef struct {
	usbh_uvc_vs_t *vs_intf;                 /**< Pointer to Video Streaming Interface */

	/* Stream state */
	__IO u8 stream_state;                   /**< Stream state, @ref usbh_uvc_streaming_state_t */
	u8 stream_idx;                          /**< Stream Index (0 or 1 for dual stream support) */
	u8 alt_active;                          /**< Device parked on the streaming altsetting: 0 (alt 0, no isoc ep), 1 (working alt). */
	u8 trunc_warned;                        /**< Truncation already reported this round: throttles the ISR-context warning */

	usb_os_task_t combine_task;             /**< Handle for the SW decoding thread */

	/* Frame delivery to the App */
	usb_os_sema_t frame_sema;               /**< Semaphore to notify App: "Frame Ready" */
	__IO u8 get_valid;                      /**< 1 while a thread is inside get_frame, refer to usbh_uvc_exit_get_frame() */
	__IO u8 put_valid;                      /**< 1 while a thread is inside put_frame, refer to usbh_uvc_exit_get_frame() */
	u8 *frame_buf;                          /**< Raw memory block allocated for all frames */
	u32 frame_buffer_size;                  /**< Size of one frame buffer */

#if USBH_UVC_USE_HW
	usbh_hw_uvc_dec_t *uvc_dec;             /**< Handle for UVC hardware combiner */
#if (USBH_HW_UVC_DEBUG == 1)
	__IO u8 get_fail_dumped;                /**< Get-fail register snapshot of this streaming round: 0 none, 1 requested, 2 taken. */
#endif
#else
	/*
	* Data Structure Hierarchy for (USBH_UVC_USE_HW == 0)
	*
	* +-----------------------------------------------------------------------+
	* |                          Video Frame (Image)                          |
	* | (Composed of data extracted from multiple sequentially processed URBs)|
	* +-----------------------------------------------------------------------+
	*            ^                    ^                    ^
	*            | Append             | Append             | Append
	* +--------------------+  +--------------------+  +--------------------+
	* |       URB 1        |  |       URB 2        |  |   URB N (End)      |
	* | (Batch of Packets) |  | (Batch of Packets) |  | (Batch of Packets) |
	* +--------------------+  +--------------------+  +--------------------+
	*      ^     ^     ^
	*      |     |     |
	*   +-----+-----+-----+
	*   | Pkt | Pkt | Pkt | ... (USB Bus Data: Header + Payload)
	*   +-----+-----+-----+
	*
	* Summary:
	* 1. One ISOC IN transaction fill one packet.
	* 2. Multiple Packets fill one URB.
	* 3. Multiple URBs fill one Frame.
	* Frames form the stream, which is delivered to the App on a per-frame basis.
	*/
	/* SW combine thread */
	__IO u8 complete_on;                    /**< Flag for Thread Loop: 1=Run, 0=Exit (controls combine task lifecycle) */
	__IO u8 complete_flag;                  /**< Flag for ISR Gate: 1=Allow pushing to queue, 0=Drop (protects queue access) */
	__IO u8 is_resource_safe;               /**< Flag for uvc resource: 0 (UnSafe), 1 (Safe). */
	__IO u8 next_xfer;                      /**< Flag for next xfer: 0 (Stop), 1 (Start). */
	__IO u8 xfer_busy;                      /**< Owner of xfer: 0 none bound, 1 a task is starting it, 2 its completion keeps it going */
	__IO u8 combine_busy;                   /**< 1 while the combine thread is inside a URB batch, refer to usbh_uvc_stream_pause_combine() */

	/* URB ring */
	usb_os_sema_t urb_ready_sema;           /**< Queue: ready for give */
	usbh_uvc_urb_t *urb[USBH_UVC_URB_NUMS]; /**< URB object pool */
	u8 *urb_buffer;                         /**< Raw memory block for URB */
	usbh_xfer_t xfer;                       /**< Core-driven ISOC IN xfer, one service interval into each URB slot */
	u16 urb_buffer_size;                    /**< Size of one URB buffer */
	__IO u8 urb_head;                       /**< SPSC ring READ cursor (combine thread owns): next filled slot to consume */
	u8 cur_urb;                             /**< Index of the URB currently being filled by combine_urb */
	u8 cur_packet;                          /**< Index of the packet within the current URB */
	u8 last_fid;                            /**< Last Frame ID (toggled bit in UVC payloadheader) */
	u8 header_warned;                       /**< Bad payload header already reported this round: throttles its log */

	/* Free/ready frame lists */
	usb_os_lock_t frame_mutex;              /**< Mutex protecting frame lists */
	usbh_uvc_frame_t *cur_frame_buf;        /**< Pointer to the frame currently being assembled */
	struct list_head frame_empty;           /**< List of free frames ready to be filled */
	struct list_head frame_chain;           /**< List of completed frames ready for App */

#endif /* USBH_UVC_USE_HW == 0 */

	/* Interface setting and Probe/Commit */
	usbh_uvc_setting_t cur_setting;         /**< Current interface setting (Alt setting) */
	usbh_uvc_stream_control_t stream_ctrl;  /**< UVC Probe/Commit control data */

	/* Frame object pool */
	usbh_uvc_frame_t frame_buffer[USBH_UVC_VIDEO_FRAME_NUMS]; /**< Frame object pool (Metadata) */

#if (USBH_UVC_USE_HW == 0) && USBH_UVC_DEBUG
	u32 rx_frame_cnt;                       /**< Counters of valid frames successfully pushed to App queue */
	u32 err_frame_cnt;                      /**< Counters of frames dropped due to UVC payloadheader error bit */
	u32 trunc_frame_cnt;                    /**< Counters of frames dropped because they exceeded frame_buffer_size */
	u32 drop_frame_cnt;                     /**< Counters of ready frames forcibly discarded (App is too slow) */
	u32 dec_no_buf_cnt;                     /**< Counters of drops due to no buffer available at combine start */
	u32 foi_no_buf_cnt;                     /**< Counters of drops due to no buffer available at FID toggle */
	u32 eof_no_buf_cnt;                     /**< Counters of drops due to no buffer available at EOF */
	u32 next_no_buf_cnt;                    /**< Counters of total failed attempts to acquire a free buffer */
	u32 reuse_cnt;
#endif
} usbh_uvc_stream_t;

/**
 * @brief UVC Host driver context (internal root object).
 */
typedef struct {
	usb_host_t *host;
	const usbh_uvc_cb_t *cb;
	u8 *request_buf;
	usb_os_lock_t ctrl_lock;                /**< One control sequence at a time, owner of request_buf, refer to usbh_uvc_set_param() */

	usbh_uvc_cfg_t uvc_desc;
	usbh_uvc_stream_t stream[USBH_UVC_VS_DESC_MAX_NUM];

#if USBH_UVC_USE_HW
	/**
	 * @brief Called when the HW UVC engine reports an error condition.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] err: Bitmask of HW UVC error flags (USBH_HW_UVC_CHx_BUFx_OVERSIZE / _HEADER).
	 */
	void (*hw_error)(u32 err);
	usbh_uvc_err_t hw_stats;
	usbh_uvc_err_t hw_stats_shadow;
	u8 hw_isr_pri;
	__IO u8 hw_irq_ref_cnt;
#if USBH_UVC_DEBUG
	/* HW Dump Task control */
	usb_os_task_t hw_dump_task;
	usb_os_sema_t hw_dump_sema;
	__IO u8 hw_dump_task_alive;
	__IO u8 hw_dump_task_exit;
#endif
#endif

#if (USBH_UVC_USE_HW == 0) && USBH_UVC_DEBUG
	/* SW Dump Task control */
	usb_os_task_t sw_dump_task;
	__IO u8 sw_dump_task_alive;
	__IO u8 sw_dump_task_exit;
	u32 isoc_rx_start_cnt;                  /**< ISOC IN intervals resubmitted by the completion */
	u32 isoc_rx_done_cnt;                   /**< ISOC IN intervals received */
	u32 isoc_rx_err_cnt;                    /**< ISOC IN intervals failed */
	u32 isoc_rx_resume_cnt;                 /**< Stalled ISOC IN streams restarted by the combine thread */
	u32 isoc_in_empty_cnt;                  /**< ISOC IN intervals the device left empty */
	u32 max_hold_frame_ms;
	u32 max_combine_cost_us;                /**< Max combine_urb() cost per URB (us) */
	u32 max_memcpy_cost_us;                 /**< Max single payload memcpy cost inside combine_urb (us) */
	u32 max_publish_cost_us;                /**< Max next_frame_buffer (publish + rotate) cost (us) */
	u32 max_batch_drain_us;                 /**< Max time to drain the whole ready ring in one wake (us) */
	u32 max_batch_cnt;                      /**< Max URBs drained in one wake (for watermark tuning) (us) */
#endif
} usbh_uvc_host_t;

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 * @{
 */
/** @addtogroup Host_UVC_Functions Host UVC Functions
 * @{
 */

/**
 * @brief  Initializes the UVC host class driver.
 *         Registers the application callback handler and global context, and
 *         allocates all per-stream runtime resources (frame buffers, frame lists,
 *         semaphores, mutexes and worker threads / HW channels) for every stream,
 *         moving them to the READY state. The per-stream frame buffer size is taken
 *         from cfg->frame_buf_size. This does NOT begin data transfer.
 * @note   The public API has a single data-flow axis:
 *           usbh_uvc_start() <-> usbh_uvc_stop()
 *         Lifecycle order: usbh_uvc_init() (resources ready here) ->
 *         usbh_uvc_set_param() -> usbh_uvc_start() (transfer begins here) ->
 *         usbh_uvc_get_frame() / usbh_uvc_put_frame() -> usbh_uvc_stop().
 *         Resources are released by usbh_uvc_deinit().
 * @note   usbh_uvc_init()/usbh_uvc_deinit() take no stream_index: they prepare/release
 *         ALL streams at once (count = USBH_UVC_VS_DESC_MAX_NUM). A specific stream
 *         is then selected by the stream_index argument on the data-flow APIs. For a
 *         single-stream camera (USBH_UVC_VS_DESC_MAX_NUM = 1) stream_index must be 0;
 *         a dual-stream camera (= 2) accepts stream_index 0 or 1.
 * @param[in] cb: Pointer to the user-defined callback structure.
 * @param[in] cfg: Pointer to the class configuration. See @ref usbh_uvc_config_t.
 * @return 0 on success, non-zero on failure.
 */
int usbh_uvc_init(const usbh_uvc_cb_t *cb, const usbh_uvc_config_t *cfg);

/**
 * @brief  Sets video streaming parameters for the interface.
 *         Performs negotiation (PROBE/COMMIT, SET_INTERFACE) with the device and waits for it.
 * @note   Blocking: task context only, not from a class or host callback. Bounded by its probe/commit and
 *         SET_INTERFACE requests, each USBH_CTRL_XFER_TIMEOUT_MS.
 * @param[in] para: Pointer to the desired stream parameters.
 * @param[in] stream_index: VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 * @return 0 on success, non-zero on failure: -RTK_ERR_BADARG for a bad parameter, -RTK_ERR_IO with
 *         no device set up or a failed negotiation, -RTK_ERR_NOMEM if the streaming buffers cannot be allocated.
 */
int usbh_uvc_set_param(usbh_uvc_s_ctx_t *para, u8 stream_index);

/**
 * @brief  Start video streaming and kick off isochronous data transfer.
 *         Data-flow-axis entry; the stream resources are ready after usbh_uvc_init()
 *         and must be negotiated (usbh_uvc_set_param) first. Pair with usbh_uvc_stop().
 * @note   Blocking: task context only, not from a class or host callback. A restart after usbh_uvc_stop() waits
 *         for its SET_INTERFACE, bounded by USBH_CTRL_XFER_TIMEOUT_MS.
 * @param[in] stream_index: VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 * @return 0 on success, non-zero on failure.
 */
int usbh_uvc_start(u8 stream_index);

/**
 * @brief  Retrieves a ready video frame from the driver's output queue.
 * @param[in] stream_index: VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 * @return Pointer to a valid `usbh_uvc_frame_t` if available, otherwise NULL.
 * @note   Blocking: task context only, not from a class or host callback. Bounded by USBH_UVC_GET_FRAME_TIMEOUT.
 * @note   One consumer thread per stream: usbh_uvc_stop() and usbh_uvc_deinit() wait for the
 *         call in progress to return, so they must not be called from inside it.
 */
usbh_uvc_frame_t *usbh_uvc_get_frame(u8 stream_index);

/**
 * @brief  Returns a processed frame back to the driver's free pool.
 *         Must be called after the application finishes using the frame, and for every
 *         frame got before usbh_uvc_stop(): usbh_uvc_start() refuses to restart the HW
 *         decoder while one is still held.
 * @param[in] frame    Pointer to the frame to be released. Must be obtained via usbh_uvc_get_frame().
 * @param[in] stream_index  VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 * @note   Same single consumer thread per stream as usbh_uvc_get_frame().
 * @return 0 on success, -RTK_ERR_BADARG on invalid parameters, -RTK_ERR_IO if the frame lock failed.
 */
int usbh_uvc_put_frame(usbh_uvc_frame_t *frame, u8 stream_index);

/**
 * @brief  Stop video streaming and return to the ready state (resources retained).
 *         Data-flow-axis exit; the stream stays ready and can be re-started with
 *         usbh_uvc_start() without re-init. Pair with usbh_uvc_start().
 * @note   Blocking: task context only, not from a class or host callback. Bounded by the get_frame() call in
 *         progress and the SET_INTERFACE, USBH_CTRL_XFER_TIMEOUT_MS.
 * @param[in] stream_index: VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 * @return 0 on success, non-zero on failure.
 */
int usbh_uvc_stop(u8 stream_index);

/**
 * @brief  De-initializes the UVC host class driver and releases resources.
 *         Releases everything allocated by usbh_uvc_init() (frame buffers, frame
 *         lists, semaphores, mutexes and worker threads / HW channels) for every
 *         stream and wakes up any thread blocked in usbh_uvc_get_frame().
 * @note   Blocking: task context only, not from a class or host callback. No upper bound: waits for the host task
 *         to leave the class, see @ref usbh_class_unregister().
 */
void usbh_uvc_deinit(void);

#if USBH_UVC_DEBUG
/**
 * @brief  Dumps UVC device information for debugging purposes.
 *         Prints descriptors, interfaces, supported formats/frames, and current stream settings to the log.
 * @return None.
 */
void usbh_uvc_dump_dev_info(void);

#if (USBH_UVC_USE_HW == 0)
/**
 * @brief  Clear class-layer frame and drop statistics via RTK_LOGS.
 *         Call from the application at the start of each measurement round.
 * @param[in] stream_index: VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 */
void usbh_uvc_clear_stats(u8 stream_index);

/**
 * @brief  Print class-layer frame and drop statistics via RTK_LOGS.
 *         Call from the application at the end of each measurement round.
 * @param[in] stream_index: VideoStreaming stream index, range 0 .. USBH_UVC_VS_DESC_MAX_NUM-1
 *                     (must be 0 for a single-stream camera).
 */
void usbh_uvc_print_stats(u8 stream_index);
#endif
#endif

/** @} End of Host_UVC_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_UVC_H */
