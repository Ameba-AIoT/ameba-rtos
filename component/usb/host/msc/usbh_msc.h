/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_MSC_H
#define USBH_MSC_H

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"
#ifdef CONFIG_VFS_USB_HOST
#include "usbh_msc_disk.h"
#endif
#include "usb_msc.h"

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
/** @addtogroup Host_MSC_Constants Host MSC Constants
 * @{
 */

/* MSC Class Codes */
#define MSC_CLASS_CODE                            0x08U       /**< MSC interface class code. */

/* MSC Protocol */
#define USBH_MSC_BOT                              0x50U       /**< MSC `Bulk-Only Transport` interface protocol code. */
#define USBH_MSC_TRANSPARENT                      0x06U       /**< MSC `SCSI Transparent Command Set` interface sub-class code. */

/* A Bulk-In transfer reserves whole packets, so a buffer receiving fewer bytes than the MPS
 * still has to hold one: size the small ones for the HS bulk MPS, refer to usb_get_dma_len(). */
#define USBH_BOT_DATA_LENGTH                      512U        /**< Generic data buffer length for small transfers, one HS bulk packet. */
#define USBH_BOT_CSW_BUF_LENGTH                   512U        /**< CSW buffer length, one HS bulk packet. */

#define USBH_MSC_MAX_LUN                          1U          /**< Maximum number of logical units (LUNs) supported. */

#define USBH_MSC_MIN_BLOCK_SIZE                   512U        /**< Minimum accepted logical block size reported by READ CAPACITY(10). */
#define USBH_MSC_MAX_BLOCK_SIZE                   4096U       /**< Maximum accepted logical block size reported by READ CAPACITY(10). */

#define USBH_MSC_DEFAULT_BUF_SIZE                 (16U * 1024U) /**< Default size of the READ(10)/WRITE(10) bounce buffer. */
/* One READ(10)/WRITE(10) chunk is one channel transfer: at full speed HCTSIZn.PktCnt (10 bits)
 * caps it at 1023 packets of 64 bytes, and the buffer holds a whole number of the largest blocks. */
#define USBH_MSC_MAX_BUF_SIZE                     (60U * 1024U) /**< Maximum size of the READ(10)/WRITE(10) bounce buffer. */

/* The worker runs the LUN init, the background recovery and usbh_msc_cb_t::setup: raise it for a
 * setup callback doing more than signalling, e.g. a FatFs mount */
#ifndef USBH_MSC_WORKER_STACK_SIZE
#define USBH_MSC_WORKER_STACK_SIZE                1024U       /**< MSC worker thread stack size in bytes. */
#endif
#ifndef USBH_MSC_WORKER_PRIORITY
#define USBH_MSC_WORKER_PRIORITY                  3U          /**< MSC worker thread priority. */
#endif

/** @} End of Host_MSC_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 * @{
 */
/** @addtogroup Host_MSC_Types Host MSC Types
 * @{
 */

/**
 * @brief Progress of the BOT command on the bulk pipes.
 * @details The bulk completions chain CBW, data and CSW in the host task; the command owner
 *          waits for a final phase and resolves an error itself.
 */
typedef enum {
	BOT_PHASE_IDLE = 0,         /**< No command on the bulk pipes. */
	BOT_PHASE_CBW,              /**< Command Block Wrapper in flight. */
	BOT_PHASE_DATA,             /**< Data-In or Data-Out phase in flight. */
	BOT_PHASE_CSW,              /**< Command Status Wrapper in flight. */
	BOT_PHASE_DONE,             /**< CSW received, to be decoded by the owner. */
	BOT_PHASE_ERROR,            /**< The phase in usbh_bot_handle_t::err_phase failed. */
	BOT_PHASE_RESET,            /**< To be resolved by Reset Recovery (BOT 5.3.4). */
	BOT_PHASE_ABORTED,          /**< Abandoned by the owner: completions are ignored. */
} usbh_bot_phase_t;

/**
 * @brief MSC state machine enumeration.
 */
typedef enum {
	MSC_INIT = 0,               /**< Attached, the LUNs are not up yet. */
	MSC_IDLE,                   /**< Ready, waiting for user commands. */
	MSC_BUSY,                   /**< A READ/WRITE owns the bulk pipes. */
	MSC_RECOVER,                /**< A timed-out READ/WRITE is being recovered through BOT Reset Recovery. */
} usbh_msc_state_t;

/**
 * @brief MSC status enumeration.
 */
typedef enum {
	MSC_OK,                     /**< Command successful. */
	MSC_NOT_READY,              /**< Device or unit is not ready. */
	MSC_ERROR,                  /**< A general error occurred. */
} usbh_msc_error_t;

/**
 * @brief BOT protocol handler structure.
 * @details Manages the state and buffers for a single BOT transaction.
 */
typedef struct {
	usb_msc_bot_cbw_t *cbw;         /**< Pointer to the Command Block Wrapper. */
	usb_msc_bot_csw_t *csw;         /**< Pointer to the Command Status Wrapper. */
	usb_os_sema_t phase_sema;       /**< Given by a final bulk completion, detach or deinit, waking the command owner. The
	                                     owner is the READ/WRITE caller or the worker, as usbh_msc_host_t::state tells. */
	usb_os_lock_t cmd_lock;         /**< Held by the command owner for a whole command, so a stale one has left before the next starts. */
	usb_os_lock_t pipe_lock;        /**< Serializes the pipe operations of the command owner against attach and detach. */
	usb_os_lock_t cb_lock;          /**< Held by a bulk completion for its whole run, and by usbh_msc_bot_abort(): once the
	                                     owner holds it no completion acts on the command. Innermost lock, never held
	                                     across a wait. */
	usb_host_t *cmd_host;           /**< Host handle of the command owner, kept when a detach clears usbh_msc_host_t::host. */
	u32 cmd_gen;                    /**< usbh_msc_host_t::gen the command of the owner belongs to. */
	u32 rx_data_len;                /**< Bytes actually sent by the device in the Data-In phase (BOT §6.7 case 5). */
	u8 *pbuf;                       /**< Data buffer of the current command: data, or bounce_buf for READ(10)/WRITE(10). */
	u8 *data;                       /**< A general-purpose data buffer. */
	u8 *bounce_buf;                 /**< READ(10)/WRITE(10) bounce buffer, one chunk of a READ/WRITE. */
	u32 bounce_len;                 /**< Size of bounce_buf, the resolved usbh_msc_config_t::buf_size. */
	u32 tag_counter;                /**< Per-CBW tag; incremented before each CBW send (BOT §6.3.1). */
	int err_status;                 /**< Transfer status of the failed phase. */
	__IO u8 phase;                  /**< Progress of the command, @ref usbh_bot_phase_t, under the USB critical section. */
	u8 err_phase;                   /**< Phase that failed, BOT_PHASE_CBW / DATA / CSW. */
	u8 csw_retried;                 /**< 1 once the CSW of the current command was re-read after a Bulk-In clear (BOT 6.7.2). */
} usbh_bot_handle_t;

/**
 * @brief SCSI capacity data structure.
 * @details Holds the result from a READ CAPACITY command.
 */
typedef struct {
	u32 block_nbr;                  /**< Total number of logical blocks on the medium. */
	u32 block_size;                 /**< Size of each logical block in bytes. */
} usbh_msc_scsi_capacity_t;

/**
 * @brief SCSI standard INQUIRY data structure.
 * @details Fields decoded from the standard INQUIRY response (SPC-3 6.4.2). The ID strings
 *          are space-padded ASCII and are not NUL-terminated.
 */
typedef struct {
	u8 vendor_id[8];                /**< T10 VENDOR IDENTIFICATION, response bytes 8..15. */
	u8 product_id[16];              /**< PRODUCT IDENTIFICATION, response bytes 16..31. */
	u8 revision_id[4];              /**< PRODUCT REVISION LEVEL, response bytes 32..35. */
	u8 peripheral_qualifier;        /**< PERIPHERAL QUALIFIER, bits 7..5 of response byte 0. */
	u8 dev_type;                    /**< PERIPHERAL DEVICE TYPE, bits 4..0 of response byte 0 (0x00 = direct access block device). */
	u8 removable_media;             /**< 1 if the RMB bit (bit 7 of response byte 1) marks the medium removable, else 0. */
} usbh_msc_scsi_inquiry_t;

/**
 * @brief Logical unit (LUN) structure.
 * @details Holds what the driver learned about one logical unit during enumeration, and the
 *          outcome of the last command addressed to it.
 */
typedef struct {
	usbh_msc_scsi_capacity_t capacity;  /**< Geometry reported by READ CAPACITY(10). */
	usb_msc_scsi_sense_data_t sense;    /**< Sense data of the last failed command, from REQUEST SENSE. */
	usbh_msc_scsi_inquiry_t inquiry;    /**< Identity reported by INQUIRY. */
	u8 error;                           /**< Stores the last occurred error, @ref usbh_msc_error_t. */
	u8 retired;                         /**< 1 once a timed-out init or a failed Reset Recovery left the unit unusable; READ/WRITE are
	                                         refused until re-attach. Unlike error, a single failed command never sets it. */
} usbh_msc_lun_t;

/**
 * @brief MSC user callback structure.
 * @details This structure allows the user application to register callbacks for
 *          key MSC notifications like device attachment and detachment.
 */
typedef struct {
	/**
	 * @brief Called when device attached, used to report device connection status.
	 */
	void (*attached)(void);
	/**
	 * @brief Called when device detached, used to report device disconnection status.
	 */
	void (*detached)(void);
	/**
	 * @brief Called when device setup done, used to indicate that device is ready for bulk transfer.
	 * @note  Runs in the MSC worker thread once every LUN init has ended, holding no class lock: it may
	 *        issue READ/WRITE, FatFs operations included, given a worker stack sized for them, see
	 *        USBH_MSC_WORKER_STACK_SIZE. It shall not call usbh_msc_deinit().
	 */
	void (*setup)(void);
} usbh_msc_cb_t;

/**
 * @brief Configuration for the MSC host class.
 * @note  Read by usbh_msc_init() only, so it need not outlive that call.
 */
typedef struct {
	/**
	 * @brief Size of the READ(10)/WRITE(10) bounce buffer, 0 uses @ref USBH_MSC_DEFAULT_BUF_SIZE.
	 * @details Allocated once by usbh_msc_init(). A READ/WRITE larger than it is moved in chunks of
	 *          this size, one READ(10)/WRITE(10) each, so it trades throughput against heap. Shall be a
	 *          multiple of @ref USBH_MSC_MAX_BLOCK_SIZE not above @ref USBH_MSC_MAX_BUF_SIZE.
	 */
	u32 buf_size;
} usbh_msc_config_t;

/**
 * @brief MSC host structure.
 * @details This structure holds all the state and context for the MSC host driver.
 */
typedef struct {
	const usbh_msc_cb_t *cb;               /**< Pointer to the user-registered callback structure. */
	usb_host_t *host;                      /**< Pointer to the parent USB host structure. */

	/* Class state, under the USB critical section */
	__IO u8 state;                         /**< Current state of the main MSC state machine, @ref usbh_msc_state_t. */
	__IO u8 open;                          /**< 1 between init and deinit: READ/WRITE are accepted. */
	__IO u8 job;                           /**< Work posted to the worker, USBH_MSC_JOB_xxx bits. */
	__IO u32 gen;                          /**< Bumped on every attach, detach and deinit: a command or job of another value is
	                                            stale, its owner leaves without touching the pipes. */
	__IO u32 users;                        /**< Threads inside a command, waited out by deinit. */
	u32 job_gen;                           /**< gen the posted work belongs to. */
	u8 current_lun;                        /**< LUN of the command in progress. */
	u8 max_lun;                            /**< Number of LUNs in use: GET MAX LUN + 1, clamped to USBH_MSC_MAX_LUN. */
	u8 itf_num;                            /**< MSC interface number; used as wIndex in class requests (BOT §3.1). */
	u8 init_recovery;                      /**< Recovery steps a stuck LUN init has used this attach: 1 after BOT Reset Recovery. */

	/* Worker thread: LUN init and the recovery of an abandoned command */
	usb_os_task_t worker_task;             /**< Worker thread handle. */
	usb_os_sema_t worker_sema;             /**< Wakes the worker for a posted job or its exit. */
	__IO u8 worker_alive;                  /**< 1 while the worker runs. */
	__IO u8 worker_exit;                   /**< Asks the worker to leave. */

	/* BOT transport and pipes */
	usbh_bot_handle_t hbot;                /**< Handle for the BOT protocol layer. */
	usbh_pipe_t bulk_in;                   /**< Pipe handle for the Bulk IN endpoint. */
	usbh_pipe_t bulk_out;                  /**< Pipe handle for the Bulk OUT endpoint. */
	usbh_xfer_t bulk_in_xfer;              /**< Transfer the core drives on bulk_in up to its completion. */
	usbh_xfer_t bulk_out_xfer;             /**< Transfer the core drives on bulk_out up to its completion. */

	u8 *max_lun_buf;                       /**< Buffer to hold the result of GET MAX LUN request. */

	usbh_msc_lun_t unit[USBH_MSC_MAX_LUN]; /**< Array to hold information for each LUN. */
} usbh_msc_host_t;

/** @} End of Host_MSC_Types group */
/** @} End of USB_Host_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 * @{
 */
/** @addtogroup Host_MSC_Functions Host MSC Functions
 * @{
 */

/**
 * @brief Initializes the MSC class driver with application callback handler.
 * @param[in] cb: Pointer to a user callback structure.
 * @param[in] cfg: Pointer to the class configuration. See @ref usbh_msc_config_t.
 * @return RTK_SUCCESS on success, -RTK_ERR_BADARG if cb/cfg is invalid, another RTK error code otherwise.
 */
int usbh_msc_init(const usbh_msc_cb_t *cb, const usbh_msc_config_t *cfg);

/**
 * @brief De-initializes the MSC class driver.
 * @note  Blocking: task context only, not from a class or host callback, nor from usbh_msc_cb_t::setup.
 *        No upper bound: waits for the host task to leave the class, see @ref usbh_class_unregister(),
 *        then for the command in progress and the worker thread to end.
 */
void usbh_msc_deinit(void);

/**
 * @brief Checks if a specific logical unit (LUN) is ready.
 * @param[in] lun: The LUN to check.
 * @return true if the unit is ready, false otherwise.
 */
bool usbh_msc_is_unit_ready(u8 lun);

/**
 * @brief Retrieves information about a specific LUN, like capacity and block size.
 * @param[in] lun: The LUN to query.
 * @param[out] info: Pointer to a `usbh_msc_lun_t` structure to store the information.
 * @return 0 on success, non-zero on failure.
 */
int usbh_msc_get_lun_info(u8 lun, usbh_msc_lun_t *info);

/**
 * @brief Reads data from the MSC device.
 * @note  Blocking: task context only, not from a class or host callback. Bounded by 10 s per block of
 *        the command. The command runs in the calling thread, the bulk completions in the host task, so
 *        it shall not be reached from a host or class callback, not even through FatFs; usbh_msc_cb_t::setup
 *        is not such a callback. A call while another command runs returns -RTK_ERR_BUSY: callers on
 *        several threads must be serialized by the application. A command abandoned on timeout is
 *        recovered in the background, new commands get -RTK_ERR_BUSY meanwhile.
 * @param[in] lun: The logical unit number to read from.
 * @param[in] address: The starting logical block address.
 * @param[out] pbuf: Pointer to the buffer where data will be stored.
 * @param[in] length: The number of logical blocks to read.
 * @return RTK_SUCCESS on success, -RTK_ERR_TIMEOUT if the command was abandoned, another RTK error code otherwise.
 */
int usbh_msc_read(u8 lun, u32 address, u8 *pbuf, u32 length);

/**
 * @brief Writes data to the MSC device.
 * @note  Same blocking and serialization rules as usbh_msc_read().
 * @param[in] lun: The logical unit number to write to.
 * @param[in] address: The starting logical block address.
 * @param[in] pbuf: Pointer to the buffer containing the data to write.
 * @param[in] length: The number of logical blocks to write.
 * @return RTK_SUCCESS on success, -RTK_ERR_TIMEOUT if the command was abandoned, another RTK error code otherwise.
 */
int usbh_msc_write(u8 lun, u32 address, const u8 *pbuf, u32 length);

/** @} End of Host_MSC_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_MSC_H */
