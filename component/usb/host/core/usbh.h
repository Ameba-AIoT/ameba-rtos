/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_H
#define USBH_H

/* Includes ------------------------------------------------------------------*/

#include "usb_os.h"
#include "usb_ch9.h"
#include "usb_def.h"
#include "usb_diag.h"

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
/** @addtogroup Host_Core_Constants Host Core Constants
 * @{
 */

/* This define is used to trace transfer performance */
#define USBH_TP_TRACE_DEBUG                 0U

#define USBH_TEARDOWN_WAIT_FIRST_LOG_MS     1000U  /**< A teardown wait that has no upper bound logs an ERROR once it has waited this long */
#define USBH_TEARDOWN_WAIT_LOG_MS           5000U  /**< ... and repeats it at this period from then on */
#define USBH_DESC_SUBTYPE_ANY               0xFFU  /**< @ref usbh_desc_find() subtype matching any descriptor of the type */

/* USB Host interrupt enable flag*/
#define USBH_SOF_INTR                       (BIT0) /**< Start of (micro)Frame GINTSTS.Sof, schedules the INTR and ISOC transfers */

/**
 * @brief USBH_DEV_ID_MATCH_XX used in @ref usbh_dev_id_t to specify which fields to match when searching for a device or interface.
 * @{
 */
#define USBH_DEV_ID_MATCH_VID               (BIT0)
#define USBH_DEV_ID_MATCH_PID               (BIT1)
#define USBH_DEV_ID_MATCH_DEV_CLASS         (BIT2)
#define USBH_DEV_ID_MATCH_DEV_SUBCLASS      (BIT3)
#define USBH_DEV_ID_MATCH_DEV_PROTOCOL      (BIT4)
#define USBH_DEV_ID_MATCH_ITF_CLASS         (BIT5)
#define USBH_DEV_ID_MATCH_ITF_SUBCLASS      (BIT6)
#define USBH_DEV_ID_MATCH_ITF_PROTOCOL      (BIT7)
#define USBH_DEV_ID_MATCH_DEV               (USBH_DEV_ID_MATCH_VID | USBH_DEV_ID_MATCH_PID)
#define USBH_DEV_ID_MATCH_DEV_INFO          (USBH_DEV_ID_MATCH_DEV_CLASS | USBH_DEV_ID_MATCH_DEV_SUBCLASS | USBH_DEV_ID_MATCH_DEV_PROTOCOL)
#define USBH_DEV_ID_MATCH_ITF_INFO          (USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS | USBH_DEV_ID_MATCH_ITF_PROTOCOL)
/** @} */

/* usbh_xfer_t flags */
#define USBH_XFER_ZLP                       (BIT0) /**< End a BULK OUT of N*MPS bytes with a ZLP, Ref USB 2.0 5.8.3; a class protocol such as BOT forbids it */
#define USBH_XFER_CB_IN_ISR                 (BIT1) /**< Call complete in the channel ISR, mandatory for ISOC and refused for BULK/INTR */

/** @} End of Host_Core_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 * @{
 */
/** @addtogroup Host_Core_Types Host Core Types
 * @{
 */

/**
 * @brief Defines the transfer states for an endpoint's pipe.
 */
typedef enum {
	USBH_PIPE_XFER_IDLE = 0U,       /**< The endpoint is idle and ready for a new transfer. */
	USBH_PIPE_XFER_WAIT_SOF,        /**< For periodic transfers, waiting for the (micro)frame it is due in. */
	USBH_PIPE_XFER_START,           /**< A new transfer is starting. */
	USBH_PIPE_XFER_BUSY,            /**< The endpoint is currently busy with a transfer. */
	USBH_PIPE_XFER_ERROR,           /**< An error occurred during the last transfer. */
	USBH_PIPE_XFER_STATE_MAX,       /**< Sentinel value for state validation. */
} usbh_pipe_xfer_state_t;

/**
 * @brief Defines the connection states of the USB host.
 */
typedef enum {
	USBH_STATE_IDLE = 0U,         /**< The host is idle. */
	USBH_STATE_DETACHED,          /**< A device has been detached. */
	USBH_STATE_ATTACH,            /**< A device has been attached and is being enumerated. */
	USBH_STATE_SETUP,             /**< The device is in the setup/configured phase. */
	USBH_STATE_MAX,               /**< Sentinel value for state validation. */
} usbh_state_t;

/**
 * @brief Defines the states of a USB Request Block (URB).
 */
typedef enum {
	USBH_URB_IDLE = 0U,           /**< The URB is idle, no transfer is active. */
	USBH_URB_DONE,                /**< The URB has completed successfully. */
	USBH_URB_BUSY,                /**< The URB is currently being processed. */
	USBH_URB_ERROR,               /**< The URB completed with an error. */
	USBH_URB_STALL                /**< The URB resulted in a STALL condition. */
} usbh_urb_state_t;

/**
 * @brief Defines the application events passed to the event callback of @ref usbh_cb_t.
 *
 * @note An *application event* (@ref usbh_event_t, `USBH_EVENT_*`) is a
 *       notification code passed synchronously to the application's
 *       @ref usbh_cb_t event() callback and is never queued.
 *       It is unrelated to the driver messages of the HCD queue (`USBH_DRV_MSG_*`),
 *       which are private to the core.
 */
typedef enum {
	USBH_EVENT_SELECT_CONFIG = 0U,/**< Event requesting the application to select the configuration. */
	USBH_EVENT_CONNECTED,           /**< Event indicating a device has been successfully connected and configured. */
	USBH_EVENT_DISCONNECTED,        /**< Event indicating a device has been disconnected. */
	USBH_EVENT_WAKEUP,              /**< Event indicating the host has been woken from suspend by a device-initiated remote wakeup. */
	USBH_EVENT_PROBE_FAIL,          /**< Event indicating that device probing failed due to mismatched device properties. */
	USBH_EVENT_ATTACH_FAIL,         /**< Event indicating device attachment failed. */
	USBH_EVENT_ERROR,               /**< Event indicating the core gave the attached device up: enumeration aborted, a
	                                 usbh_dev_reset() / usbh_dev_power_cycle() request refused, or a VBUS power cycle failed
	                                 or the device did not come back from it. The device is left alone until replugged.
	                                 A failed control request is reported only to its requester, by return value. */
	USBH_EVENT_RESET,               /**< Event indicating a class-requested reset of the attached device is starting.
	                                 Reported before the class detach callbacks it causes, which are therefore not
	                                 an unplug; the device is then enumerated again and the classes re-attach.
	                                 No USBH_EVENT_DISCONNECTED / USBH_EVENT_CONNECTED pair is reported for it. */
	USBH_EVENT_POWER_CYCLE,         /**< Event indicating a VBUS power cycle of the attached device is starting, see
	                                 @ref usbh_dev_power_cycle(). Reported before the class detach callbacks it causes; the
	                                 device then drops off the bus, is powered again and enumerated from scratch.
	                                 No USBH_EVENT_DISCONNECTED / USBH_EVENT_CONNECTED pair is reported for it. */
} usbh_event_t;

/**
 * @brief  Defines the source for the USB host tick counter.
 */
typedef enum {
	USBH_SW_TICK = 0U,            /**< Use a software-based timer (e.g., system timestamp) as the tick source.
	                                 It does not require responding to additional interrupts, resulting in lower CPU usage.
	                                 However, there may be deviations from SOF counting. Suitable for applications with low CPU
	                                 usage requirements or when timing accuracy does not need to match SOF counting precision.*/
	USBH_SOF_TICK,                /**< Use the SOF (Start-of-Frame) interrupt as the tick source. Since it needs to periodically respond to SOF interrupts,
	                                 CPU usage is higher, but timing accuracy matches SOF counting precision. */
	USBH_TICK_SRC_MAX,            /**< Error state for tick source. */
} usbh_tick_source_t;

/* Forward declarations to resolve circular dependencies. */
struct _usbh_itf_t;
struct _usb_host_t;

/**
 * @brief Generic USB descriptor header.
 * @details All standard USB descriptors start with these two fields.
 */
typedef struct {
	u8 bLength;                   /**< Size of this descriptor in bytes. */
	u8 bDescriptorType;           /**< Descriptor type. */
} __PACKED usbh_desc_header_t;

/**
 * @brief USB standard device descriptor structure.
 */
typedef struct {
	u8 bLength;                   /**< Size of this descriptor in bytes. */
	u8 bDescriptorType;           /**< DEVICE Descriptor Type. */
	u16 bcdUSB;                   /**< USB specification version number (e.g., 0x0200 for USB 2.0). */
	u8 bDeviceClass;              /**< Class code (assigned by the USB-IF). */
	u8 bDeviceSubClass;           /**< Subclass code (assigned by the USB-IF). */
	u8 bDeviceProtocol;           /**< Protocol code (assigned by the USB-IF).
                                     If 0, each interface specifies its own class code.
                                     If 0xFF, the class code is vendor specified.
                                     Otherwise, this field is a valid class code. */
	u8 bMaxPacketSize;            /**< Maximum packet size for endpoint zero (only 8, 16, 32, or 64 are valid). */
	u16 idVendor;                 /**< Vendor ID (assigned by the USB-IF). */
	u16 idProduct;                /**< Product ID (assigned by the manufacturer). */
	u16 bcdDevice;                /**< Device release number in BCD format. */
	u8 iManufacturer;             /**< Index of string descriptor describing manufacturer. */
	u8 iProduct;                  /**< Index of string descriptor describing product. */
	u8 iSerialNumber;             /**< Index of string descriptor for the serial number. */
	u8 bNumConfigurations;        /**< Number of possible configurations. */
} __PACKED usbh_dev_desc_t;

/**
 * @brief USB standard endpoint descriptor structure.
 */
typedef struct {
	u8 bLength;                   /**< Size of this descriptor in bytes. */
	u8 bDescriptorType;           /**< ENDPOINT Descriptor Type. */
	u8 bEndpointAddress;          /**< The address of the endpoint on the USB device. */
	u8 bmAttributes;              /**< Endpoint attributes (transfer type, etc.). */
	u16 wMaxPacketSize;           /**< Maximum packet size this endpoint is capable of sending or receiving. */
	u8 bInterval;                 /**< Interval for polling endpoint for data transfers. */
} __PACKED usbh_ep_desc_t;

/**
 * @brief USB standard interface descriptor structure.
 */
typedef struct {
	u8 bLength;                    /**< Size of this descriptor in bytes. */
	u8 bDescriptorType;            /**< INTERFACE Descriptor Type. */
	u8 bInterfaceNumber;           /**< Number of this interface. */
	u8 bAlternateSetting;          /**< Value used to select this alternate setting. */
	u8 bNumEndpoints;              /**< Number of endpoints used by this interface (excluding endpoint zero). */
	u8 bInterfaceClass;            /**< Class code (assigned by the USB-IF). */
	u8 bInterfaceSubClass;         /**< Subclass code (assigned by the USB-IF). */
	u8 bInterfaceProtocol;         /**< Protocol code (assigned by the USB-IF). */
	u8 iInterface;                 /**< Index of string descriptor describing this interface. */
	usbh_ep_desc_t *ep_desc_array; /**< Endpoint descriptors */
} __PACKED usbh_itf_desc_t;

/**
 * @brief Holds all parsed information for one unique bInterfaceNumber.
 *
 * @details The USB framework organises interfaces along two axes:
 *
 *   1. Same bInterfaceNumber, different bAlternateSetting
 *      -> stored inside this node as itf_desc_array[0..alt_setting_cnt-1].
 *      Example: CDC-ACM data interface has alt=0 (no endpoints, default) and alt=1 (BULK IN + BULK OUT, active).
 *
 *   2. Different bInterfaceNumber, same class/subclass/protocol
 *      -> chained via the `next` pointer.
 *      Example: a composite device with 3 CDC-ACM produces three separate nodes (one per ACM ctrl interface) linked as:
 *        [itf1/ACM#1] -> [itf2/ACM#2] -> [itf3/ACM#3] -> NULL
 *
 *   usbh_desc_find_itf() returns the head of the matching chain.
 *   The caller walks ->next to reach every interface of the same class.
 */
typedef struct _usbh_itf_t {
	struct _usbh_itf_t *next;   /**< Next node with a different bInterfaceNumber
	                                      but identical class/subclass/protocol;
	                                      NULL if this is the last in the chain. */
	usbh_itf_desc_t *itf_desc_array; /**< Array of alt-setting descriptors for this
	                                      interface number, indexed [0..alt_setting_cnt-1]
	                                      by bAlternateSetting order. */
	u8 *raw_data;                    /**< Start of the raw descriptor bytes for this interface;
	                                      used by class drivers to parse class-specific (CS)
	                                      descriptors that the generic framework does not decode. */
	u16 raw_data_len;                /**< Byte length of the raw_data region
	                                      (covers all alt settings and their
	                                      CS/endpoint descriptors). */
	u8 alt_setting_cnt;              /**< Number of alternate settings;
	                                      equals the length of itf_desc_array. */
} usbh_itf_t;

/**
 * @brief USB configuration descriptor.
 */
typedef struct {
	u8 bLength;                          /**< Size of this descriptor in bytes. */
	u8 bDescriptorType;                  /**< CONFIGURATION Descriptor Type. */
	u16 wTotalLength;                    /**< Total length of data returned for this configuration. */
	u8 bNumInterfaces;                   /**< The number of interfaces supported by this configuration. */
	u8 bConfigurationValue;              /**< Value to use as an argument to select this configuration. */
	u8 iConfiguration;                   /**< Index of string descriptor describing this configuration. */
	u8 bmAttributes;                     /**< Configuration characteristics (D7:Bus Powered, D6:Self Powered, D5:Remote Wakeup, D4..0 Reserved (0)). */
	u8 bMaxPower;                        /**< Maximum power consumption of the device from the bus in 2mA units. */
	usbh_itf_t *itf_data_array;     /**< Save all interfaces info in this struct, total count is defined by bNumInterfaces,
                                             each interface is identified by bInterfaceNumber: 0/1/2... */
} usbh_config_desc_t;

/**
 * @brief Union for a standard USB setup request packet.
 */
typedef union {
	u32 d32[2];                        /**< 64-bit access to the setup packet data. */
	usb_setup_req_t req;               /**< Access as a structured setup request. */
} usbh_setup_req_t;

/**
 * @brief USB host user configuration structure.
 */
typedef struct {
	u16 ext_intr_enable;              /**< Allows class drivers to enable optional interrupts,
	                                     (e.g., @ref USBH_SOF_INTR, needed by the INTR and ISOC transfers). */
#ifndef CONFIG_SUPPORT_USB_SHARED_DFIFO
	u16 rx_fifo_depth;                /**< RxFIFO depth in dwords (Dedicated FIFO only).
	                                     Min value 16 and max value restricted by SoC hardware. */
	u16 nptx_fifo_depth;              /**< Non-periodic TxFIFO depth in dwords (Dedicated FIFO only).
	                                     Min value 16 and max value restricted by SoC hardware. */
	u16 ptx_fifo_depth;               /**< Periodic TxFIFO depth in dwords (Dedicated FIFO only).
	                                     Min value 16 and max value restricted by SoC hardware. */
#endif
	u16 main_task_stack_size;         /**< USB main task stack size. */
	u16 diag_depth;                   /**< Diag ring buffer depth in entries; 0 uses @ref USB_DIAG_DEFAULT_DEPTH. Requires `diag_enable`. */
	u16 diag_poll_ms;                 /**< Diag task polling interval in ms; 0 uses @ref USB_DIAG_DEFAULT_POLL_MS. Requires `diag_enable`. */
	u8 main_task_priority;            /**< USB main task priority, the main task processes the USB host messages. */
	u8 isr_priority;                  /**< USB ISR priority. */
	u8 xfer_retry_max_cnt;            /**< Maximum number of retries for a failed transfer. */
	u8 class_num;                     /**< Maximum number of class drivers that can be registered. */
	u8 tick_source : 3;               /**< Tick source for getting the usb host tick of USB host core driver, see @ref usbh_tick_source_t.
	                                     Used to time transfers; periodic transfers are scheduled on the frame number instead.*/
	/**
	 * @brief USB speed mode. See @ref usb_speed_type_t.
	 * - `USB_SPEED_HIGH`: USB 2.0 High-Speed mode(for HS-capable SoCs).
	 * - `USB_SPEED_HIGH_IN_FULL`: USB 2.0 PHY operating in Full-Speed mode(for HS-capable SoCs with low bandwidth applications like UAC).
	 * - `USB_SPEED_FULL`: USB 1.1 Full-Speed mode(for FS-only SoCs).
	 */
	u8 speed : 2;
	/**
	 * @brief Process the whole USB ISR, class callbacks included, inside the USB critical section (0: Disable, 1: Enable).
	 * @details When enabled:
	 *   - The callbacks run with interrupts disabled, and with the USB spinlock held under SMP:
	 *     keep them short. Under SMP a USB API called on the other core spins with its
	 *     interrupts disabled until the ISR has left.
	 *   - A callback shall not take the critical section of another component, and no code
	 *     shall call a USB API while holding one. Under SMP either order against the ISR
	 *     on the other core deadlocks both cores.
	 * @note  Ignored and forced to 1 on an SMP build (RTOS_NUM_CORES > 1): the USB IRQ runs on
	 *        another core than the task, which is only excluded from the ISR register and
	 *        state updates if the ISR holds the USB lock as well. The rules above then always
	 *        apply to the ISOC completion callbacks.
	 */
	u8 isr_in_critical : 1;
	u8 hub_support : 1;                   /**< Support 1-level HUB (0: Disable, 1: Enable). */
	u8 diag_enable : 1;                   /**< Enable USB diag ring buffer and polling task (0: Disable, 1: Enable).
                                              When disabled, error diagnostic information is silently lost.
                                              Enable this to capture USB error events for debugging. */
} usbh_config_t;

/**
 * @brief Core private state of a pipe: the transfer it carries, set by @ref usbh_xfer_submit().
 * @note  Never read nor written by a class; see @ref usbh_pipe_is_idle().
 */
typedef struct {
	u8 *xfer_buf;                     /**< Buffer of the transfer in flight. */
	u32 xfer_len;                     /**< Length of the transfer in flight. */
	u32 xfer_buf_len;                 /**< Capacity of xfer_buf, 0 to skip the check. */
	u32 tick;                         /**< Host tick at the start of the transfer (based on SOF or timestamp). */
	__IO u8 xfer_state;               /**< Transfer state, @ref usbh_pipe_xfer_state_t. */
	u8 trx_zlp;                       /**< A ZLP follows, only for a BULK OUT transfer of N*mps. */
	u8 retry_cnt;                     /**< Retries of the transfer. */
} usbh_pipe_core_t;

/**
 * @brief USB pipe structure for managing data transfers to/from an endpoint.
 */
typedef struct {
	usbh_pipe_core_t core;            /**< Core private: the transfer the pipe carries. */
	u16 max_timeout_tick;             /**< Maximum wait timeout in ticks for this transfer, a tick being 125 us at HS and 1 ms at FS/LS; 0 for 100 ms.
	                                     For INTR the poll period of a NAKed transfer when longer than bInterval. */
	u16 ep_interval;                  /**< Endpoint polling interval in ticks. */

	/* Endpoint information get from the endpoint descriptor */
	u16 ep_mps;                       /**< Endpoint Maximum Packet Size in bytes.
	                                     - FS: max 64 (CTRL/BULK/INTR), max 1023 (ISOC)
	                                     - HS: max 64 (CTRL), max 512 (BULK), max 1024 (INTR/ISOC) */
	u8 ep_addr;                       /**< Endpoint address (including direction bit). */

	u8 pipe_num;                      /**< Host pipe/channel number assigned to this endpoint. */

	u8 ep_trans : 2;                  /**< trans = transaction: transactions per microframe (1-3, HS high-bandwidth ISOC/INTR), Ref USB 2.0 9.6.6. */
	u8 ep_type : 2;                   /**< Endpoint type, `USB_CH_EP_TYPE_XXX` (Control, Bulk, Interrupt, Isochronous). */
	u8 ep_is_in : 1;                  /**< Endpoint direction: 1 for IN, 0 for OUT. */
} usbh_pipe_t;

struct _usbh_xfer_t;

/**
 * @brief Completion callback of a @ref usbh_xfer_t.
 * @note  Called once per @ref usbh_xfer_submit(), when the transfer reached its final state. It may
 *        submit the xfer again, which is how a class keeps a pipe busy.
 *        - BULK/INTR: runs in the host task. It shall not block for long nor deinit the class.
 *        - ISOC (USBH_XFER_CB_IN_ISR): runs in the channel ISR, inside the USB critical section, as
 *          any ISR does: no blocking, allocation, logging or EP0 request,
 *          and on SMP it may run on another core than the class task.
 */
typedef void (*usbh_xfer_cb_t)(struct _usb_host_t *host, struct _usbh_xfer_t *xfer);

/**
 * @brief One data transfer on a BULK, INTR or ISOC pipe, driven by the core up to its completion.
 * @details The core submits it, resumes it after a NAK timeout or a ZLP, and calls complete once
 *          with the result. A pipe
 *          carries at most one xfer at a time; the xfer and buf shall stay valid until complete
 *          runs or the pipe is closed.
 *          An ISOC xfer is one service interval: up to ep_trans packets of a HS high-bandwidth
 *          endpoint in one microframe, one packet otherwise, Ref USB 2.0 5.6.3. The core issues it
 *          in the (micro)frame its schedule is due, bInterval after the previous one.
 */
typedef struct _usbh_xfer_t {
	/* Request, set by the submitter */
	usbh_pipe_t *pipe;                /**< Open BULK, INTR or ISOC pipe the transfer runs on. */
	u8 *buf;                          /**< Data buffer, DMA aligned. */
	u32 len;                          /**< Requested length in bytes. */
	u32 buf_len;                      /**< Capacity of buf, 0 to skip the check. An IN transfer reserves whole packets,
	                                     so a submit whose usb_get_dma_len(len, ep_mps) exceeds it is rejected. */
	u32 timeout_ms;                   /**< Time after which the transfer ends with -RTK_ERR_TIMEOUT, 0 for no limit.
	                                     A NAKed INTR IN is polled until then. Unused for ISOC, which is never retried. */
	usbh_xfer_cb_t complete;          /**< Completion callback, mandatory. */
	void *priv;                       /**< Owner context, untouched by the core. */

	/* Result, set by the core before complete is called */
	u32 actual_len;                   /**< [out] Bytes transferred, all packets of the service interval for ISOC. */
	int status;                       /**< [out] RTK_SUCCESS, -RTK_ERR_USB_STALL, -RTK_ERR_IO or -RTK_ERR_TIMEOUT. An ISOC
	                                     interval the device left empty is RTK_SUCCESS with actual_len 0. */

	/* Core private */
	u32 start_ms;                     /**< Core private: when the transfer was submitted. */

	/* Narrow members last, to keep the layout tight */
	u16 frame;                        /**< [out] INTR/ISOC: (micro)frame number of the token that ended the transfer, from
	                                     HFNUM, within one (micro)frame; 0 for BULK. */
	u8 flags;                         /**< USBH_XFER_XXX flags, set by the submitter. */
} usbh_xfer_t;

struct _usbh_ctrl_xfer_t;

/**
 * @brief Completion callback of a @ref usbh_ctrl_xfer_t.
 * @note  Called once per @ref usbh_ctrl_submit(), in the host task, when the request reached its final
 *        state. It may submit the next request. It shall not block for long nor deinit the class.
 *        Not called for a request of a class slot being released.
 */
typedef void (*usbh_ctrl_xfer_cb_t)(struct _usb_host_t *host, struct _usbh_ctrl_xfer_t *xfer);

/**
 * @brief One control transfer on EP0, queued by the core and run one at a time.
 * @details The core runs the requests of every class and of the enumeration in submission order, so EP0
 *          is never reported busy. The xfer and buf shall stay valid until complete runs.
 */
typedef struct _usbh_ctrl_xfer_t {
	/* Request, set by the submitter */
	usbh_setup_req_t setup;           /**< SETUP packet, copied by the core when the request starts. */
	u8 *buf;                          /**< Data stage buffer, DMA aligned, NULL when wLength is 0. A D2H request
	                                     reserves whole EP0 packets: usb_get_dma_len(wLength, USB_MAX_EP0_SIZE) bytes. */
	u32 timeout_ms;                   /**< Bound of the request from its SETUP, 0 for USBH_CTRL_XFER_TIMEOUT_MS.
	                                     The time spent queued is not counted. */
	usbh_ctrl_xfer_cb_t complete;     /**< Completion callback, mandatory. */
	void *priv;                       /**< Owner context, untouched by the core. */

	/* Result, set by the core before complete is called */
	u32 actual_len;                   /**< [out] Data stage bytes moved, at most wLength. */
	int status;                       /**< [out] RTK_SUCCESS, -RTK_ERR_USB_STALL, -RTK_ERR_IO or -RTK_ERR_TIMEOUT. */

	/* Core private */
	struct _usbh_ctrl_xfer_t *next;   /**< Core private: queue link. */
	u8 owner_slot;                    /**< Core private: class slot that submitted it, for the release of the slot. */
	__IO u8 state;                    /**< Core private: queued, running or done. */
} usbh_ctrl_xfer_t;

/**
 * @brief Structure for defining device/interface properties to match against.
 * @details This is used by class drivers to identify supported devices.
 */
typedef struct {
	/* Match Mask: Specifies which fields participate in matching (e.g., USBH_DEV_ID_MATCH_ITF_INFO) */
	u16 mMatchFlags;                       /**< Match mask. */

	/* Product-level matching: Specific Vendor and Product IDs */
	u16 idVendor;                          /**< Vendor ID. */
	u16 idProduct;                         /**< Product ID. */

	/* Device-level matching: Device Class/SubClass/Protocol */
	u8 bDeviceClass;                       /**< Device class. */
	u8 bDeviceSubClass;                    /**< Device subclass. */
	u8 bDeviceProtocol;                    /**< Device protocol. */

	/* Interface-level matching: Interface Class/SubClass/Protocol */
	u8 bInterfaceClass;                   /**< Interface class. */
	u8 bInterfaceSubClass;                /**< Interface subclass. */
	u8 bInterfaceProtocol;                /**< Interface protocol. */
} usbh_dev_id_t;

/**
 * @brief Structure defining the interface for a USB class driver.
 */
typedef struct {
	const usbh_dev_id_t *id_table;                        /**< A table of device IDs that this driver supports. */
	/**
	* @brief Called after `SET_CONFIGURATION` request when a supported device is attached.
	* @param[in] host: USB host.
	* @return 0 on success, non-zero on failure.
	*/
	int (*attach)(struct _usb_host_t *host);

	/**
	* @brief Called when a supported device is detached.
	* @param[in] host: USB host.
	*/
	void (*detach)(struct _usb_host_t *host);

	/**
	* @brief Called after attach to handle class-specific standard control requests.
	*
	* @details Called once by the host core from USBH_CLASS_REQUEST, in the host task. It runs
	*          the class initialisation as sequential code: its control requests go through
	*          @ref usbh_ctrl_xfer(), which runs EP0 in place in the host task. Classes are set up
	*          strictly in registration order, one setup() per pass of the host task.
	*
	*          RTK_SUCCESS: this class is fully set up. The core advances to the next class and,
	*            once all are done, enters CLASS_READY.
	*          Any other status: terminal failure. The core calls this class's detach(), drops it
	*            and continues with the remaining classes; if no class is left, the device is
	*            failed with @ref USBH_EVENT_ATTACH_FAIL. Return an error only for a request the
	*            class requires, e.g. one the device STALLed (USB 2.0 8.5.3.4). When a refused
	*            request is optional, fall back to a default and keep going instead.
	*
	* @note   It holds the host task for its whole length, each control request bounded by
	*         USBH_CTRL_XFER_TIMEOUT_MS: keep the sequence short, a transfer of a later class
	*         or a disconnect is served only once it has returned.
	* @param[in] host: USB host.
	* @return RTK_SUCCESS when setup is complete, another status to abandon this class.
	*/
	int (*setup)(struct _usb_host_t *host);
} usbh_class_driver_t;

/**
 * @brief Structure defining user-level callbacks.
 */
typedef struct {
	/**
	* @brief Callback to handle class-independent events in the application.
	* @details Pure notification: the core ignores any result, so the application cannot
	*          influence the host state machine from here.
	* @param[in] host: USB host.
	* @param[in] event: Application event, @ref usbh_event_t.
	*/
	void (*event)(struct _usb_host_t *host, u8 event);

	/**
	 * @brief Callback to validate a device when multiple devices are connected to a hub.
	 * @param[in] host: USB host.
	 * @param[in] cfg_max: bNumConfigurations.
	 * @note
	 *    The class can get all the config descriptor and check the interface class.
	 *	   if find the device, return RTK_SUCCESS, the enum process will use this device as the target device,
	 *	   else return !RTK_SUCCESS, the enum process will discard this device, and switch to check next hub port.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*validate)(struct _usb_host_t *host, u8 cfg_max);

	/**
	 * @brief Optional callback to switch the board VBUS supply of the root port, e.g. a GPIO driven load switch.
	 * @details Lets the core power cycle a device that no longer answers a port reset, see @ref usbh_dev_power_cycle().
	 *          Once registered the core owns VBUS: it is supplied by @ref usbh_start(), cut by @ref usbh_deinit(),
	 *          and switched off and on again by a power cycle. Leave NULL when VBUS is not switchable.
	 * @note  Called from the host task or from the caller of usbh_start()/usbh_deinit(), never from an ISR or
	 *        inside the USB critical section. Keep it short: the host task is blocked while it runs.
	 *        The discharge wait after cutting VBUS is done by the core, see USBH_VBUS_OFF_MS.
	 * @note  A hub on the root port loses power with every device behind it.
	 * @param[in] host: USB host.
	 * @param[in] on: 1 to supply VBUS, 0 to cut it.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*set_vbus)(struct _usb_host_t *host, u8 on);
} usbh_cb_t;

/**
 * @brief USB host.
 */
typedef struct _usb_host_t {
#if USBH_TP_TRACE_DEBUG
	/**
	 * @name ISR Time Tracing
	 * @{
	 * @details These fields are used for debugging time-sensitive transfers (like isochronous for audio applications)
	 *          by measuring the execution time of the interrupt handler.
	 *          Enabled by USBH_TP_TRACE_DEBUG.
	 * 	     - if the isr_process_time is relatively large, check whether the callback of the class has taken a long time.
	 * 	     - if the isr_enter_period is relatively large, check whether there is an operation to mask interrupts in the class.
	 */
	__IO u64 isr_enter_time;            /**< [Debug] Record the timestamp of interrupt handler entry. */
	__IO u64 isr_enter_period;          /**< [Debug] The interval between two consecutive interrupt processing. */
	__IO u64 isr_enter_period_max;      /**< [Debug] The maximum value of the interval between two consecutive interrupt processing. */
	__IO u64 isr_process_time;          /**< [Debug] Time consumption for a complete interrupt handler processing. */
	__IO u64 isr_process_time_max;      /**< [Debug] The maximum time recorded for a complete interrupt handler processing */
	/** @} */
#endif
	usbh_dev_desc_t *dev_desc;          /**< Pointer to the device's descriptor. */
	const usbh_cb_t *cb;           /**< Pointer to the user-provided callbacks. */
	void *hcd;                          /**< Pointer to the HCD handle. */

	u8 dev_addr;                        /**< The address of the attached device. */
	u8 dev_speed;                       /**< The speed of the attached device. */
	u8 connect_state;                   /**< The current connection state. See @ref usbh_state_t. */
} usb_host_t;

/** @} End of Host_Core_Types group */
/** @} End of USB_Host_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 * @{
 */
/** @addtogroup Host_Core_Functions_For_Applications Host Core Functions For Applications
 * @{
 */

/**
 * @brief Initialize USB host core driver with user configuration and callback.
 * @param[in] cfg: USB user configuration.
 * @param[in] cb: USB user callback.
 * @return 0 on success, non-zero on failure.
 */
int usbh_init(const usbh_config_t *cfg, const usbh_cb_t *cb);

/**
 * @brief Start USB host TRX: drive VBUS and enable global interrupts.
 * @details Must be invoked ONCE after usbh_init() and after every class
 *          driver you need has been registered via its *_init() (which
 *          internally calls usbh_class_register()). Enumeration for an
 *          already-plugged device begins the moment this returns, and
 *          Phase-1 driver match iterates over class_slot[].driver as it is
 *          at that instant - classes registered later can still bind on
 *          subsequent hot-plugs, but will miss the initial device.
 *          Idempotent for the controller (guarded by hcd->started), but
 *          @ref usbh_cb_t::set_vbus is called with 1 on every invocation,
 *          except while a power cycle drives VBUS itself.
 * @return 0 on success, -RTK_ERR_BADARG if not initialized, or the error
 *         returned by set_vbus(1).
 */
int usbh_start(void);

/**
 * @brief Stop USB host TRX: disable global interrupts.
 * @details Symmetric counterpart of usbh_start() - the interrupt half it
 *          enabled. Halts USB ISR-driven TRX. VBUS is not dropped here; that
 *          is done by usbh_deinit(). Does not remove class drivers
 *          (usbh_class_unregister()). Safe to call when already stopped or
 *          when the core was never initialized.
 */
void usbh_stop(void);

/**
 * @brief Deinitialize USB host core driver.
 * @note  Blocking: task context only, not from a class or host callback. Bounded by the exit of the host task.
 * @note  SMP: call from a task pinned to core 0, the core the USB IRQ is routed to, so no USB ISR
 *        is still running on another core once the IRQ is disabled.
 */
void usbh_deinit(void);

/**
 * @brief Request a VBUS power cycle of the attached device, skipping the port resets.
 * @details The host task detaches every class driver, reports @ref USBH_EVENT_POWER_CYCLE, cuts
 *          VBUS through @ref usbh_cb_t::set_vbus, waits USBH_VBUS_OFF_MS for the device to
 *          discharge, supplies VBUS again and enumerates the device from scratch once it
 *          reconnects. @ref USBH_EVENT_ERROR is reported if VBUS cannot be switched or the device
 *          does not reconnect within USBH_VBUS_RECONNECT_TIMEOUT_MS. Also picks up a device the
 *          core has given up after @ref USBH_EVENT_ERROR, as long as it is still plugged in.
 * @note  For the application only, e.g. when its own watchdog finds the device dead. A class
 *        driver calls @ref usbh_dev_reset() instead: a power-on reset is not the bus reset
 *        a class protocol asks for (e.g. DFU 1.1 appDETACH falls back to appIDLE on a power-on
 *        reset), and the core escalates to a power cycle by itself when the resets fail.
 * @note  Every device on the root port loses power, a hub with all the devices behind it.
 *        A self-powered device only detaches, its firmware is not restarted.
 * @note  Asynchronous: only records the request and wakes the host task, so it may be called
 *        from any context. At most USBH_POWER_CYCLE_MAX_CNT power cycles are allowed, renewed
 *        as the budget of @ref usbh_dev_reset().
 * @warning Requires an initialized core: call only after a successful
 *          @ref usbh_init(), and never after @ref usbh_deinit().
 * @return RTK_SUCCESS if the power cycle was scheduled, -RTK_ERR_BUSY if a reset is already pending
 *         or running, -RTK_ERR_BADARG if no device is attached or no @ref usbh_cb_t::set_vbus is
 *         registered (nothing is done then), -RTK_ERR_IO if the power cycle budget is spent.
 */
int usbh_dev_power_cycle(void);

/**
 * @brief  USB Host enter suspend.
 * @note   Blocking: task context only, not from a class or host callback. Bounded by the end of the
 *         periodic transfers in flight, a (micro)frame.
 * @note   No-op, with an error log, if the host is not initialized.
 */
void usbh_suspend(void);

/**
 * @brief  USB Host exit suspend.
 * @note   No-op, with an error log, if the host is not initialized.
 */
void usbh_resume(void);

/**
 * @brief Register the sleep callbacks for USB host Clock Gating (CG).
 * @details Registers the PMU sleep callbacks so the USB host can be suspended/resumed
 *          when the AP enters/exits the low-power clock gated state.
 *          Wakelock operations and wake event configuration are handled by the caller,
 *          not inside this function.
 */
void usbh_pm_enable(void);

/**
 * @brief Unregister the sleep callbacks for USB host Clock Gating (CG).
 * @note  Wakelock operations are handled by the caller, not inside this function.
 */
void usbh_pm_disable(void);

/**
 * @brief  USB Host Port Test Control, for CTS test.
 * @param[in] mode: Test mode.
 * @return 0 on success, -RTK_ERR_BADARG on a bad mode or if the host is not initialized.
 */
int usbh_set_test_mode(u8 mode);

/** @} End of Host_Core_Functions_For_Applications group */

/** @addtogroup Host_Core_Functions_For_Classes Host Core Functions For Classes
 * @{
 */

/**
 * @brief Register a host class driver, called in class initialization function.
 *        Only records the driver in class_slot[].driver; USB TRX is NOT started
 *        here. Call usbh_start() once after all class drivers are registered.
 * @param[in] driver: USB class driver.
 * @return 0 on success, non-zero on failure.
 */
int usbh_class_register(const usbh_class_driver_t *driver);

/**
 * @brief Un-register a class, called in class de-initialization function.
 *        Removes ONLY the matching driver from class_slot[].driver; does not stop
 *        hardware (usbh_stop()) or release core resources (usbh_deinit()).
 *        A driver that was never registered is silently ignored.
 * @details The slot is released by the host task between two driver messages, so on a
 *          RTK_SUCCESS return none of attach(), setup(), detach() or a completion of this driver runs,
 *          none will run again, and an EP0 request it left in flight is halted with its
 *          buffer dropped. Its ISOC completions are waited out as well.
 *          So a class deinit() calls this first and may then free everything those callbacks
 *          touch. A class data pipe is not covered: close it with @ref usbh_pipe_close().
 * @note  Blocking: task context only, not from a class or host callback. No upper bound, see below.
 *        Not from the host task: no class callback and no
 *        @ref usbh_cb_t event() may deinit a class, as the release waits for the host
 *        task, which is the caller then. The wait has no upper bound, since freeing before
 *        the host task is out of the driver is a use after free; a wait past
 *        USBH_TEARDOWN_WAIT_LOG_MS is reported with an ERROR log at that period. The caller
 *        must therefore not hold a lock that a callback of any class takes.
 * @param[in] driver: USB class driver.
 * @return RTK_SUCCESS once the driver is out (also when it was not registered or the core is not
 *         initialized), -RTK_ERR_BADARG in ISR context or on the host task, where nothing was
 *         released and the caller must not free anything.
 */
int usbh_class_unregister(const usbh_class_driver_t *driver);

/* Device operations */
/**
 * @brief Request a reset and a fresh enumeration of the attached device.
 * @details The host task detaches every class driver, reports @ref USBH_EVENT_RESET to the
 *          application, resets the root port and enumerates the device again from address 0,
 *          so the same class drivers re-bind to a device in its power-on state. Typical uses
 *          are the last recovery step of a class whose own recovery failed (e.g. MSC after a
 *          failed BOT Reset Recovery, as Linux usb_reset_device() is for its class drivers),
 *          and picking up a device that changed its descriptors on the fly (e.g. a DFU
 *          run-time -> DFU-mode switch on a device that does not detach itself).
 *          A hub on the root port is reset with the device behind it.
 * @note  Asynchronous: only records the request and wakes the host task, so it may be called
 *        from any context, including a class callback in the host task or the ISR. After it
 *        returns RTK_SUCCESS a class must not use its pipes; its detach() runs from the host task.
 * @note  At most USBH_REENUMERATE_MAX_CNT resets are allowed. Once they are spent the request is
 *        escalated to @ref usbh_dev_power_cycle() if @ref usbh_cb_t::set_vbus is registered,
 *        as the Linux hub driver power cycles a port whose resets fail. Otherwise, or once the
 *        power cycles are spent as well, the request is refused: @ref USBH_EVENT_ERROR is
 *        reported, every class is detached and the device is left alone until it is replugged.
 *        A real unplug renews the budgets, and so does a device that has stayed set up for
 *        USBH_RESET_BUDGET_RENEW_MS.
 * @warning Requires an initialized core: call only after a successful
 *          @ref usbh_init(), and never after @ref usbh_deinit().
 * @return RTK_SUCCESS if the reset was scheduled, -RTK_ERR_BUSY if one is already pending or running,
 *         -RTK_ERR_BADARG if no device is attached, -RTK_ERR_IO if the request is refused
 *         (@ref USBH_EVENT_ERROR follows). RTK_SUCCESS is also returned when the resets are spent
 *         and the request is escalated to a power cycle (@ref USBH_EVENT_POWER_CYCLE is reported
 *         instead of @ref USBH_EVENT_RESET), so it does not always mean a port reset.
 */
int usbh_dev_reset(void);

/**
 * @brief  Check whether the attached device is enumerated and set up, so the classes may use it.
 * @param[in] host: USB host, NULL reads as not ready.
 * @return true once the core finished SET_CONFIGURATION and the class setup, false otherwise.
 */
bool usbh_dev_is_ready(const usb_host_t *host);

/**
 * @brief  Get the connection state of the attached device.
 * @details Use @ref usbh_dev_is_ready to test for a set up device; this getter is for the earlier states.
 * @param[in] host: USB host, NULL reads as USBH_STATE_IDLE.
 * @return USBH_STATE_xxx, see @ref usbh_state_t.
 */
u8 usbh_dev_get_state(const usb_host_t *host);

/**
 * @brief  Get the bus speed of the attached device.
 * @param[in] host: USB host, NULL reads as no device.
 * @return USB_SPEED_HIGH, USB_SPEED_FULL or USB_SPEED_LOW; undefined while no device is attached.
 */
u8 usbh_dev_get_speed(const usb_host_t *host);

/**
 * @brief  Get the USB address currently assigned to the attached device.
 * @details Returns the address the host handed out with SET_ADDRESS during
 *          enumeration. Mainly useful for diagnostics and hardware that matches
 *          on the device address; normal class code never needs it because the
 *          core fills the address into each transfer itself.
 * @param[in] host: USB host, NULL reads as no device.
 * @return Device address (1..127), or 0 if no device is addressed yet: 0 is the
 *         USB default address, so it can never be a live device's address.
 */
u8 usbh_dev_get_address(const usb_host_t *host);

/**
 * @brief  Get the device descriptor of the attached device, e.g. for idVendor / idProduct.
 * @param[in] host: USB host.
 * @return Device descriptor, NULL if the host is NULL or no device descriptor was read yet.
 *         Valid until the device is detached.
 */
const usbh_dev_desc_t *usbh_dev_get_desc(const usb_host_t *host);

/* Pipe operations */
/**
 * @brief  Open a pipe.
 * @param[in] host: Host Handle.
 * @param[in] pipe: Pipe struct handle.
 * @param[in] ep_desc: Endpoint descriptor handle.
 * @param[in] owner: The class driver that owns the pipe.
 * @return 0 on success, non-zero on failure.
 */
int usbh_pipe_open(usb_host_t *host, usbh_pipe_t *pipe, usbh_ep_desc_t *ep_desc, const usbh_class_driver_t *owner);

/**
 * @brief  Close a pipe.
 * @details Halts the channel, drops its transfer buffer and waits out a completion ISR another
 *          core entered before, so on return neither the controller nor the ISR touches the
 *          buffer of the last transfer and the caller may free it.
 * @note   Blocking: task context, the host task included. Bounded by the channel halt and the end of a
 *         completion ISR.
 * @param[in] host: Host Handle.
 * @param[in] pipe: Pipe struct handle.
 */
void usbh_pipe_close(usb_host_t *host, usbh_pipe_t *pipe);

/**
 * @brief  Tell whether a pipe carries no transfer.
 * @note   Any context. A pipe is idle once the completion of its transfer runs, or once it was cancelled.
 * @param[in] pipe: Pipe struct handle.
 * @return true if idle.
 */
bool usbh_pipe_is_idle(const usbh_pipe_t *pipe);

/* Config operations, choose the config index while bNumConfigurations > 1 */
/**
 * @brief  Get the config idx by device id information.
 * @param[in] host: Host Handle.
 * @param[in] id: Device id information.
 * @return config index
 */
u8 usbh_config_find(usb_host_t *host, usbh_dev_id_t *id);
/**
 * @brief  Set the config index for bNumConfigurations>1 in device descriptor.
 * @param[in] host: Host Handle.
 * @param[in] cfg: Config index.
 * @return 0 on success, non-zero on failure.
 */
int usbh_config_select(usb_host_t *host, u8 cfg);

/* Descriptor operations */
/**
 * @brief  Get the interface descriptor by device id information.
 * @param[in] host: Host Handle.
 * @param[in] id: Device id information.
 * @return interface descriptor handler.
 * @note NULL means interface not found. Searches the active configuration once SET_CONFIGURATION is done,
 *       every configuration during enumeration (e.g. from @ref usbh_cb_t::validate).
 */
usbh_itf_t *usbh_desc_find_itf(usb_host_t *host, usbh_dev_id_t *id);

/**
 * @brief  Step to the next descriptor of a buffer read from the device.
 * @details All bounds checks live here: a bLength below the header size, or one running past end, ends the walk
 *          with a warning, since bLength is the only way to the next descriptor.
 * @param[in] desc: Current descriptor.
 * @param[in] end: One past the last byte of the buffer.
 * @return The next descriptor, its whole bLength within end; NULL at the end or on a malformed bLength.
 */
const u8 *usbh_desc_next(const u8 *desc, const u8 *end);

/**
 * @brief  Find the first descriptor at or after desc of a type, and of a subtype when one is given.
 * @details A subtype only matches a descriptor longer than its header, the subtype being its third byte, as for
 *          class-specific descriptors. To continue after a match, pass @ref usbh_desc_next of it.
 * @param[in] desc: Where to start.
 * @param[in] end: One past the last byte of the buffer.
 * @param[in] type: bDescriptorType to look for.
 * @param[in] subtype: bDescriptorSubtype to look for, @ref USBH_DESC_SUBTYPE_ANY to match any.
 * @return The descriptor, its whole bLength within end; NULL if none, or the walk hit a malformed bLength.
 */
const u8 *usbh_desc_find(const u8 *desc, const u8 *end, u8 type, u8 subtype);

/**
 * @brief  Find a class-specific interface descriptor (bDescriptorType CS_INTERFACE, 0x24) of one subtype in an interface.
 * @details Walks itf->raw_data with @ref usbh_desc_find, skipping a match shorter than min_len with a warning.
 *          A field naming an interface (e.g. CDC Union bControlInterface) is not checked: the class does.
 * @param[in] itf: Interface, as returned by @ref usbh_desc_find_itf.
 * @param[in] subtype: bDescriptorSubtype to look for.
 * @param[in] min_len: Smallest bLength the caller reads.
 * @return The descriptor, NULL if absent or every match is shorter than min_len.
 */
const u8 *usbh_desc_find_cs_itf(const usbh_itf_t *itf, u8 subtype, u8 min_len);

/* Control transfer operations, every usbh_ctrl_* request runs on EP0 through the core queue */
/**
 * @brief  Queue a control request, complete is called once in the host task.
 * @details Requests of every class run on EP0 one at a time in submission order, after those queued
 *          before. Callable from a task or an ISR. A request submitted from a class callback in the
 *          host task belongs to that class: it is withdrawn without its completion when the class is
 *          unregistered. Every request ends with -RTK_ERR_IO when the device leaves or is reset.
 * @param[in] host: Host Handle.
 * @param[in] xfer: Request, setup, buf (when wLength is not 0) and complete set.
 * @return RTK_SUCCESS when queued; -RTK_ERR_BADARG for a bad argument or an xfer still queued; -RTK_ERR_IO
 *         when no device is set up to take it, i.e. before its classes are attached or once it left.
 *         No completion follows a failed submit.
 */
int usbh_ctrl_submit(usb_host_t *host, usbh_ctrl_xfer_t *xfer);

/**
 * @brief  Run a control request and wait for its end.
 * @details From an application or class thread the caller blocks until the request ends. From the host
 *          task itself (setup(), a completion callback) the core runs EP0 in place while it
 *          waits, the other host task work being deferred until it returns, so it does not lock itself.
 * @note   Blocking: task context, the host task included (EP0 runs inline). Bounded by the requests queued
 *         before it, then timeout_ms.
 * @param[in] host: Host Handle.
 * @param[in] setup: SETUP packet.
 * @param[in] buf: Data stage buffer, see @ref usbh_ctrl_xfer_t::buf; NULL when wLength is 0.
 * @param[out] actual_len: Data stage bytes moved, NULL if not needed.
 * @param[in] timeout_ms: Bound of the request from its SETUP, 0 for USBH_CTRL_XFER_TIMEOUT_MS.
 * @return RTK_SUCCESS, -RTK_ERR_USB_STALL, -RTK_ERR_IO (transfer error, no device or device left),
 *         -RTK_ERR_TIMEOUT (no answer, or still queued after timeout_ms), -RTK_ERR_BADARG for a bad argument or ISR context.
 */
int usbh_ctrl_xfer(usb_host_t *host, const usbh_setup_req_t *setup, u8 *buf, u32 *actual_len, u32 timeout_ms);

/**
 * @brief  Send `SET_INTERFACE` standard request to device.
 * @param[in] host: Host Handle.
 * @param[in] itf_num: Interface number.
 * @param[in] alt_setting: Interface alternate setting number.
 * @note   Blocking: task context, the host task included (EP0 runs inline). Bounded by the requests queued
 *         before it, then USBH_CTRL_XFER_TIMEOUT_MS, see @ref usbh_ctrl_xfer().
 * @return The @ref usbh_ctrl_xfer() status. A failure is reported only by this value, never by a USBH_EVENT_*.
 */
int usbh_ctrl_set_itf_alt(usb_host_t *host, u8 itf_num, u8 alt_setting);

/**
 * @brief  Send `CLEAR_FEATURE(ENDPOINT_HALT)` standard request to device.
 * @param[in] host: Host Handle.
 * @param[in] ep_addr: Endpoint address, direction bit included (e.g. 0x81 for EP1 IN).
 * @note   Blocking: task context, the host task included (EP0 runs inline). Bounded by the requests queued
 *         before it, then USBH_CTRL_XFER_TIMEOUT_MS, see @ref usbh_ctrl_xfer().
 * @return The @ref usbh_ctrl_xfer() status, -RTK_ERR_BADARG for a reserved bit set in ep_addr. A failure is
 *         reported only by this value, never by a USBH_EVENT_*.
 */
int usbh_ctrl_clear_halt(usb_host_t *host, u8 ep_addr);

/**
 * @brief  Send `GET_DESCRIPTOR(STRING)` standard request to device, wIndex being the LANGID of the attached device.
 * @param[in] host: Host Handle.
 * @param[in] str_idx: String descriptor index, not 0 (the LANGID table).
 * @param[out] buf: Data stage buffer, DMA aligned, usb_get_dma_len(len, USB_MAX_EP0_SIZE) bytes.
 * @param[in] len: wLength.
 * @param[out] rx_len: Bytes received, NULL if not needed.
 * @note   Blocking: task context, the host task included (EP0 runs inline). Bounded by the requests queued
 *         before it, then USBH_CTRL_XFER_TIMEOUT_MS, see @ref usbh_ctrl_xfer().
 * @return The @ref usbh_ctrl_xfer() status.
 */
int usbh_ctrl_get_str(usb_host_t *host, u8 str_idx, u8 *buf, u16 len, u32 *rx_len);

/* Transfer operations */

/**
 * @brief  Submit a transfer the core drives up to its completion callback.
 * @details BULK/INTR: the transfer is started from the host task. A NAK timeout, a retry and the trailing
 *          ZLP of an N*MPS BULK OUT asked for by USBH_XFER_ZLP are handled by the core; xfer->complete is called
 *          once with xfer->status and xfer->actual_len.
 *          INTR: scheduled against the (micro)frame number like ISOC. Submitted from complete, the transfer
 *          goes out bInterval after the token of the previous one; a NAKed transfer is polled again every
 *          bInterval, or every pipe max_timeout_tick when longer, until the device answers, or until
 *          xfer->timeout_ms went by when set. xfer->frame gives the (micro)frame that ended it.
 *          ISOC: xfer->flags shall carry USBH_XFER_CB_IN_ISR and xfer->len shall not exceed ep_mps * ep_trans.
 *          Submitted from complete, the transfer keeps the schedule and goes out bInterval after the
 *          previous one; a submit after a pause, or one that missed its (micro)frame, goes out in the
 *          next one. INTR and ISOC need the SOF interrupt, see USBH_SOF_INTR.
 * @note   Task context; ISOC also from its completion or another ISR.
 * @param[in] host: Host Handle.
 * @param[in] xfer: Transfer, pipe, buf, len and complete set.
 * @return RTK_SUCCESS when queued; -RTK_ERR_BUSY while the pipe still carries a transfer;
 *         -RTK_ERR_BADARG for a bad argument, an unopened or CTRL pipe, a wrong USBH_XFER_CB_IN_ISR, a buffer
 *         too small or an ISOC length above one service interval; the channel submit error when an ISOC
 *         transfer due at once can not be issued. No completion follows a failed submit.
 */
int usbh_xfer_submit(usb_host_t *host, usbh_xfer_t *xfer);

/**
 * @brief  Withdraw the transfer of a pipe without calling its completion.
 * @details Synchronous with the completion: on return from task context complete() of this xfer is not
 *          running and will not run again, so the caller may reset what it touches. The ISR, which calls
 *          the ISOC completions, runs inside the USB critical section this takes, on SMP as well.
 * @note   Task context or ISR, never blocks. The channel is not halted: close the pipe before freeing buf.
 *         Closing the pipe withdraws the transfer as well.
 * @param[in] host: Host Handle.
 * @param[in] xfer: Transfer to withdraw.
 * @return None
 */
void usbh_xfer_cancel(usb_host_t *host, usbh_xfer_t *xfer);

/** @} End of Host_Core_Functions_For_Classes group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_H */
