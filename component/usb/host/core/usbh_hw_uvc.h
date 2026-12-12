/*
 * Copyright (c) 2025 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_HW_UVC_H
#define USBH_HW_UVC_H

#if CONFIG_SUPPORT_USBH_UVC_HW_DEC

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup USB_Host_API USB Host API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Host_Constants USB Host Constants
 *  @{
 */
/** @defgroup Host_HW_UVC_Constants Host HW UVC Constants
 *  @brief Buffer sizing and error flags of the UVC hardware decoder.
 *  @{
 */

#define USBH_HW_UVC_DEBUG           0U    /**< 1: build usbh_hw_uvc_dump() into the USB host lib (debug only). */

#define USBH_HW_UVC_MAX_BUF_NUM     3     /**< Number of frame buffers rotated per channel. */

#define USBH_HW_UVC_ISOC_MPS        1024  /**< Isochronous IN maximum packet size the decoder expects. */

#define USBH_HW_UVC_CH0_BUF0_OVERSIZE   BIT0  /**< Channel 0 buffer 0: the decoder raised its frame oversize interrupt. */
#define USBH_HW_UVC_CH0_BUF1_OVERSIZE   BIT1  /**< Channel 0 buffer 1: the decoder raised its frame oversize interrupt. */
#define USBH_HW_UVC_CH0_BUF0_HEADER     BIT2  /**< Channel 0 buffer 0 payload header error. */
#define USBH_HW_UVC_CH0_BUF1_HEADER     BIT3  /**< Channel 0 buffer 1 payload header error. */
#define USBH_HW_UVC_CH1_BUF0_OVERSIZE   BIT4  /**< Channel 1 buffer 0: the decoder raised its frame oversize interrupt. */
#define USBH_HW_UVC_CH1_BUF1_OVERSIZE   BIT5  /**< Channel 1 buffer 1: the decoder raised its frame oversize interrupt. */
#define USBH_HW_UVC_CH1_BUF0_HEADER     BIT6  /**< Channel 1 buffer 0 payload header error. */
#define USBH_HW_UVC_CH1_BUF1_HEADER     BIT7  /**< Channel 1 buffer 1 payload header error. */

/* Frame done with FRM_SIZE past the slot's buffer: a different event from the oversize interrupt above,
 * which the decoder raises on its own. Reported through err_cb so both reach the same statistics. */
#define USBH_HW_UVC_CH0_BUF0_FRM_LEN    BIT8  /**< Channel 0 buffer 0: frame done reported a size past the buffer. */
#define USBH_HW_UVC_CH0_BUF1_FRM_LEN    BIT9  /**< Channel 0 buffer 1: frame done reported a size past the buffer. */
#define USBH_HW_UVC_CH1_BUF0_FRM_LEN    BIT10 /**< Channel 1 buffer 0: frame done reported a size past the buffer. */
#define USBH_HW_UVC_CH1_BUF1_FRM_LEN    BIT11 /**< Channel 1 buffer 1: frame done reported a size past the buffer. */

/* The combined CH*_BUF*_DMA_ERR interrupt of a channel (buf_overrun | bus_err, RLE1509 only),
 * reported through err_cb; the per-slot causes stay readable in UVC_BUF_STS. */
#define USBH_HW_UVC_CH0_DMA_ERR         BIT12 /**< Channel 0: buffer overrun or AHB (bus) error behind the decoder. */
#define USBH_HW_UVC_CH1_DMA_ERR         BIT13 /**< Channel 1: buffer overrun or AHB (bus) error behind the decoder. */

/** @} End of Host_HW_UVC_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 *  @{
 */
/** @defgroup Host_HW_UVC_Types Host HW UVC Types
 *  @brief Frame buffer and decoder context types of the UVC hardware decoder.
 *  @{
 */

/** @brief One frame buffer slot of a hardware decoder channel. */
typedef struct {
	u32 buf_start_addr;   /**< Base address of this frame buffer. */
	u32 buf_size;         /**< Size of this frame buffer in bytes. */
} usbh_hw_uvc_decode_buf_t;

/** @brief Hardware UVC decoder channel context. */
typedef struct {
	/**
	 * @brief Called when the HW UVC decoder reports an error condition.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] err: Bitmask of HW UVC error flags (USBH_HW_UVC_CHx_BUFx_OVERSIZE / _HEADER / _FRM_LEN).
	 */
	void (*err_cb)(u32 err);

	__IO u32 frame_done_idx;   /**< Buffer index (0..USBH_HW_UVC_MAX_BUF_NUM-1) of the last completed frame. */
	__IO u32 frame_done_size;  /**< Byte size of the last completed frame. */
	__IO u32 frame_rx_cnt;     /**< Total frames the HW decoder completed (produced). */
	__IO u32 frame_drop_cnt;   /**< Frames dropped: no free buffer to hand off, or larger than their buffer. */
	__IO u32 frame_ovr_cnt;    /**< Frames dropped because the HW had taken their buffer before SW released it. */
	__IO u32 frame_oversize_cnt;   /**< Frames dropped because the HW reported a size past their buffer. */
	__IO u32 frame_oversize_size;  /**< Size the HW reported for the last such frame, in bytes. */

	/* frame hand-off */
	usb_os_sema_t dec_sema;    /**< Frame-done signal: given by the decoder ISR, taken by usbh_uvc_get_frame(). */

	usbh_hw_uvc_decode_buf_t buf[USBH_HW_UVC_MAX_BUF_NUM];  /**< Frame buffer slots rotated by the decoder. */
	__IO u8  buf_locked[USBH_HW_UVC_MAX_BUF_NUM]; /**< 1: buffer held by the app between get_frame() and put_frame(); ISR must not recycle it. */
	__IO u8  slot_ovr[UVC_MAX_BUF_NUM];   /**< 1: the HW took this slot before SW released it; consumed by its next frame done. Indexed by HW slot (2). */
	u8 dev_addr;               /**< Address of the device being decoded. */
	u8 ch;                     /**< Hardware decoder channel index. */
	__IO u8 is_active;         /**< 1 while the channel is streaming; gates the ISR. */
} usbh_hw_uvc_dec_t;

/** @} End of Host_HW_UVC_Types group */
/** @} End of USB_Host_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 *  @{
 */
/** @defgroup Host_HW_UVC_Functions Host HW UVC Functions
 *  @brief Channel lifecycle and frame buffer operations of the UVC hardware decoder.
 *  @{
 */

/**
 * @brief  Initialize a UVC hardware decoder channel.
 * @param  uvc_dec: Decoder channel context.
 * @return RTK_SUCCESS on success, a RTK error code otherwise.
 */
int usbh_hw_uvc_init(usbh_hw_uvc_dec_t *uvc_dec);

/**
 * @brief  Prepare the decoder with the negotiated pipe.
 * @note   Idempotent.
 * @param  uvc_dec: Decoder channel context.
 * @param  pipe: Pipe handle; pipe_num and ep_mps must be valid, i.e. after usbh_pipe_open().
 * @return None
 */
void usbh_hw_uvc_prepare(usbh_hw_uvc_dec_t *uvc_dec, usbh_pipe_t *pipe);

/**
 * @brief  De-initialize a UVC hardware decoder channel.
 * @param  uvc_dec: Decoder channel context.
 * @return None
 */
void usbh_hw_uvc_deinit(usbh_hw_uvc_dec_t *uvc_dec);

/**
 * @brief  Allocate a free UVC hardware decoder channel.
 * @return The allocated decoder channel context, or NULL when none is free.
 */
usbh_hw_uvc_dec_t *usbh_hw_uvc_hc_alloc(void);

/**
 * @brief  Free a UVC hardware decoder channel and release its resources.
 * @param  uvc_dec: Decoder channel context.
 * @return None
 */
void usbh_hw_uvc_hc_free(usbh_hw_uvc_dec_t *uvc_dec);

/**
 * @brief  Start decoding on a channel.
 * @param  uvc_dec: Decoder channel context.
 * @return None
 */
void usbh_hw_uvc_start(usbh_hw_uvc_dec_t *uvc_dec);

/**
 * @brief  Stop decoding on a channel.
 * @param  uvc_dec: Decoder channel context.
 * @return None
 */
void usbh_hw_uvc_stop(usbh_hw_uvc_dec_t *uvc_dec);

/**
 * @brief  Release a buffer previously handed to the application by usbh_uvc_get_frame().
 * @note   Called by the class layer from usbh_uvc_put_frame(). Clears the per-buffer lock
 *         so the ISR may recycle it for hardware capture again.
 * @param  uvc_dec: Decoder channel context.
 * @param  buf_idx: Buffer index to release, 0 to USBH_HW_UVC_MAX_BUF_NUM-1.
 * @return None
 */
void usbh_hw_uvc_buf_free(usbh_hw_uvc_dec_t *uvc_dec, u32 buf_idx);

/**
 * @brief  Clear the hardware-side residual state between two streaming rounds.
 * @note   Called from usbh_uvc_stream_flush(). Discards any frame-done or error status
 *         latched during the previous round and resets the buffer rotation and
 *         last-completion hand-off state. is_active is 0 here, so the ISR is gated.
 * @param  uvc_dec: Decoder channel context.
 * @return None
 */
void usbh_hw_uvc_flush(usbh_hw_uvc_dec_t *uvc_dec);

/**
 * @brief  Register and enable the UVC hardware decoder interrupt.
 * @param  irq_pri: Interrupt priority level.
 * @return None
 */
void usbh_hw_uvc_irq_enable(u8 irq_pri);

/**
 * @brief  Disable and unregister the UVC hardware decoder interrupt.
 * @return None
 */
void usbh_hw_uvc_irq_disable(void);

#if (USBH_HW_UVC_DEBUG == 1)
/**
 * @brief  Dump UVC decoder CMD registers and the bound HC channel registers.
 * @param  dec: Pointer to usbh_hw_uvc_dec_t structure.
 * @return None
 */
void usbh_hw_uvc_dump(usbh_hw_uvc_dec_t *dec);
#endif

/** @} End of Host_HW_UVC_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* CONFIG_SUPPORT_USBH_UVC_HW_DEC */

#endif /* USBH_HW_UVC_H */
