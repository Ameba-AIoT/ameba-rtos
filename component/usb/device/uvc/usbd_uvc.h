/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBD_UVC_H
#define USBD_UVC_H

/* Includes ------------------------------------------------------------------*/

#include "dlist.h"
#include "usbd_video.h"
#include "usb_ring_buf.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup USB_Device_API USB Device API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Device_Constants USB Device Constants
 *  @{
 */
/** @defgroup Device_UVC_Constants Device UVC Constants
 *  @brief Interface indices, event codes and descriptor lengths of the UVC class.
 *  @{
 */

#define USBD_UVC_INTF_CONTROL           0
#define USBD_UVC_INTF_STREAMING         1

#define USBD_UVC_EVENT_FIRST            0
#define USBD_UVC_EVENT_CONNECT          1
#define USBD_UVC_EVENT_DISCONNECT       2
#define USBD_UVC_EVENT_STREAMON         3
#define USBD_UVC_EVENT_STREAMOFF        4
#define USBD_UVC_EVENT_SETUP            5
#define USBD_UVC_EVENT_DATA             6
#define USBD_UVC_EVENT_LAST             7

#define USBD_UVC_CMD_THREAD_PRIORITY    2

#define USBD_UVC_NUM_REQUESTS           2
#define USBD_UVC_MAX_REQUEST_SIZE       64
#define USBD_UVC_MAX_EVENTS             4

/* AmebaPro3 ISP tuning tool: when set to 1 the AP-side bridge in
 * sw/video_sw/video_api_ap/isp_tuning_ap.c is built and the UVC extension unit
 * carries the tuning protocol. Enabling it also needs USBD_TUNING_W/H to match
 * the tuning stream (2688x1520) and x_data to be exported from usbd_uvc.c.
 * The switch is owned by the USB IP team; keep it 0 here. */
#define USBD_TUNING_MODE                0
#if USBD_TUNING_MODE
#define USBD_TUNING_W                   (USBD_UVC_FRAME_WIDTH*2)
#define USBD_TUNING_H                   (USBD_UVC_FRAME_HEIGHT*3/2)
#else
#define USBD_TUNING_W                   USBD_UVC_FRAME_WIDTH
#define USBD_TUNING_H                   USBD_UVC_FRAME_HEIGHT
#endif

#define USBD_UVC_WEBCAM_VENDOR_ID       USB_VID
#define USBD_UVC_WEBCAM_PRODUCT_ID      USB_PID
#define USBD_UVC_WEBCAM_DEV_BCD      0x0010

#define USBD_UVC_MFG_HS_STR          "USB UVC CLASS"
#define USBD_UVC_MFG_FS_STR          "USB UVC CLASS"

#define USBD_UVC_MAKE_SUBCMD(data,dir,subcmd) ((u8)(data)<<7|(u8)(dir)<<6|subcmd)

#define USBD_UVC_STR_CONTROL_IDX     0
#define USBD_UVC_STR_STREAMING_IDX   1

#define USBD_UVC_INTF_VIDEO_CONTROL     0
#define USBD_UVC_INTF_VIDEO_STREAMING   1

#define USBD_UVC_STATUS_MAX_PACKET_SIZE 64	/* 16 bytes status */

/* Platform-specific ISOC IN endpoint address and payload buffer size */
#if defined(CONFIG_AMEBAGREEN2)
#define USBD_UVC_ISO_IN_EP                   0x82U      /* EP2 IN */
#define USBD_UVC_IN_BUF_SIZE                 3072U
#elif defined(CONFIG_AMEBAPRO3)
#define USBD_UVC_ISO_IN_EP                   0x83U      /* EP3 IN */
#define USBD_UVC_IN_BUF_SIZE                 3072U      /* HS high-bandwidth: 3 x 1024 per microframe */
#else
#define USBD_UVC_ISO_IN_EP                   0x83U
#define USBD_UVC_IN_BUF_SIZE                 1024U
#endif

#define USBD_UVC_IN_SLOT_CNT                 10U        /* Payload ring depth; absorbs microframe-level jitter between producer task and ISR consumer */
/* UVC payload header (UVC 1.5 2.4.3.3): the 2-byte BFH first, then the optional fields
   in the order the spec fixes (PTS before SCR). Each optional field is announced by its
   bit in bmHeaderInfo and bHeaderLength says how far the header extends, so the host
   needs no descriptor change and any of these values works on the wire:
     2  = BFH only
     6  = BFH + PTS (4)
     8  = BFH + SCR (6: STC + SOF)
     12 = BFH + PTS (4) + SCR (6)
   The encoder and the per-payload capacity reserved in the ring node both derive from
   this macro, so the bytes written always match the room reserved for them. */
#define USBD_UVC_PAYLOAD_HEADER_LEN          12U
#if (USBD_UVC_PAYLOAD_HEADER_LEN != 2U) && (USBD_UVC_PAYLOAD_HEADER_LEN != 6U) && \
	(USBD_UVC_PAYLOAD_HEADER_LEN != 8U) && (USBD_UVC_PAYLOAD_HEADER_LEN != 12U)
#error "USBD_UVC_PAYLOAD_HEADER_LEN must be 2, 6, 8 or 12 (BFH + optional PTS/SCR)"
#endif
#define USBD_UVC_PAYLOAD_HAS_PTS             ((USBD_UVC_PAYLOAD_HEADER_LEN == 6U) || (USBD_UVC_PAYLOAD_HEADER_LEN == 12U))
#define USBD_UVC_PAYLOAD_HAS_SCR             ((USBD_UVC_PAYLOAD_HEADER_LEN == 8U) || (USBD_UVC_PAYLOAD_HEADER_LEN == 12U))
#define USBD_UVC_STALL_SOF_MAX               2U         /* SOF watchdog: >= this many SOFs while armed => check EPENA; drop the payload only if the core released it */
#define USBD_UVC_DUMP_INTERVAL_MS            2000U      /* Stats dump thread period in milliseconds */

/* ISOC IN endpoint configuration */
#define USBD_UVC_ISOC_EP_MPS                 1024U      /* Per-transaction MPS */
#define USBD_UVC_ISOC_EP_BINTERVAL           1U         /* bInterval for ISOC IN EP */
/* Transactions per microframe the endpoint descriptor must declare.
   Round UP: the payload occupies ceil(IN_BUF_SIZE / MPS) transactions, and the host
   only issues that many IN tokens per microframe. Truncating division here (the
   previous form) under-declares whenever IN_BUF_SIZE is not an exact multiple of MPS
   (e.g. 1100 -> declares 1 token while usbd_hal_ep_start_xfer() programs
   PKTCNT/MC = 2): the trailing transaction never gets a token, DIEPCTL.EPENA is never
   cleared, no XFRC arrives, and the SOF watchdog drops every payload. It also
   unsigned-underflows for IN_BUF_SIZE < MPS, corrupting wMaxPacketSize outright.
   USB 2.0 5.9.2 caps HS high-bandwidth at 3 transactions/microframe, so any
   IN_BUF_SIZE above 3 * MPS is not representable in wMaxPacketSize bits[12:11]. */
/* TRANS = transaction: transactions per microframe needed to carry USBD_UVC_IN_BUF_SIZE */
#define USBD_UVC_ISOC_EP_TRANS_CNT           (((USBD_UVC_IN_BUF_SIZE) + (USBD_UVC_ISOC_EP_MPS) - 1U) / (USBD_UVC_ISOC_EP_MPS))
/* USB HS ISOC wMaxPacketSize: bits[12:11] = extra transactions, bits[10:0] = MPS */
#define USBD_UVC_ISOC_EP_MPKT                ((((USBD_UVC_ISOC_EP_TRANS_CNT) - 1U) << 11U) | USBD_UVC_ISOC_EP_MPS)

/* UVC streaming control defaults */
#define USBD_UVC_PROBE_BMHINT                0x0003U    /* bmHint: keep frame interval and key frame rate constant */
#define USBD_UVC_YUY2_BPP                    2U         /* YUY2 bytes per pixel */
#define USBD_UVC_NV12_SIZE_NUM               3U         /* NV12 frame size: (W * H * 3) / 2 */
#define USBD_UVC_NV12_SIZE_DEN               2U
#define USBD_UVC_FRAME_INTERVAL_UNIT         10000000U  /* UVC frame interval base: 100 ns units per second */
#define USBD_UVC_GET_LEN_RESP_SIZE           2U         /* GET_LEN response length (wLength field, 2 bytes) */
#define USBD_UVC_GET_INFO_CAPS               0x03U      /* GET_INFO response: GET and SET supported */
#define USBD_UVC_FRAME_INTERVAL_CNT          4U         /* Number of frame intervals in usbd_uvc_frame_info_t.intervals[] */
#define USBD_UVC_BMREQTYPE_DIR_IN            0x80U      /* bmRequestType direction bit: device-to-host */
#define USBD_UVC_CLOCK_FREQUENCY             48000000U  /* Source clock frequency in Hz (48 MHz) */
/* Bounded key-frame gate: at 30 fps this is 3 s, i.e. three GOPs for the default
   GOP of 30. If no key frame shows up in that window the gate opens anyway so a
   stream whose encoder cannot emit one is not silenced forever. */
#define USBD_UVC_KEYFRAME_GATE_FRAMES        90U

/* Periodic stats dump thread. Set to 1 to enable; keeps the dump task and its
	struct fields out of production builds entirely. */
#define USBD_UVC_DEBUG                           0

/* Vendor Extension Unit (XU): disabled by default. The XU descriptor is only
	legal if the firmware actually backs every control it declares (bNumControls /
	bmControls) with GET/SET handlers; otherwise a strict host (e.g. Windows) fails
	enumeration. Enable only together with a real XU control implementation. */
#if defined(CONFIG_AMEBAGREEN2)
#define USBD_UVC_USE_EXTENSION_UNIT              0
#else
#define USBD_UVC_USE_EXTENSION_UNIT              1
#endif
#if USBD_UVC_USE_EXTENSION_UNIT
#define USBD_UVC_XU_DESC_LEN                     28U    /* bLength of the XU descriptor */
#define USBD_UVC_OT_SOURCE_ID                    0x03U  /* Output Terminal sourced from XU (unit id 3) */
#else
#define USBD_UVC_XU_DESC_LEN                     0U
#define USBD_UVC_OT_SOURCE_ID                    0x02U  /* Output Terminal sourced from PU (unit id 2) */
#endif

/* Removed VC status-interrupt endpoint (DK-22): EP1 IN 0x81 was declared in the
   descriptor but never opened by usbd_uvc_set_config()/clear_config() — a dead,
   unusable endpoint that could also collide with another composite function's own
   EP1 IN. Both the standard ENDPOINT (7B) and its CS_ENDPOINT (5B) descriptor were
   removed; every wTotalLength that counted them must subtract this. */
#define USBD_UVC_VC_INTR_EP_DESC_LEN              12U

/** @} End of Device_UVC_Constants group */
/** @} End of USB_Device_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Device_Types USB Device Types
 *  @{
 */
/** @defgroup Device_UVC_Types Device UVC Types
 *  @brief Endpoint configuration, streaming control and device context types of the UVC class.
 *  @{
 */

/**
	* @brief UVC user callback structure.
	*/
typedef struct {
	/**
		* @brief Called when the host selects a streaming alternate setting with new parameters.
		* @note  Runs in ISR context: must not block, allocate or take a semaphore.
		* @param[in] fmt: Active UVC format.
		*/
	void (*format_changed)(usbd_uvc_format_t *fmt);
} usbd_uvc_cb_t;

/**
	* @brief UVC frame information structure.
	* @details
	* Describes a single video frame size and its supported frame intervals.
	*/
typedef struct {
	u32 width;
	u32 height;
	u32 intervals[4];
} usbd_uvc_frame_info_t;

/**
	* @brief UVC video format information.
	* @details
	* Defines a video format and its supported frame resolutions.
	*/
typedef struct {
	u32 fcc;
	usbd_uvc_frame_info_t *frames;
} usbd_uvc_format_info_t;

/**
	* @brief UVC class configuration structure.
	* @details Used to configure endpoint addresses and advertised formats at runtime.
	*/
typedef struct {
	u32 iso_in_xfer_size;  /**< ISOC IN transfer buffer size (0 = use default). */
	const usbd_uvc_format_info_t *formats; /**< Formats to advertise in bFormatIndex order, each fcc once, frames ended by
	                                            width 0, intervals ended by 0; NULL = all formats of usbd_uvc_desc. */
	u32 nformats;      /**< Number of entries in formats, 1 to uvcd_nformats. */
	u8 iso_in_addr;    /**< ISOC IN endpoint address for video streaming */
} usbd_uvc_config_t;

/**
	* @brief UVC vendor-specific command structure.
	* @details
	* Used for vendor-defined control or data transfer commands over USB.
	*/
typedef struct {
	u8 cmd;
	u8 subcmd;
	u16 address;
	u16 length;
	u16 reserved;
	u8 buffer[8];
} __PACKED usbd_uvc_vendorcmd_t;

/**
	* @brief UVC Processing Unit control data.
	* @details
	* Stores control values returned by standard UVC GET requests
	* (e.g. brightness, contrast, saturation).
	*/
typedef struct {
	int cur;/* 0X81 */
	int min;/* 0X82 */
	int max;/* 0X83 */
	int res;/* 0X84 */
	int len;/* 0X85 */
	int info;/* 0X86 */
	int def;/* 0X87 */
} usbd_uvc_process_unit_t;

/**
	* @brief ISP USB device command data structure.
	* @details
	* Used for communication between USB and ISP firmware logic.
	*/
typedef struct {
	u32 offset;     /* to recode the index for read and write */
	u16 cmdcode;
	u16 param;
	u16 addr;
	u8 buf[0x40];   /* The maximum buffer size, 64B */
	u8 index;
	u8 length;
} usbd_uvc_isp_usbd_cmd_data_t;

/**
	* @brief UVC request payload data.
	* @details
	* Used to store data associated with a UVC control request.
	*/
typedef struct {
	u8 data[64];    /* 64B payload — largest member */
	int length;
} usbd_uvc_request_data_t;

/**
	* @brief USB UVC video buffer structure.
	* @details
	* Represents a single video buffer used for streaming.
	*/
typedef struct {
	const u8 *mem;
	u32 bytesused;
	void *exbuf;
	int index;
	struct list_head buffer_list;
} usbd_uvc_buffer_t;

/**
	* @brief UVC request data container.
	* @details
	* Wraps USB setup requests and UVC-specific request payloads.
	*/
typedef struct {
	u32 type;
	union {
		usb_setup_req_t req;
		usbd_uvc_request_data_t uvc_data;
		u8 buf[64];
	};
	struct list_head list;
} usbd_uvc_req_data_t;

/**
	* @brief UVC video streaming context.
	* @details
	* Holds all runtime information related to UVC video streaming,
	* including format, buffers, payload handling, and synchronization.
	*/
typedef struct {
	/* Active format */
	int stream_index;
	u32 fcc;
	u32 width;
	u32 height;
	u32 imagesize;
	u32 frm_type;
	u8 format;
	u8 bpp;
	u8 fid;
	u8 end_flag;

	/* Payload and timing */
	u32 req_size;
	u32 payload_size;
	u32 max_payload_size;
	u32 buf_used;
	u32 cur_pts;                     /**< PTS (48MHz units) captured at frame start; constant for the whole frame. */
	__IO u16 sof_count;              /**< Software SOF counter (11-bit) maintained in .sof; used as SCR SOF token. */
	__IO u8 armed;                 /**< 1 = an ISOC IN xfer is in flight (set/cleared only in ISR). */
	__IO u8 stall_sof;               /**< SOF count since arm (or last watchdog check); SOF watchdog. */
	u8 wait_keyframe;                /**< 1 = streaming just started; drop payloads until a key frame. */
	u8 keyframe_gate_left;           /**< Frames the key-frame gate may still drop before giving up. */

	/* ISOC IN payload ring (producer: get_frame task, consumer: ISR).
		Each node holds one microframe payload (USBD_UVC_PAYLOAD_HEADER_LEN + data = USBD_UVC_IN_BUF_SIZE). */
	usb_ring_buf_t in_rb;            /**< Payload ring; TX DMA reads node->buf in place (zero-copy). */
	usb_os_sema_t in_rb_space_sema;  /**< Given by ISR when a node is consumed; producer waits on it when ring is full. */

	/* Frame queues */
	usb_os_lock_t input_lock;
	struct list_head input_queue;    /* 8B */
	usb_os_lock_t output_lock;
	struct list_head output_queue;   /* 8B */
	usb_os_sema_t output_queue_sema;
	usb_os_sema_t output_frame_sema;
	usbd_uvc_buffer_t uvc_buffer;

	/* Diagnostics counters — updated in ISR; read only by the dump thread */
	__IO u32 tx_payloads;  /**< Total microframe payloads transmitted (XFRC). */
	__IO u32 tx_frames;    /**< Total UVC frames fully queued into ring by producer. */
	__IO u32 incomp_cnt;   /**< Payloads dropped by the SOF watchdog after the core released the EP. */
	__IO u32 underrun_cnt; /**< Ring underrun: try_arm found empty ring. */
} usbd_uvc_video_t;

/**
	* @brief UVC device context structure.
	* @details
	* Represents the complete UVC device state, including control,
	* streaming, USB endpoints, and synchronization primitives.
	*/
typedef struct {
	usb_dev_t *dev;
	const usbd_uvc_cb_t *cb;
	const usbd_uvc_config_t *ep_cfg;
	usbd_uvc_format_t *uvc_format_ptr;

	/* Lifecycle and interface state */
	u8 running;
	u8 init_done;        /* 0: not initialized, 1: fully initialized */
	u8 res_created;      /* 1 once locks/semas below are created; set before init_done, guards their teardown */
	u8 frame_task_alive; /* 1 while usbd_uvc_get_frame_handler runs; deinit joins on it */
	u8 frame_done;
	u8 config;
	u8 ctrl_req_pending;    /**< 1 if ctrl_req is waiting for its EP0 OUT data stage. */
	u8 from_composite;      /**< Flag indicating if part of a composite device. */
	u8 itf_base;             /**< First interface number of this class; 0 in standalone mode unless
	                             the composite framework rebases it via set_itf_base(). */

	/* Video streaming */
	usbd_uvc_video_t video;
	usbd_ep_t ep_isoc_in;

	/* Class control request */
	int control;               /* control selector */
	int command_itf;     /* 0x00 = control, 0x01 = streaming */
	int command_entity;        /* 0x02 = process unit, 0x03 = extension unit */
	u32 event_setup_out : 1;
	u16 event_length;
	u16 itf_num;
	u8 ctrl_req;
	u8 ctrl_data_len;
	u8 uvc_cmd_blocked;
	usbd_uvc_req_data_t req_data;
	u8 result[64];             /* 64B response buffer */

	/* Streaming negotiation */
	usbd_uvc_streaming_control_t probe;
	usbd_uvc_streaming_control_t commit;

	/* Command thread and locks */
	usb_os_sema_t uvc_cmd_wakeup_sema;
	usb_os_lock_t bod_mutex;
	struct list_head bod_list; /* 8B: two list pointers */
	usb_os_lock_t lock;

#if USBD_UVC_DEBUG
	rtos_task_t dump_task;
	u8 dump_task_exit;
	u8 dump_task_alive;
#endif
} usbd_uvc_dev_t;

/** @} End of Device_UVC_Types group */
/** @} End of USB_Device_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/** @addtogroup USB_Device_Variables USB Device Variables
 *  @{
 */
/** @defgroup Device_UVC_Variables Device UVC Variables
 *  @brief Negotiated streaming controls and descriptor tables of the UVC class.
 *  @{
 */

/** @brief Probe control, holding the parameters currently being negotiated. */
extern usbd_uvc_streaming_control_t usbd_uvc_probe;
/** @brief Commit control, holding the parameters the host committed to. */
extern usbd_uvc_streaming_control_t usbd_uvc_commit;
/** @brief Table of supported formats and their frame descriptors. */
extern usbd_uvc_format_info_t uvcd_formats[];
/** @brief Number of entries in @ref uvcd_formats. */
extern const u32 uvcd_nformats;
/** @brief Assembled configuration descriptor block of the UVC class. */
extern u8 usbd_uvc_desc[];
/** @brief Length in bytes of @ref usbd_uvc_desc. */
extern int usbd_uvc_desc_size;

/** @} End of Device_UVC_Variables group */
/** @} End of USB_Device_Variables group */

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Device_Functions USB Device Functions
 *  @{
 */
/** @defgroup Device_UVC_Functions Device UVC Functions
 *  @brief Lifecycle, frame queue and state query of the UVC class.
 *  @{
 */

/**
	* @brief  Return a pointer to the internal UVC device context.
	* @retval Pointer to the singleton usbd_uvc_dev_t; never NULL after usbd_uvc_init().
	* @note   Caller must not free the returned pointer.
	*/
usbd_uvc_dev_t *get_private_usbd_uvcd(void);

/**
	* @brief  Return a completed video buffer to the output (free) queue.
	* @param[in]  payload  Buffer to return; must have been obtained from usbd_uvc_dequeue_frame().
	*/
void usbd_uvc_release_frame(usbd_uvc_buffer_t *payload);

/**
	* @brief  Submit a filled video buffer to the input (ready-to-send) queue.
	* @param[in]  payload  Buffer containing a complete video frame; mem and bytesused must be set.
	*/
void usbd_uvc_queue_frame(usbd_uvc_buffer_t *payload);

/**
	* @brief  Dequeue one buffer from the output (free) queue.
	* @retval Pointer to a free usbd_uvc_buffer_t, or NULL if the queue is empty.
	*/
usbd_uvc_buffer_t *usbd_uvc_dequeue_frame(void);

/**
	* @brief  Block until the current video frame has been fully queued into the ring.
	* @note   Must not be called from ISR context.
	*/
void usbd_uvc_wait_frame_done(void);

/**
	* @brief  Query whether UVC streaming is currently active.
	* @retval true if streaming is running, false otherwise.
	*/
bool usbd_uvc_is_streaming(void);

/**
	* @brief  Initialize the UVC device class (standalone) and start its worker tasks.
	* @param[in]  cb   User callbacks, NULL if none.
	* @param[in]  cfg  Class configuration.
	* @retval RTK_SUCCESS on success, negative error code on failure.
	*/
int usbd_uvc_init(const usbd_uvc_cb_t *cb, const usbd_uvc_config_t *cfg);

#ifdef CONFIG_USBD_COMPOSITE
/**
	* @brief  Initialize UVC as part of a composite device, where driver registration
	*         is handled by the composite framework.
	* @param[in]  cb   User callbacks, NULL if none.
	* @param[in]  cfg  Class configuration assigned by the top-level application.
	* @retval RTK_SUCCESS on success, negative error code on failure.
	*/
int usbd_composite_uvc_init(const usbd_uvc_cb_t *cb, const usbd_uvc_config_t *cfg);
#endif

/**
	* @brief  Tear down the UVC device class: stop tasks, delete OS objects, free ring.
	* @note  Composite mode: call it after @ref usbd_composite_deinit. Before that the class is
	*        still reachable from the USB ISR, so the call returns at once and releases nothing.
	*/
void usbd_uvc_deinit(void);

/**
	* @brief  Return a pointer to the active UVC format descriptor.
	* @retval Pointer to the internal usbd_uvc_format_t; valid after usbd_uvc_init().
	* @note   Do not free the returned pointer.
	*/
usbd_uvc_format_t *usbd_uvc_get_format(void);

/** @} End of Device_UVC_Functions group */
/** @} End of USB_Device_Functions group */

/** @} End of USB_Device_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBD_UVC_H */
