/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_DFU_H
#define USBH_DFU_H

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"
#include "usb_dfu.h"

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
/** @addtogroup Host_DFU_Constants Host DFU Constants
 * @{
 */

/**
 * @brief Default maximum transfer size for a single DFU block transfer (bytes).
 * @details Applied when @ref usbh_dfu_config_t::xfer_size is left 0.
 */
#define USBH_DFU_DEFAULT_XFER_SIZE          1024U

/* Protocol defines come from common/usb_dfu.h — use USB_DFU_* names directly */

/* Maximum consecutive write-block retries (CLRSTATUS path) before aborting */
#define USBH_DFU_MAX_RETRY                  3U
/* Largest device-reported bwPollTimeout (ms) the host accepts. DFU 1.1 6.1.2 makes bwPollTimeout
 * the minimum time before the next DFU_GETSTATUS, and a device polled sooner while in dfuDNBUSY
 * stalls the request and enters dfuERROR (DFU 1.1 A.2.5), so the host never shortens it. The
 * field is 24-bit (up to ~4.6 h): a value above this bound, far beyond any flash erase, is taken
 * as a broken device and fails the transfer. The wait runs in the caller thread, cut short only
 * by a detach or a deinit. */
#define USBH_DFU_MAX_POLL_TIMEOUT           60000U
/* Floor applied to bwPollTimeout. DFU 1.1 6.1.2 lets a device report 0; honouring that
 * literally would turn the DNBUSY poll into a back-to-back GETSTATUS loop. */
#define USBH_DFU_POLL_MIN_MS                1U
/* Bound on how long the host waits for ONE block to finish programming. DFU 1.1 sets no
 * upper limit on device programming time, so timing out a device that never leaves
 * dfuDNBUSY is the host's responsibility. A wall-clock budget, not a poll count: a device may
 * legally report a bwPollTimeout shorter than its programming time and answer dfuDNBUSY
 * again (DFU 1.1 A.2.5). It equals USBH_DFU_MAX_POLL_TIMEOUT, so one maximal poll still fits. */
#define USBH_DFU_DNLOAD_POLL_BUDGET_MS      USBH_DFU_MAX_POLL_TIMEOUT
/* Maximum GETSTATUS polls while device reports dfuMANIFEST or dfuMANIFEST-SYNC; each poll
 * waits at least bwPollTimeout ms. Unlike the per-block DNBUSY poll above this has no
 * wall-clock budget: manifestation happens once at the end of a download. The count is reset
 * only on observed progress, dfuMANIFEST -> dfuMANIFEST-SYNC, so a device repeating either
 * state is still bounded. */
#define USBH_DFU_MAX_MANIFEST_RETRY         100U

/** @} End of Host_DFU_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 * @{
 */
/** @addtogroup Host_DFU_Types Host DFU Types
 * @{
 */

/**
 * @brief User-supplied callbacks for the DFU host class driver.
 */
typedef struct {
	/**
	 * @brief Called during usbh_dfu_init() for any application-side initialization.
	 * @return RTK_SUCCESS on success, non-zero on failure.
	 */
	int (*init)(void);

	/**
	 * @brief Called during usbh_dfu_deinit() for application-side cleanup.
	 */
	void (*deinit)(void);

	/**
	 * @brief Called when a DFU device is attached and enumerated.
	 * @details Typically used to give a semaphore so the application thread can proceed.
	 */
	void (*attached)(void);

	/**
	 * @brief Called when the DFU device is detached.
	 * @details Typically used to give a semaphore so the application thread can react.
	 */
	void (*detached)(void);

	/**
	 * @brief Called once per DFU_DNLOAD block to obtain firmware data.
	 * @note  Runs in the thread of @ref usbh_dfu_download(), as recv_block() does in the one of
	 *        @ref usbh_dfu_upload(): it may block, but shall not call another DFU API.
	 * @param[in]  block_num: Zero-based block index, the wBlockNum sent to the device. It wraps
	 *                        from 65535 to 0 (DFU 1.1 6.1.1), so an image of more than 65536
	 *                        blocks needs its own block count to locate the data.
	 * @param[out] buf:       Buffer to fill (at most @p max_len bytes).
	 * @param[in]  max_len:   Maximum bytes the driver can accept (wTransferSize from device).
	 * @return Number of bytes written to @p buf; 0 signals end-of-firmware.
	 */
	int (*get_block)(u16 block_num, u8 *buf, u32 max_len);

	/**
	 * @brief Called after each DFU_UPLOAD block is received from the device.
	 * @param[in] block_num: Zero-based block index, wraps from 65535 to 0 as in get_block.
	 * @param[in] buf:       Buffer containing the received data.
	 * @param[in] len:       Number of bytes in @p buf.
	 * @return RTK_SUCCESS to continue uploading; any other value aborts the upload.
	 */
	int (*recv_block)(u16 block_num, u8 *buf, u32 len);
} usbh_dfu_cb_t;

/**
 * @brief Configuration for the DFU host class.
 * @details Carries every DFU host option. Host-global parameters (speed, FIFO depths, main
 *          task stack and priority, ISR priority) live in @ref usbh_config_t instead.
 * @note  Only read by @ref usbh_dfu_init, so it need not outlive the call.
 */
typedef struct {
	/**
	 * @brief Largest DFU block this host will transfer, 0 uses @ref USBH_DFU_DEFAULT_XFER_SIZE.
	 * @details Sizes the internal DMA transfer buffer and therefore caps what the host can
	 *          accept: a device advertising a larger wTransferSize in its DFU Functional
	 *          Descriptor is clamped down to this value. Raising it lets a device use bigger
	 *          blocks at the cost of heap.
	 */
	u32 xfer_size;
} usbh_dfu_config_t;

/**
 * @brief Internal DFU host instance context.
 * @details Allocated statically; one instance shared across attach/detach cycles.
 */
typedef struct {
	usb_host_t          *host;            /**< Pointer to the USB host handle (set on attach). */
	const usbh_dfu_cb_t *cb;              /**< Pointer to the user-supplied callback table. */

	/* DFU state */
	u8                   dev_state;       /**< Latest device-side bState from GETSTATUS. */
	u8                   dev_status;      /**< Latest device-side bStatus from GETSTATUS. */
	u8                   itf_num;         /**< Matched DFU interface number (set on attach; used as wIndex for all DFU class requests). */
	u8                   reconf_pending;  /**< 1 = attached in Run-Time mode and cb->attached() has not
	                                           been delivered; suppresses cb->detached() until the
	                                           device re-enumerates in DFU mode. */
	__IO u8              xfer_active;     /**< 1 while a download, upload or abort runs in its caller thread. */
	__IO u8              abort_req;       /**< 1 = usbh_dfu_abort() asked the running transfer to stop after its current step. */
	__IO u16             gen;             /**< Bumped by every detach and the deinit, so a caller tells its device is gone. */
	usb_os_sema_t        wake_sema;       /**< Given by a detach or the deinit, cutting a bwPollTimeout wait short. */
	usb_dfu_func_desc_t  func_desc;       /**< Parsed DFU Functional Descriptor fields (byte-packed). */

	/* Block transfer */
	u8                  *xfer_buf;        /**< DMA-aligned transfer buffer (xfer_size bytes). */
	u32                  xfer_size;       /**< Allocated size of xfer_buf, i.e. the resolved
	                                           usbh_dfu_config_t::xfer_size. */
	u32                  poll_timeout;    /**< Poll timeout in ms from bwPollTimeout field. */
} usbh_dfu_host_t;

/** @} End of Host_DFU_Types group */
/** @} End of USB_Host_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 * @{
 */
/** @addtogroup Host_DFU_Functions Host DFU Functions
 * @{
 */

/**
 * @brief Initializes the DFU host class driver.
 * @param[in] cb: Pointer to the user-supplied callback structure.
 * @param[in] cfg: Pointer to the class configuration. See @ref usbh_dfu_config_t.
 * @return RTK_SUCCESS on success, -RTK_ERR_BADARG if cb/cfg is invalid, -RTK_ERR_NOMEM on allocation failure.
 */
int usbh_dfu_init(const usbh_dfu_cb_t *cb, const usbh_dfu_config_t *cfg);

/**
 * @brief De-initializes the DFU host class driver and frees all resources.
 * @note  Blocking: task context only, not from a class or host callback. Bounded by the step of a
 *        download, upload or abort in progress on another thread, which then returns -RTK_ERR_IO:
 *        at most one control request, USBH_CTRL_XFER_TIMEOUT_MS.
 */
void usbh_dfu_deinit(void);

/**
 * @brief Runs a DFU firmware download (host → device) to its end.
 * @details Confirms dfuIDLE first (recovering a device left in an error or mid-transfer state),
 *          then calls cb->get_block() for every block until it returns 0 (EOF), sending each with
 *          DFU_DNLOAD and polling DFU_GETSTATUS while the device programs it, then sends the
 *          final zero-length DFU_DNLOAD and polls for manifestation. A device in
 *          dfuMANIFEST-WAIT-RESET without bitWillDetach is reset by the host.
 * @note  Blocking: task context only, not from a class or host callback. Bounded by the image size:
 *        per block one DFU_DNLOAD and USBH_DFU_DNLOAD_POLL_BUDGET_MS of DNBUSY polling, then up to
 *        USBH_DFU_MAX_MANIFEST_RETRY manifest polls, each request USBH_CTRL_XFER_TIMEOUT_MS.
 * @return RTK_SUCCESS once the device accepted the image;
 *         -RTK_ERR_BADARG if the device does not support DFU_DNLOAD;
 *         -RTK_ERR_BUSY while another download, upload or abort runs;
 *         -RTK_ERR_IO if no DFU-mode device is attached, it left during the transfer, or a request
 *         failed on the bus;
 *         -RTK_ERR_TIMEOUT if the device stayed busy past the DNBUSY budget or the manifest retries;
 *         RTK_FAIL for a protocol failure (refused request, device error past the retries, bad
 *         get_block() length) or a transfer stopped by @ref usbh_dfu_abort().
 */
int usbh_dfu_download(void);

/**
 * @brief Runs a DFU firmware upload (device → host) to its end.
 * @details Confirms dfuIDLE first, then repeats DFU_UPLOAD and calls cb->recv_block() for every
 *          block received, until the device returns a short (or zero-length) block.
 * @note  Blocking: task context only, not from a class or host callback. Bounded by the image size,
 *        one DFU_UPLOAD per block, each USBH_CTRL_XFER_TIMEOUT_MS.
 * @return As @ref usbh_dfu_download(), -RTK_ERR_BADARG for a device without DFU_UPLOAD; RTK_FAIL also
 *         when recv_block() refuses a block.
 */
int usbh_dfu_upload(void);

/**
 * @brief Sends DFU_ABORT, or stops the download or upload in progress.
 * @details Called from another thread while a download or upload runs, it only asks it to stop: the
 *          transfer sends DFU_ABORT once its current step and any bwPollTimeout the device asked for
 *          (DFU 1.1 6.1.2) are over, and returns RTK_FAIL. Otherwise DFU_ABORT is sent at once.
 * @note  Blocking when no transfer runs: task context only, not from a class or host callback.
 *        Bounded by USBH_CTRL_XFER_TIMEOUT_MS.
 * @return RTK_SUCCESS when asked or sent, -RTK_ERR_IO if no DFU-mode device is attached or a Run-Time
 *         device is being reconfigured, RTK_FAIL if the device refused DFU_ABORT.
 */
int usbh_dfu_abort(void);

/**
 * @brief Get the DFU device's bmAttributes from the functional descriptor.
 * @return bmAttributes byte, or 0 if no device is connected.
 */
u8 usbh_dfu_get_attr(void);

/** @} End of Host_DFU_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_DFU_H */
