/*
 * Copyright (c) 2025 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBD_UAC_H
#define USBD_UAC_H

/* Includes ------------------------------------------------------------------*/

#include "usbd.h"
#include "usb_ring_buf.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @addtogroup USB_Device_API USB Device API
 *  @{
 */

/* Exported defines ----------------------------------------------------------*/

/** @addtogroup USB_Device_Constants USB Device Constants
 * @{
 */
/** @addtogroup Device_UAC_Constants Device UAC Constants
 * @{
 */

#define USBD_UAC_DEBUG              0    /**< Enable/Disable UAC debug feature. */

/**
 * @brief SOF-to-data desync threshold before the OUT ISR helper starts appending
 *        ZLP filler nodes. Prevents readers from stalling when the host silences
 *        the ISOC stream (e.g. switching tracks).
 */
#define USBD_UAC_PLAYBACK_FILLER_THRESHOLD   3U

#if USBD_UAC_DEBUG && (USBD_TP_TRACE_DEBUG == 0)
#error "Please set USBD_TP_TRACE_DEBUG in usbd.h"
#endif

/* Defaults applied when the matching @ref usbd_uac_config_t field is left 0. */
#define USBD_UAC_DEFAULT_PLAYBACK_BUF_COUNT    20U    /**< Default playback ring buffer slot count. */
#define USBD_UAC_DEFAULT_RECORD_BUF_COUNT  20U    /**< Default record ring buffer slot count. */
#ifdef CONFIG_SUPPORT_USB_FS_ONLY
#define USBD_UAC_BUFFER_COUNT_MAX          255U   /**< Largest playback_buf_count / record_buf_count: full speed uses 1 node per slot. */
#else
#define USBD_UAC_BUFFER_COUNT_MAX          31U    /**< Largest UAC 2.0 playback_buf_count / record_buf_count: high speed uses 8 nodes per slot. */
#endif
/* Volume range reported to the host, two's complement 1/256 dB (Ref UAC 1.0 5.2.2.4.3.2 / UAC 2.0
 * 5.2.5.7.2), the defaults of the Linux UAC gadget: -100 dB to 0 dB in 1 dB steps. The class scales
 * the PCM by 10^(dB/20), 0 dB keeps the data as is. */
#define USBD_UAC_DEFAULT_VOLUME_MIN  0x9C00U /**< Default minimum volume, -100 dB. */
#define USBD_UAC_DEFAULT_VOLUME_MAX  0x0000U /**< Default maximum volume, 0 dB. */
#define USBD_UAC_DEFAULT_VOLUME      0x0000U /**< Default initial volume, 0 dB. */
#define USBD_UAC_VOLUME_RES          0x0100U /**< Volume resolution reported to the host, 1 dB. */
#define USBD_UAC_VOLUME_SILENCE      0x8000U /**< wVolume / wCUR of -inf dB, Ref UAC 1.0 5.2.2.4.3.2 / UAC 2.0 5.2.5.7.2. */
#define USBD_UAC_GAIN_UNITY          0x40000000U /**< Q30 gain of 0 dB, refer to @ref usbd_uac_playback_get_gain. */

/* Uac Endpoint parameters */
/* Audio channel count */
#define USBD_UAC_CHANNEL_COUNT_1    1U /**< Audio 1 channel count. */
#define USBD_UAC_CHANNEL_COUNT_2    2U /**< Audio 2 channel count. */
#define USBD_UAC_CHANNEL_COUNT_4    4U /**< Audio 4 channel count. */
#define USBD_UAC_CHANNEL_COUNT_6    6U /**< Audio 6 channel count. */
#define USBD_UAC_CHANNEL_COUNT_8    8U /**< Audio 8 channel count. */

/* Audio byte width */
#define USBD_UAC_BYTE_WIDTH_2       2U /**< Audio 2 bytes width. */
#define USBD_UAC_BYTE_WIDTH_3       3U /**< Audio 3 bytes width. */
/* amebasmart itself cannot play 32-bit audio data */
#define USBD_UAC_BYTE_WIDTH_4       4U /**< Audio 4 bytes width. */

/* Sampling frequency */
#define USBD_UAC_SAMPLING_FREQ_8K   8000U   /**< Audio 8000 sample frequency. */
#define USBD_UAC_SAMPLING_FREQ_16K  16000U  /**< Audio 16000 sample frequency. */
#define USBD_UAC_SAMPLING_FREQ_32K  32000U  /**< Audio 32000 sample frequency. */
#define USBD_UAC_SAMPLING_FREQ_44K  44100U  /**< Audio 44100 sample frequency. */
#define USBD_UAC_SAMPLING_FREQ_48K  48000U  /**< Audio 48000 sample frequency. */
#define USBD_UAC_SAMPLING_FREQ_96K  96000U  /**< Audio 96000 sample frequency. */
#define USBD_UAC_SAMPLING_FREQ_192K 192000U /**< Audio 192000 sample frequency. */

/* Stream formats selected in menuconfig (CONFIG USB > UAC). The descriptors declare them at build
 * time and the ISOC rings are sized for them once, so they are plain integers usable in #if. */

/* Playback: one alt setting per channel count from 2 up to this value */
#if defined(CONFIG_USBD_UAC_PLAYBACK_CH_8)
#define USBD_UAC_PLAYBACK_MAX_CHANNEL_COUNT  USBD_UAC_CHANNEL_COUNT_8 /**< Playback max channel count. */
#elif defined(CONFIG_USBD_UAC_PLAYBACK_CH_6)
#define USBD_UAC_PLAYBACK_MAX_CHANNEL_COUNT  USBD_UAC_CHANNEL_COUNT_6 /**< Playback max channel count. */
#elif defined(CONFIG_USBD_UAC_PLAYBACK_CH_4)
#define USBD_UAC_PLAYBACK_MAX_CHANNEL_COUNT  USBD_UAC_CHANNEL_COUNT_4 /**< Playback max channel count. */
#else
#define USBD_UAC_PLAYBACK_MAX_CHANNEL_COUNT  USBD_UAC_CHANNEL_COUNT_2 /**< Playback max channel count. */
#endif

/* Playback byte width, shared by every alt setting */
#if defined(CONFIG_USBD_UAC_PLAYBACK_BIT_32)
#define USBD_UAC_PLAYBACK_BYTE_WIDTH         USBD_UAC_BYTE_WIDTH_4 /**< Playback byte width. */
#elif defined(CONFIG_USBD_UAC_PLAYBACK_BIT_24)
#define USBD_UAC_PLAYBACK_BYTE_WIDTH         USBD_UAC_BYTE_WIDTH_3 /**< Playback byte width. */
#else
#define USBD_UAC_PLAYBACK_BYTE_WIDTH         USBD_UAC_BYTE_WIDTH_2 /**< Playback byte width. */
#endif

/* Playback highest sampling frequency, UAC 2.0 only: UAC 1.0 declares 44.1 and 48 kHz */
#if defined(CONFIG_USBD_UAC2) && defined(CONFIG_USBD_UAC_PLAYBACK_FREQ_192K)
#define USBD_UAC_PLAYBACK_MAX_SAMPLING_FREQ  USBD_UAC_SAMPLING_FREQ_192K /**< Playback max sampling frequency. */
#elif defined(CONFIG_USBD_UAC2) && defined(CONFIG_USBD_UAC_PLAYBACK_FREQ_96K)
#define USBD_UAC_PLAYBACK_MAX_SAMPLING_FREQ  USBD_UAC_SAMPLING_FREQ_96K /**< Playback max sampling frequency. */
#else
#define USBD_UAC_PLAYBACK_MAX_SAMPLING_FREQ  USBD_UAC_SAMPLING_FREQ_48K /**< Playback max sampling frequency. */
#endif

#ifdef CONFIG_USBD_UAC_RECORD
/* Record (microphone): the single format the mic reports */
#if defined(CONFIG_USBD_UAC_RECORD_CH_1)
#define USBD_UAC_RECORD_CHANNEL_COUNT    USBD_UAC_CHANNEL_COUNT_1 /**< Record channel count. */
#else
#define USBD_UAC_RECORD_CHANNEL_COUNT    USBD_UAC_CHANNEL_COUNT_2 /**< Record channel count. */
#endif

#if defined(CONFIG_USBD_UAC_RECORD_BIT_32)
#define USBD_UAC_RECORD_BYTE_WIDTH       USBD_UAC_BYTE_WIDTH_4 /**< Record byte width. */
#elif defined(CONFIG_USBD_UAC_RECORD_BIT_24)
#define USBD_UAC_RECORD_BYTE_WIDTH       USBD_UAC_BYTE_WIDTH_3 /**< Record byte width. */
#else
#define USBD_UAC_RECORD_BYTE_WIDTH       USBD_UAC_BYTE_WIDTH_2 /**< Record byte width. */
#endif

#if defined(CONFIG_USBD_UAC_RECORD_FREQ_8K)
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_8K /**< Record sampling frequency. */
#elif defined(CONFIG_USBD_UAC_RECORD_FREQ_32K)
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_32K /**< Record sampling frequency. */
#elif defined(CONFIG_USBD_UAC_RECORD_FREQ_44P1K)
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_44K /**< Record sampling frequency. */
#elif defined(CONFIG_USBD_UAC_RECORD_FREQ_48K)
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_48K /**< Record sampling frequency. */
#elif defined(CONFIG_USBD_UAC_RECORD_FREQ_96K)
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_96K /**< Record sampling frequency. */
#elif defined(CONFIG_USBD_UAC_RECORD_FREQ_192K)
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_192K /**< Record sampling frequency. */
#else
#define USBD_UAC_RECORD_SAMPLING_FREQ    USBD_UAC_SAMPLING_FREQ_16K /**< Record sampling frequency. */
#endif
#endif /* CONFIG_USBD_UAC_RECORD */

/*
 * ISOC IN endpoint budget. The record (microphone) stream and the playback feedback (asynchronous
 * playback, CONFIG_USBD_UAC_PLAYBACK_FEEDBACK) each take one ISOC IN endpoint. A SoC with a shared
 * DFIFO (CONFIG_SUPPORT_USB_SHARED_DFIFO: RTL8730E, RTL8721Dx) has only EP1/EP3/EP5 usable as IN
 * and a single periodic TxFIFO, so it supports one ISOC IN endpoint at most: enable either the
 * record or the playback feedback there, not both. A SoC with dedicated TxFIFOs (RTL8721F,
 * RLE1509) supports both, each IN endpoint then needs a TxFIFO of its own, refer to
 * usbd_config_t::ptx_fifo_depth. An application combining UAC with other classes shall count its
 * IN endpoints, the ISOC IN ones in particular, against the limits of the SoC.
 * The feedback is sent from the SOF interrupt once per ms: set USBD_SOF_INTR in
 * usbd_config_t::ext_intr_enable when CONFIG_USBD_UAC_PLAYBACK_FEEDBACK is on.
 */
#if defined(CONFIG_USBD_UAC_RECORD) && defined(CONFIG_USBD_UAC_PLAYBACK_FEEDBACK) && defined(CONFIG_SUPPORT_USB_SHARED_DFIFO)
#error "UAC: this SoC (shared DFIFO, e.g. RTL8730E/RTL8721Dx) supports one ISOC IN endpoint only, but the record (microphone) and the playback feedback are both ISOC IN. Under CONFIG USB > UAC enable only one of 'Enable record (microphone)' and 'Enable playback feedback endpoint'"
#endif

#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
/* Ref USB 2.0 5.12.4.2: the feedback value is the number of audio frames per (micro)frame */
#define USBD_UAC_PLAYBACK_FEEDBACK_FRACTION_BITS 16U  /**< Fraction bits of the value returned by usbd_uac_cb_t::get_playback_feedback. */
#endif

/** @} End of Device_UAC_Constants group */
/** @} End of USB_Device_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Device_Types USB Device Types
 * @{
 */
/** @addtogroup Device_UAC_Types Device UAC Types
 * @{
 */

/**
 * @brief Configuration for the UAC class.
 * @details Carries the endpoint allocation, which the top-level application owns, the ISOC buffer
 *          sizing and the class-control ranges. Used by both standalone and composite modes.
 *          Device-global parameters (VID/PID, strings, power attributes) live in @ref usbd_dev_info_t instead.
 * @note  The structure is stored by pointer, not copied, so it shall remain valid until
 *        @ref usbd_uac_deinit.
 * @note  The stream formats are baked into the `const` descriptor tables at build time from the
 *        menuconfig formats: the playback ones the host selects from, refer to `USBD_UAC_PLAYBACK_MAX_CHANNEL_COUNT`,
 *        `USBD_UAC_PLAYBACK_BYTE_WIDTH` and `USBD_UAC_PLAYBACK_MAX_SAMPLING_FREQ`, and with CONFIG_USBD_UAC_RECORD the
 *        single record one, refer to `USBD_UAC_RECORD_CHANNEL_COUNT`, `USBD_UAC_RECORD_BYTE_WIDTH` and
 *        `USBD_UAC_RECORD_SAMPLING_FREQ`. The host reports the playback format it selected through
 *        @ref usbd_uac_cb_t::format_changed.
 */
typedef struct {
	const char *itf_str;     /**< iInterface string of the audio control interface, NULL for none. */
	u16 volume_min;          /**< Minimum volume reported to the host, 1/256 dB, 0 uses @ref USBD_UAC_DEFAULT_VOLUME_MIN.
	                              min <= max and max - min a multiple of @ref USBD_UAC_VOLUME_RES, init fails
	                              otherwise; min == max is a fixed volume. A SET_CUR outside the range is set
	                              to the nearest limit. */
	u16 volume_max;          /**< Maximum volume reported to the host, 1/256 dB, 0 uses @ref USBD_UAC_DEFAULT_VOLUME_MAX.
	                              A volume above 0 dB plays as 0 dB, the PCM is not amplified. */
	u16 volume_default;      /**< Initial volume, 1/256 dB, 0 uses @ref USBD_UAC_DEFAULT_VOLUME, limited to the range. */
	u8 mute_default;         /**< Initial mute state (0: unmuted, 1: muted). */
	u8 playback_ep_addr;         /**< Playback ISOC OUT endpoint address. */
	u8 record_ep_addr;       /**< Record ISOC IN endpoint address, CONFIG_USBD_UAC_RECORD only. */
	u8 playback_feedback_ep_addr; /**< Playback feedback ISOC IN endpoint address, CONFIG_USBD_UAC_PLAYBACK_FEEDBACK only.
	                              A shared DFIFO SoC builds it without the record, so both may use the same IN
	                              endpoint number there; a dedicated TxFIFO SoC needs a distinct one with its
	                              own TxFIFO, refer to the ISOC IN endpoint budget above. */
	u8 playback_buf_count;       /**< Playback ring buffer slot count in ms, 0 uses @ref USBD_UAC_DEFAULT_PLAYBACK_BUF_COUNT.
	                              UAC 2.0: at most @ref USBD_UAC_BUFFER_COUNT_MAX, init fails otherwise. */
	u8 record_buf_count;     /**< Record ring buffer slot count in ms, 0 uses @ref USBD_UAC_DEFAULT_RECORD_BUF_COUNT.
	                              CONFIG_USBD_UAC_RECORD only. UAC 2.0: at most @ref USBD_UAC_BUFFER_COUNT_MAX, init fails otherwise. */
} usbd_uac_config_t;

typedef struct {

	/**
	 * @brief Called when the UAC class driver initialization for application resource setup.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*init)(void);

	/**
	 * @brief Called when the UAC device is de-initialized for resource cleanup.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*deinit)(void);

	/**
	 * @brief Called to handle class-specific SETUP requests.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] req: Pointer to the setup request packet. For a device-to-host request with a
	 *            data stage, buf holds at least wLength bytes and wLength never exceeds the
	 *            host's: write at most wLength bytes.
	 * @param[out] buf: Pointer to a buffer for data stage of control transfers.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*setup)(usb_setup_req_t *req, u8 *buf);

	/**
	 * @brief Called when the UAC class driver initialization for application resource setup.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @return 0 on success, non-zero on failure.
	 */
	int (*set_config)(void);

	/**
	 * @brief Called when USB attach status changes for application to support hot-plug events.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] old_status: The previous attach status.
	 * @param[in] status: The new attach status.
	 */
	void (*status_changed)(u8 old_status, u8 status);

	/**
	 * @brief Called when the UAC class driver initialization for application resource setup.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] mute: Mute value, 0 unmute, 1 mute
	 */
	void (*mute_changed)(u8 mute);

	/**
	 * @brief Called when the UAC class driver initialization for application resource setup.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] volume: Position of the volume in the reported dB range, 0 (minimum) to 100 (maximum). It is
	 *            not the volume slider of the host, which maps its position to dB by its own curve: show
	 *            @ref usbd_uac_playback_get_volume instead. The class applies the dB volume itself, refer to
	 *            @ref usbd_uac_playback_get_gain.
	 */
	void (*volume_changed)(u8 volume);

	/**
	 * @brief Called when the audio format changed in the UAC class driver.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @param[in] sampling_freq: New sample frequency.
	 * @param[in] channel_count: New channel count. such as 2,4,6,8...
	 * @param[in] byte_width: New byte width, such as 1,2,3,4.
	 */
	void (*format_changed)(u32 sampling_freq, u8 channel_count, u8 byte_width);

	/**
	 * @brief Called when the SOF interrupt occurs in the UAC class driver.
	 * @note   This function is called within an interrupt service routine (ISR) context;
	 *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 */

	void (*sof)(void);

	/**
	 * @brief Called to get the playback feedback value, CONFIG_USBD_UAC_PLAYBACK_FEEDBACK only.
	 * @details Ref USB 2.0 5.12.4.2: the host adjusts the rate it sends playback frames at to the
	 *          value, so that the device clock paces the stream. Return the frames the device
	 *          consumes per ms in 16.16 fixed point, e.g. (48 << 16) at 48 kHz, raised when the
	 *          playback ring runs low and lowered when it fills up. The class converts it to the
	 *          10.14 per frame (Full Speed) or 16.16 per microframe (High Speed) wire format.
	 *          NULL sends the nominal value of the current sampling frequency.
	 * @note   This function is called within an interrupt service routine (ISR) context, once per
	 *         ms while the playback streaming setting is selected; time-consuming operations
	 *         (e.g., `malloc`, `rtos_sema_take`) are not permitted.
	 * @return Feedback value, frames per ms in 16.16 fixed point.
	 */
	u32(*get_playback_feedback)(void);
} usbd_uac_cb_t;

/* One ISOC stream, playback (ISOC OUT) or record (ISOC IN): its ring of packets, the DMA buffer of
   the packet in flight and the gates between the ISR and the task APIs */
typedef struct {
	u8 *dma_buf;                 /**< DMA buffer of one packet, allocated by usbd_uac_init(). */
	rtos_sema_t sema;            /**< Wakes the reader blocked in usbd_uac_playback_dequeue(). */

	/*
	 * Underrun filler: sof_count counts SOF frames while streaming is on, data_count is bumped
	 * by every real packet and by every appended filler. When sof_count - data_count >=
	 * USBD_UAC_PLAYBACK_FILLER_THRESHOLD a filler node is synthesised so consumers do not stall.
	 */
	__IO u32 sof_count;
	__IO u32 data_count;
	__IO u32 packet_count;       /**< Real packets received. */

#if USBD_UAC_DEBUG
	__IO u32 filler_count;           /**< Filler nodes inserted from the SOF path. */
	__IO u32 overwrite_count;        /**< OUT ISR forced head-drop due to full ring. */
	__IO u32 filler_overwrite_count; /**< SOF filler forced head-drop due to full ring. */
	__IO u32 timeout_count;          /**< Inter-packet gap exceeded expected step. */
	u32 last_packet_time_us;         /**< Timestamp of the previous packet, for gap check. */
#endif

	usb_ring_buf_t ring;  /**< Ring of ISOC packets. */

	u16 last_packet_len;         /**< Last packet length, used to size an appended filler. */
	u16 max_packet_size;         /**< Ring node size, the MPS of the stream. */

	u8 ring_node_count;          /**< Ring node count. */
	u8 binterval;                /**< bInterval the ring is paced at. */
	u8 sema_valid;               /**< sema created. */
	__IO u8 read_wait_sema;      /**< The reader waits on sema. */
	__IO u8 streaming;           /**< Stream started, refer to usbd_uac_playback_start() / usbd_uac_record_start(). */
	__IO u8 is_closing;          /**< Set by the stream teardown: usbd_uac_playback_dequeue() (playback) or
	                                  usbd_uac_record_queue() (record) rejects new callers.
	                                  Written under the USB critical section. */
	__IO u8 user_count;          /**< Number of tasks inside those APIs on this stream; the teardown
	                                  waits for it to drop to 0. Updated under the USB critical section. */
} usbd_uac_stream_t;

/* Record packetizer: splits the PCM stream the application submits into one packet per bInterval
   of the nominal size, refer to usbd_uac_record_queue() */
typedef struct {
	u8 *buf;            /**< One packet being assembled, max_packet_size bytes. */
	u32 rate_rem;       /**< sampling_freq % packets_per_second. */
	u32 acc;            /**< Fractional frame accumulator, in 1/packets_per_second frames. */
	u16 packets_per_second; /**< Refer to usbd_uac_get_packets_per_second(). */
	u16 base_len;       /**< Nominal packet length in bytes, without the fractional frame. */
	u16 fill;           /**< Bytes already in buf. */
	u16 target;         /**< Length of the packet being assembled. */
	u8 frame_len;       /**< Bytes per audio frame: channel_count * byte_width. */
	__IO u8 restart;    /**< Set by the ISR or the task APIs, consumed by the single producer in
	                         usbd_uac_record_queue(): only it touches buf/fill/target while streaming. */
} usbd_uac_record_packetizer_t;

/** @} End of Device_UAC_Types group */
/** @} End of USB_Device_Types group */

/**
 * @brief Structure representing the UAC device instance.
 */
typedef struct {
	const usbd_uac_config_t *cfg;      /**< Pointer to the class configuration (set by init). */
	const usbd_uac_cb_t *cb;           /**< Pointer to the user-defined callback structure. */
	usb_dev_t *dev;                    /**< Pointer to the USB device instance. */

	/* Class and EP0 state */
	u8 ctrl_req_pending;               /**< 1 if ctrl_req is waiting for its EP0 OUT data stage. */
	u8 from_composite;                 /**< Flag indicating if part of a composite device. */
	u8 itf_base;                        /**< First interface number of this class; 0 in standalone mode
	                                        unless the composite framework rebases it via
	                                        set_itf_base(). */
	u8 itf_str_idx;         /**< Audio control interface iInterface string index from
	                                        usbd_add_str(), 0 for none. */
	__IO u8 is_configured;             /**< 1 from a successful set_config() to clear_config(), written under
	                                        the USB critical section. The task APIs arm an EP only while it is
	                                        set, tested under the same lock. */
	u8 sof_count;                      /**< High Speed SOFs since the last ms: UAC 1.0 packet period, UAC 2.0 feedback period. */
	usb_setup_req_t ctrl_req;          /**< Stores the current control request. */

	/* Playback (ISOC OUT) */
	u32 playback_sampling_freq;            /**< Current playback (headphone) sample frequency. */
	u16 playback_volume;                   /**< Current playback volume. */
	u8 playback_byte_width;                /**< Current playback byte width. */
	u8 playback_channel_count;             /**< Current playback channel count. */
	u8 playback_alt_setting;               /**< Current alternate setting of the headphone AS interface. */
	u8 playback_mute;                      /**< Current playback mute value. */
	usbd_uac_stream_t playback_stream;     /**< Playback stream. */
	usbd_ep_t playback_ep;                 /**< ISOC OUT endpoint. */
#ifdef CONFIG_USBD_UAC_PLAYBACK_FEEDBACK
	u8 *playback_feedback_buf;             /**< DMA buffer of the feedback packet, allocated by usbd_uac_init(). */
	usbd_ep_t playback_feedback_ep;        /**< Feedback ISOC IN endpoint. */
#endif

	/* Record (ISOC IN) */
	u32 record_sampling_freq;          /**< Current record (microphone) sample frequency. */
	u16 record_volume;                 /**< Current record volume. */
	u8 record_alt_setting;             /**< Current alternate setting of the microphone AS interface. */
	u8 record_mute;                    /**< Current record mute value. */
#ifdef CONFIG_USBD_UAC_RECORD
	usbd_uac_record_packetizer_t record_packetizer; /**< Cuts the record PCM into packets. */
#endif
	usbd_uac_stream_t record_stream;   /**< Record stream. */
	usbd_ep_t record_ep;               /**< ISOC IN endpoint. */

#if USBD_UAC_DEBUG
	u32 read_data_len;                 /**< Total bytes read by usbd_uac_playback_dequeue(). */
	__IO u8 dump_thread_running;       /**< Audio dump thread running flag. */
#endif
} usbd_uac_dev_t;

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Device_Functions USB Device Functions
 * @{
 */
/** @addtogroup Device_UAC_Functions Device UAC Functions
 * @{
 */

/**
 * @brief Initializes class driver as a standalone device.
 * @param[in] cb: Pointer to the user-defined callback structure.
 * @param[in] cfg: Pointer to endpoint address configuration, or NULL for defaults.
 * @return 0 on success, non-zero on failure.
 */
int usbd_uac_init(const usbd_uac_cb_t *cb, const usbd_uac_config_t *cfg);

#ifdef CONFIG_USBD_COMPOSITE
/**
 * @brief Initializes class driver as part of a composite device.
 * @param[in] cb: Pointer to the user-defined callback structure.
 * @param[in] cfg: Pointer to endpoint address configuration, or NULL for defaults.
 * @return 0 on success, non-zero on failure.
 */
int usbd_composite_uac_init(const usbd_uac_cb_t *cb, const usbd_uac_config_t *cfg);
#endif

/**
  * @brief  DeInitialize UAC device
  * @note   Call it in task context, without holding the USB critical section, and never from a
  *         task that calls usbd_uac_playback_dequeue() or usbd_uac_record_queue(): it waits, without a bound,
  *         for every task inside them to leave before the ring buffers are released, so such a
  *         task calling it would wait for itself. Stop them first (usbd_uac_playback_stop() /
  *         usbd_uac_record_stop() or an application lock held across the loop), as the examples
  *         do. Never delete a task while it is inside usbd_uac_playback_dequeue() or usbd_uac_record_queue():
  *         it would never leave, and this call would wait forever, reporting it once per second.
  *         Same rule for usbd_uac_playback_start() and usbd_uac_record_start().
  * @note  Composite mode: call it after @ref usbd_composite_deinit. Before that the class is
  *        still reachable from the USB ISR, so the call returns at once and releases nothing.
  * @return None. This is a teardown path: apart from the composite case above, the class is always
  *         unregistered and every resource it owns released, nothing for the caller to recover from.
  */
void usbd_uac_deinit(void);

/**
  * @brief  Start the record (ISOC IN) stream
  * @details Sizes the record ring and packetizer for the connection speed, then lets
  *          @ref usbd_uac_record_queue queue data. The ring is only reallocated when the speed changed.
  * @note   Task context only, same rules as @ref usbd_uac_deinit.
  * @retval 0 on success, -RTK_ERR_IO before the host configured the device or without
  *         CONFIG_USBD_UAC_RECORD, else non-zero on failure.
  */
int usbd_uac_record_start(void);

/**
  * @brief  Stop the record (ISOC IN) stream
  * @note   Task context only, same rules as @ref usbd_uac_deinit.
  */
void usbd_uac_record_stop(void);

/**
  * @brief  Queue record (ISOC IN) PCM data for transmission to the host.
  * @details The stream is cut into one packet per bInterval of the nominal size for the record
  *          format: per ms for UAC 1.0, per microframe for UAC 2.0 at High Speed. The class adds
  *          one audio frame now and then when the rate is not a multiple of the packet rate
  *          (e.g. 44.1kHz), ref UAC 2.0 2.3.1.1. Any length is accepted, typically 1ms of audio per
  *          call: nothing is truncated, and a tail shorter than a packet is kept for the next call.
  *          Never blocks: when the ring is full the oldest packet is dropped, so a live stream
  *          keeps its latency.
  * @note   Task context only, from a single producer task, same rules as @ref usbd_uac_deinit.
  *         Pass whole audio frames (channel_count * byte_width bytes) so that packets stay frame aligned.
  * @param[in] buf: pointer to the PCM data.
  * @param[in] len: length of the data in bytes, at most 0x7FFFFFFF.
  * @retval len: every byte was taken (0 for len 0);
  *         -RTK_ERR_BADARG: NULL buf with a non-zero len, or len above 0x7FFFFFFF;
  *         -RTK_ERR_IO: not enumerated, the host does not stream the record interface, the class is
  *         being de-initialized, or a build without CONFIG_USBD_UAC_RECORD. Nothing is queued then.
  */
int usbd_uac_record_queue(const u8 *buf, u32 len);

/**
  * @brief  Start the playback (ISOC OUT) stream
  * @details Sizes the playback ring for the connection speed and arms the ISOC OUT endpoint. The ring
  *          fits every format the descriptors declare, so it is allocated by the first call after
  *          enumeration and only reallocated when the speed changed: a format switch requested by
  *          the host never reallocates it. Call it again after each @ref usbd_uac_cb_t::format_changed.
  * @note   Task context only, same rules as @ref usbd_uac_deinit.
  * @retval 0 on success, -RTK_ERR_IO before the host configured the device, else non-zero on failure.
  */
int usbd_uac_playback_start(void);

/**
  * @brief  Stop the playback (ISOC OUT) stream
  * @note   Task context only, same rules as @ref usbd_uac_deinit.
  */
void usbd_uac_playback_stop(void);

/**
  * @brief  Dequeue playback (ISOC OUT) PCM data the host sent, from the playback ring.
  * @note   Task context only, from a single consumer task, same rules as @ref usbd_uac_deinit.
  * @param[out] buffer: Buffer that receives the PCM data.
  * @param[in]  size: Size of the buffer in bytes.
  * @param[in]  timeout_ms: Time to wait for data, 0 not to wait.
  * @param[out] zero_packet_bitmap: Bitmap of the zero-length filler packets in this dequeue: bit N is set when the
  *                            N-th packet copied out was a ZLP inserted by the SOF underrun handler.
  *                            May be NULL if the caller does not care.
  * @retval Bytes dequeued, 0 when no data arrived within timeout_ms.
  */
u32 usbd_uac_playback_dequeue(u8 *buffer, u32 size, u32 timeout_ms, u32 *zero_packet_bitmap);

/**
  * @brief  Apply the playback mute and volume the host set to PCM dequeued by @ref usbd_uac_playback_dequeue, in place
  * @details Ref UAC 1.0 5.2.2.4.3 / UAC 2.0 5.2.5.7: the host mutes and sets the volume through the
  *          Feature Unit and keeps streaming, the device applies them. Muted data is zeroed, otherwise
  *          each sample is scaled by the gain of the volume, 10^(dB/20), refer to
  *          @ref usbd_uac_playback_get_gain. The record path is handled by @ref usbd_uac_record_queue itself.
  *          A player with its own gain stage, e.g. an AudioTrack of the mixer, uses
  *          @ref usbd_uac_playback_get_gain instead.
  * @note   Task context. Call it on the data as dequeued, before the data is played.
  * @param[in,out] buf: PCM data in the playback byte width the host selected.
  * @param[in] len: length of the data in bytes.
  */
void usbd_uac_playback_apply_ctrl(u8 *buf, u32 len);

/**
  * @brief  Get the playback gain the host set through the Feature Unit mute and volume
  * @details The amplitude gain @ref usbd_uac_playback_apply_ctrl scales the data by, 10^(dB/20) of the
  *          volume in Q30, for a player that applies it itself, e.g.
  *          AudioTrack_SetVolume(track, gain / (float)USBD_UAC_GAIN_UNITY, gain / (float)USBD_UAC_GAIN_UNITY).
  * @retval 0 when muted or at -inf dB, @ref USBD_UAC_GAIN_UNITY at 0 dB.
  */
u32 usbd_uac_playback_get_gain(void);

/**
  * @brief  Get the playback volume the host set through the Feature Unit
  * @details The dB value the host sent, limited to the reported range, the one quantity the host and the
  *          device agree on: a host slider in percent maps to dB by a curve of the host, e.g. the audio
  *          tapered curve of Windows, so its percent differs from any percent of the device.
  * @retval Volume in 1/256 dB, @ref USBD_UAC_VOLUME_SILENCE (as s16) for -inf dB. The mute is separate.
  */
s16 usbd_uac_playback_get_volume(void);

/**
  * @brief  Get the number of packets queued in the playback ring, not dequeued yet
  * @retval Packet count
  */
u32  usbd_uac_playback_get_queued_frames(void);

/**
  * @brief  Get the duration of the audio queued in the playback ring, not dequeued yet
  * @retval Duration in us, the packet count times bInterval
  */
u32  usbd_uac_playback_get_queued_time_us(void);

/** @} End of Device_UAC_Functions group */
/** @} End of USB_Device_Functions group */

/** @} End of USB_Device_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBD_UAC_H */
