/*
 * Copyright (c) 2025 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef USBH_UAC_H
#define USBH_UAC_H

/* Includes ------------------------------------------------------------------*/

#include "usbh.h"
#include "usb_ch9.h"
#include "usb_uac1.h"
#include "usb_uac2.h"
#include "usb_ring_buf.h"
#include "os_wrapper.h"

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
/** @addtogroup Host_UAC_Constants Host UAC Constants
 * @{
 */

/**
 * @brief UAC debug switch. Set to 1 to enable verbose UAC logging and the
 *        periodic status dump thread; 0 to compile them out.
 */
#define USBH_UAC_DEBUG                  0

/**
 * @brief Playback feedback debug switch. Set to 1 to print, once per second from usbh_uac_playback_queue(),
 *        the feedback packets received/taken/dropped, the last value and the rate the stream runs at.
 */
#define USBH_UAC_FB_DEBUG               0

#define USBH_UAC_TERM_MAX_CNT           8U      /**< Maximum number of Audio Terminals supported */
#define USBH_UAC_FU_MAX_CNT             4U      /**< Maximum number of Feature Units supported */
#define USBH_UAC_MAX_CHANNEL            8U      /**< Maximum number of audio channels supported (e.g., 8 for 7.1 audio) */
#define USBH_UAC_UNIT_MAX_CNT           8U      /**< Maximum number of intermediate Units (Mixer/Selector/Processing/Extension) tracked for topology walks */
#define USBH_UAC_UNIT_SRC_MAX_CNT       4U      /**< Maximum number of bSourceID entries tracked per intermediate Unit */
#define USBH_UAC_TOPO_DEPTH_MAX         8U      /**< Maximum topology hops walked from an Output Terminal back to a Feature Unit */
#define USBH_UAC_CLOCK_MAX_CNT          4U      /**< Maximum number of UAC 2.0 Clock Source/Selector/Multiplier entities tracked */

#define USBH_UAC_ALT_SETTING_MAX        10      /**< Maximum number of Alternate Settings per interface */
#define USBH_UAC_FREQ_FORMAT_MAX        6       /**< Maximum number of discrete sampling frequencies per format */
#define USBH_UAC_FMT_MAX                (USBH_UAC_ALT_SETTING_MAX * USBH_UAC_FREQ_FORMAT_MAX) /**< Maximum number of formats listed per AS interface */

/* Audio stream of the stream parameter of the UAC host API */
#define USBH_UAC_PLAYBACK               0U      /**< Playback stream: host to device, to the speaker, on the ISOC OUT endpoint */
#define USBH_UAC_RECORD                 1U      /**< Record stream: device to host, from the microphone, on the ISOC IN endpoint */

/** @} End of Host_UAC_Constants group */
/** @} End of USB_Host_Constants group */

/* Exported types ------------------------------------------------------------*/

/** @addtogroup USB_Host_Types USB Host Types
 * @{
 */
/** @addtogroup Host_UAC_Types Host UAC Types
 * @{
 */

/* Audio Control */
/**
  * @brief  Audio Terminal Information structure.
  *         Describes an Input Terminal or Output Terminal in the audio function topology.
  */
typedef struct {
	u16 terminal_type; /**< Terminal Type (e.g., 0x0101 USB Streaming, 0x0301 Speaker) */
	u8 terminal_id;    /**< ID of this Terminal */
	u8 source_id;      /**< ID of the entity to which this Terminal is connected */
	u8 is_input;       /**< Direction flag (1: Input Terminal, 0: Output Terminal) */
	u8 clock_id;       /**< UAC 2.0 only: bCSourceID, the Clock Entity this Terminal is clocked by; 0 for UAC 1.0 */
} usbh_uac_term_info_t;

/**
  * @brief  UAC 2.0 Clock Entity (Clock Source/Selector/Multiplier) information.
  *         Kept to walk a Terminal's bCSourceID to the Clock Source that owns the sampling frequency.
  */
typedef struct {
	u8 clock_id;   /**< bClockID of this Clock Entity */
	u8 subtype;    /**< bDescriptorSubtype: Clock Source, Clock Selector or Clock Multiplier */
	u8 source_id;  /**< Selector: baCSourceID(1); Multiplier: bCSourceID; Source: 0 */
	u8 controls;   /**< Source: bmControls (D1..0 Clock Frequency Control); 0 otherwise */
} usbh_uac_clock_info_t;

/**
  * @brief  UAC 1.0 intermediate Unit (Mixer/Selector/Processing/Extension) link information.
  *         Only the ID and the bSourceID list are kept: enough to walk an Output Terminal's
  *         chain back to the Feature Unit that feeds it (UAC1 4.3.2).
  */
typedef struct {
	u8 unit_id;                                 /**< bUnitID of this Unit */
	u8 source_cnt;                              /**< Number of valid entries in source_ids[] */
	u8 source_ids[USBH_UAC_UNIT_SRC_MAX_CNT];   /**< bSourceID list of the entities feeding this Unit */
} usbh_uac_unit_info_t;

/**
  * @brief  Feature Unit (Volume Control) Information structure.
  *         match to the bmaControls layout from UAC1 spec: index 0 is the
  *         Master Channel (logical channel 0); indices 1..num_channels are
  *         per-channel logical channels 1..N.
  * @note   For a UAC 2.0 device each 2-bit control of bmaControls is mapped onto the UAC 1.0 bit
  *         of the same control (USB_UAC1_CONTROL_MUTE, USB_UAC1_CONTROL_VOLUME, ...), set only
  *         when the control is host programmable (11b), so one bitmap serves both versions.
  */
typedef struct {
	u16 bma_controls[1 + USBH_UAC_MAX_CHANNEL]; /**< Bitmap of supported fu_controls logical channels: [0]=master, [1..num_channels]=ch1..N */
	u16 sink_type;         /**< Terminal Type of the sink connected to this Feature Unit (used to classify OUT/IN direction) */
	u8 unit_id;            /**< ID of this Feature Unit */
	u8 source_id;          /**< ID of the source entity connected to this Feature Unit */
	u8 sink_id;            /**< ID of the sink Terminal connected to this Feature Unit */
	u8 num_channels;       /**< Number of logical audio channels (excludes master) */
	u8 control_size;       /**< Size in bytes of each bmaControls field in the descriptor (UAC 1.0: 1 or 2, UAC 2.0: 4) */
} usbh_uac_fu_info_t;

/**
  * @brief  Audio Control (AC) Interface Aggregated Information.
  *         Contains the topology of all Terminals and Feature Units within the AC interface.
  */
typedef struct {
	usbh_uac_fu_info_t fu_controls[USBH_UAC_FU_MAX_CNT];     /**< Parsed Feature Units, indexed 0..volume_ctrl_count-1 */
	usbh_uac_term_info_t terminals[USBH_UAC_TERM_MAX_CNT];   /**< Parsed Terminals, indexed 0..terminal_count-1 */
	usbh_uac_unit_info_t units[USBH_UAC_UNIT_MAX_CNT];       /**< Parsed intermediate Units, indexed 0..unit_count-1 */
	usbh_uac_clock_info_t clocks[USBH_UAC_CLOCK_MAX_CNT];    /**< UAC 2.0 Clock Entities, indexed 0..clock_count-1 */

	u8 volume_ctrl_count; /**< Number of valid entries in fu_controls[] */
	u8 terminal_count;    /**< Number of valid entries in terminals[] */
	u8 unit_count;        /**< Number of valid entries in units[] */
	u8 clock_count;       /**< Number of valid entries in clocks[] */

	u8 in_best_idx;       /**< Index into fu_controls[] for the best IN/Record Feature Unit; (u8)-1 if none */
	u8 out_best_idx;      /**< Index into fu_controls[] for the best OUT/Playback Feature Unit; (u8)-1 if none */

	u8 ac_itf_idx;        /**< Interface number of the Audio Control interface (used as wIndex in control requests) */
} usbh_uac_ac_itf_info_t;

/**
  * @brief  Audio Buffer and Transmission Control Block.
  *         Manages ring buffers, synchronization, and isochronous packet sizing.
  */
typedef struct {
	rtos_sema_t isoc_sema;             /**< Semaphore signaled when a ring buffer slot becomes available */

	/* Sampling Frequency and Packet Size Calculations */
	u32 sample_freq;       /**< Current sampling frequency in Hz (e.g., 48000) */
	u32 sample_rem;        /**< Remainder of (sample_freq % pkt_per_second), used for fractional packet sizing */
	u32 sample_accum;      /**< Accumulated remainder across frames; when >= pkt_per_second, one extra sample is added */
	u32 last_sample_accum; /**< Saved accumulator value after the last committed packet, restored on ring-buffer full */

	/* Playback feedback (UAC1 4.6.2.2), OUT only: rates in 16.16 samples per packet */
	u32 fb_min;            /**< Lowest feedback accepted; 0 when the alt setting has no feedback endpoint */
	u32 fb_max;            /**< Highest feedback accepted; 0 when the alt setting has no feedback endpoint */
	__IO u32 fb_rate;      /**< Samples per packet from the last valid feedback, written by the ISR; 0 until one arrives */
	u32 fb_step;           /**< fb_rate latched when a packet starts, so a packet staged across writes keeps its size */
#if USBH_UAC_FB_DEBUG
	__IO u32 fb_rx_cnt;    /**< Feedback packets received, counted by the ISR */
	__IO u32 fb_ok_cnt;    /**< Feedback values taken */
	__IO u32 fb_raw;       /**< Last feedback packet as received, little endian */
	__IO u32 fb_raw_len;   /**< Length of the last feedback packet */
	u32 fb_log_ms;         /**< Time of the last feedback log */
	u32 fb_log_bytes;      /**< Bytes queued by usbh_uac_playback_queue() since the last feedback log */
#endif

#if USBH_UAC_DEBUG
	__IO u32 last_xfer_len;      /**< Length of the last completed IN transfer (used to detect ZLP) */
	u32 xfer_start_cnt;          /**< Isochronous transfer submit counter */
	u32 xfer_done_cnt;           /**< Isochronous transfer completion counter */
	u32 xfer_buf_empty_cnt;      /**< Ring buffer underrun counter (OUT: no data to send, the stream paused) */
	u32 xfer_buf_err_cnt;        /**< Transfer error counter */
#endif

	u16 packet_rate;         /**< Number of USB packets per second (max: 8000 for HS ISOC) */
	u16 frame_bytes;         /**< Bytes of one sample frame on the bus (channels * bSubframeSize) */

	__IO u16 written;        /**< Bytes accumulated in ring_buf_partial_write_buf for the current packet under construction */
	__IO u16 mps;            /**< Endpoint Maximum Packet Size in bytes */
	__IO u16 node_size;      /**< Ring buffer node size in bytes, i.e. the largest packet a node can hold.
	                              Equals mps for a single-transaction endpoint and the full packet size for a
	                              high-bandwidth one (USB 2.0 5.6.3), so it is what the read path must reserve
	                              room for rather than mps */

	usb_ring_buf_t ring_buf; /**< Ring buffer of the isochronous data */

	__IO u8 sema_valid;         /**< 1 when isoc_sema has been created and is safe to use */
	__IO u8 wait_sema;          /**< 1 while a write/read thread is blocked on isoc_sema (used for safe teardown) */
	__IO u8 next_xfer;          /**< 1 to allow isochronous transfers; cleared by stop_playback/stop_record */
	__IO u8 xfer_busy;          /**< Owner of the data xfer of this direction: 0 none bound, 1 a task is starting it, 2 its
	                                 completion keeps it going. Changed under the USB critical section only */
	__IO u8 fb_busy;            /**< OUT only: same as xfer_busy for the feedback xfer */

	u8 frame_cnt;               /**< Ring buffer depth in frames; set from cfg->isoc_out/in_frm_cnt before ep_buf_ctrl_init */
} usbh_uac_buf_ctrl_t;

/**
  * @brief  Volume range of one Feature Unit channel, read at attach.
  */
typedef struct {
	s16 vol_min;     /**< Minimum volume supported by the device, in 1/256 dB steps */
	s16 vol_max;     /**< Maximum volume supported by the device, in 1/256 dB steps */
	u8  range_valid; /**< 1 once vol_min/vol_max have been successfully read at attach */
} usbh_uac_volume_info_t;

/**
  * @brief  Audio Format Configuration Descriptor Information.
  */
typedef struct {
	u32 freq[USBH_UAC_FREQ_FORMAT_MAX]; /**< Supported discrete sampling frequencies in Hz */
	u8 bit_width;                       /**< Bit resolution per sample (e.g., 16, 24, 32) */
	u8 channels;                        /**< Number of audio channels */
	u8 freq_cnt;                        /**< Number of valid entries in freq[] */
	u8 freq_continuous;                 /**< 1 when bSamFreqType==0: freq[0]/freq[1] are the lower/upper bounds of a continuous range */
	u8 subframe_size;                   /**< Bytes one sample occupies on the bus (bSubframeSize), e.g. 4 for 24-bit audio in a 32-bit container */
} usbh_uac_format_cfg_t;

/**
  * @brief  Audio Streaming (AS) Interface Alternate Setting Information.
  */
typedef struct {
	usbh_uac_format_cfg_t format_info; /**< Audio format details for this alternate setting */
	usbh_ep_desc_t ep_desc;            /**< Isochronous endpoint descriptor for this alternate setting (byte-packed) */
	usbh_ep_desc_t fb_ep_desc;         /**< Feedback endpoint of an asynchronous playback data endpoint; bEndpointAddress 0 when none */
	u8 fb_refresh;                     /**< bRefresh of the feedback endpoint: a new value every 2^bRefresh ms (UAC1 4.6.2.1) */
	u8 alt_setting;                    /**< USB Alternate Setting number as reported in the descriptor */
	u8 freq_ctrl_supported;            /**< 1 if the CS AS endpoint descriptor's bmAttributes advertises Sampling Frequency Control */
} usbh_uac_as_itf_alt_info_t;

/**
  * @brief  Generic Audio Format Structure (Used for API interaction).
  */
typedef struct {
	u32 sampling_freq;     /**< Sampling frequency in Hz; the lower bound when freq_continuous is 1 */
	u32 sampling_freq_max; /**< Upper bound in Hz when freq_continuous is 1, equal to sampling_freq otherwise */
	u8 bit_width;          /**< Bit depth per sample */
	u8 ch_cnt;             /**< Channel count */
	u8 subframe_size;      /**< Bytes one sample occupies in the PCM stream, may exceed bit_width / 8 (Audio Formats 1.0 2.2.5) */
	/**
	 * @brief 1 when the alternate setting declares a continuous range (bSamFreqType == 0, Audio
	 *        Formats 1.0 2.2.5): every rate in [sampling_freq, sampling_freq_max] is supported and
	 *        the range takes one entry. 0 for one discrete rate.
	 */
	u8 freq_continuous;
} usbh_uac_audio_fmt_t;

/**
  * @brief  Audio Streaming (AS) Interface Aggregated Information.
  *         Manages all Alternate Settings and formats for a specific AS interface.
  */
typedef struct {
	u16 packet_size_small;                /**< Bytes per packet when the sample accumulator does not overflow */
	u16 packet_size_large;                /**< Bytes per packet when the sample accumulator overflows (one extra sample) */

	usbh_uac_as_itf_alt_info_t itf_array[USBH_UAC_ALT_SETTING_MAX]; /**< Valid alternate settings (Alt 0 skipped; index 0 = Alt 1) */
	usbh_pipe_t pipe;                     /**< USB pipe for this AS interface */
	usbh_pipe_t fb_pipe;                  /**< Feedback pipe of the active alternate setting, pipe_num 0 when not open */

	u8 as_itf_num;                        /**< USB interface number of this AS interface */
	u8 terminal_link;                     /**< UAC 2.0 only: bTerminalLink of the AS General descriptor */
	u8 clock_id;                          /**< UAC 2.0 only: Clock Source clocking this interface, 0 when not resolved */
	u8 clock_freq_ctrl;                   /**< UAC 2.0 only: 1 when the Clock Source frequency is host programmable */

	u8 alt_setting_cnt;                   /**< Number of valid entries in itf_array[] */
	u8 fmt_array_cnt;                     /**< Number of entries in fmt_array[] */

	u8 choose_alt_idx;                    /**< Index into itf_array[] for the currently active alternate setting */

	usbh_uac_audio_fmt_t fmt_array[USBH_UAC_FMT_MAX]; /**< Flattened list of all supported audio formats */
} usbh_uac_as_itf_info_t;

/**
  * @brief  UAC User Callback Interface.
  */
typedef struct {
	int (*init)(void);                    /**< Called once when the UAC driver is initialized */
	void (*deinit)(void);                 /**< Called once when the UAC driver is de-initialized */
	void (*attached)(void);               /**< Called when a UAC device is enumerated and pipes are opened */
	void (*detached)(void);               /**< Called when a UAC device is removed */
	void (*setup)(void);                  /**< Called once the class setup (volume range scan, AS interfaces at alt 0) is done */
} usbh_uac_cb_t;

/**
 * @brief Configuration for the UAC host class.
 * @details Carries every UAC host option: how deep each direction's ISOC ring buffer is, which
 *          also selects whether that direction is supported at all. Host-global parameters
 *          (speed, FIFO depths, main task stack and priority, ISR priority) live in
 *          @ref usbh_config_t instead.
 * @note  The structure is stored by pointer, not copied, so it shall remain valid until
 *        @ref usbh_uac_deinit.
 * @note  Unlike most configuration fields in this stack, 0 here does NOT mean "take the
 *        default": it disables that direction. At least one of the two shall be non-zero.
 */
typedef struct {
	u8 isoc_in_frm_cnt;    /**< Ring buffer depth in frames for the IN/record path; 0 disables record. */
	u8 isoc_out_frm_cnt;   /**< Ring buffer depth in frames for the OUT/playback path; 0 disables playback. */
} usbh_uac_config_t;

typedef struct {
	usbh_uac_as_itf_info_t *as_itf;      /**< AS interface bound for this direction; NULL when the device offers none or it is detached */
	usbh_uac_as_itf_info_t *as_itf_mem;  /**< Storage as_itf binds to: allocated in usbh_uac_init() when the direction is enabled
	                                          and freed only in usbh_uac_deinit(), so a pointer taken from it stays valid across detach */
	u8 *xfer_buf;                        /**< DMA-safe buffer of xfer */
	usbh_xfer_t xfer;                    /**< Core-driven ISOC data transfer, one service interval per submit */
	usbh_uac_buf_ctrl_t buf_ctrl;        /**< Isochronous buffer and packet-size control */

	usbh_uac_volume_info_t volume_info[1 + USBH_UAC_MAX_CHANNEL]; /**< Volume info per channel: [0]=master, [1..N]=per-channel */
} usbh_uac_channel_t;

/**
  * @brief  Main UAC Host Class Driver Handle.
  */
typedef struct {
	const usbh_uac_cb_t *cb;/**< User callback structure registered via usbh_uac_init */
	usb_host_t *host;                     /**< Pointer to the USB host handle, saved at attach */
	u8 *audio_ctrl_buf;                   /**< Shared buffer for all USB control transfer payloads */
	u8 *ring_buf_partial_write_buf;       /**< Staging buffer that accumulates partial writes until a full packet is ready */
	u8 *fb_buf;                           /**< DMA buffer of the playback feedback packet */

	/* Control operation: one sync control sequence at a time, run by the caller thread */
	rtos_mutex_t alt_set_mutex;           /**< Serializes the sync control APIs (set_format, set/get volume and mute) and owns
	                                           audio_ctrl_buf while one runs; detach() takes it to unbind the device */
	u8 ip_version;                        /**< AC interface bInterfaceProtocol of the attached device: USB_UAC_IP_VERSION_1 or _2 */

	/* Channels and topology */
	usbh_uac_channel_t isoc_out;          /**< OUT channel state (Playback/Speaker) */
	usbh_uac_channel_t isoc_in;           /**< IN channel state (Record/Microphone) */
	usbh_xfer_t fb_xfer;                  /**< Core-driven ISOC transfer of the playback feedback endpoint, on fb_buf */
	usbh_uac_ac_itf_info_t ac_isoc_desc;  /**< Audio Control interface topology (Feature Units + Terminals) */

#if USBH_UAC_DEBUG
	rtos_task_t dump_status_task;         /**< Handle for the periodic status-dump debug task. */
	u8 dump_status_task_alive;            /**< 1 while the status-dump debug task is running */
	u8 dump_status_task_exit;             /**< Set to 0 to signal the status-dump debug task to exit */
#endif
} usbh_uac_t;

/** @} End of Host_UAC_Types group */
/** @} End of USB_Host_Types group */

/* Exported macros -----------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/** @addtogroup USB_Host_Functions USB Host Functions
 * @{
 */
/** @addtogroup Host_UAC_Functions Host UAC Functions
 * @{
 */

/**
  * @brief  Initialize the UAC Class Driver.
  * @param  cb: Pointer to the user callback structure.
  * @param  cfg: Pointer to the class configuration. See @ref usbh_uac_config_t.
  * @return 0 on success, non-zero on failure.
  */
int usbh_uac_init(const usbh_uac_cb_t *cb, const usbh_uac_config_t *cfg);

/**
  * @brief  De-initialize the UAC Class Driver and release resources.
  * @note   Blocking: task context only, not from a class or host callback. No upper bound: waits for the host task
  *         to leave the class, see @ref usbh_class_unregister().
  */
void usbh_uac_deinit(void);

/**
  * @brief  Check if UAC supports playback (speaker output).
  * @return true if playback is supported, false otherwise.
  */
bool usbh_uac_is_playback_supported(void);

/**
  * @brief  Check if UAC supports recording (microphone input).
  * @return true if recording is supported, false otherwise.
  */
bool usbh_uac_is_record_supported(void);

/**
  * @brief  Configure the UAC Audio Format.
  *         Finds the matching Alternate Setting and sends the SET_INTERFACE request, then
  *         SET_CUR(sampling frequency) when the device has the control.
  * @note   Blocking: task context only, not from a class or host callback. The control requests run in the caller
  *         thread, each bounded by USBH_CTRL_XFER_TIMEOUT_MS.
  * @note   An asynchronous playback endpoint with a feedback endpoint (UAC1 4.6.2) has its feedback
  *         polled while playing, and usbh_uac_playback_queue() then sizes each packet by the device rate.
  * @param  stream:        Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  channels:      Number of channels.
  * @param  bit_width:     Bit width.
  * @param  sampling_freq: Sampling frequency in Hz.
  * @return 0 on success, non-zero on failure.
  */
int usbh_uac_set_format(u8 stream, u8 channels, u8 bit_width, u32 sampling_freq);

/**
  * @brief  Get the list of audio formats supported by the connected device.
  * @note   The array stays addressable until usbh_uac_deinit(), but its content describes the
  *         device only until the detached callback; stop using it from then on.
  *         A discrete alternate setting takes one entry per rate; a continuous one takes a single
  *         entry with freq_continuous set, see @ref usbh_uac_audio_fmt_t, and any rate within its
  *         range can be passed to @ref usbh_uac_set_format. Use @ref usbh_uac_is_sampling_freq_supported
  *         to check a rate against an entry of either kind.
  * @param  stream:  Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  fmt_cnt: Pointer to store the number of formats found.
  * @return Pointer to the array of supported formats, NULL if the stream is not available.
  */
const usbh_uac_audio_fmt_t *usbh_uac_get_formats(u8 stream, u8 *fmt_cnt);

/**
  * @brief  Check whether one audio format entry supports a sampling frequency.
  * @param  fmt: Entry returned by @ref usbh_uac_get_formats.
  * @param  sampling_freq: Sampling frequency in Hz.
  * @return true if the rate is the discrete rate of the entry, or within its continuous range; false otherwise.
  */
bool usbh_uac_is_sampling_freq_supported(const usbh_uac_audio_fmt_t *fmt, u32 sampling_freq);

/**
  * @brief  Calculate the frame size (in bytes) of an audio stream based on its current format.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @return Frame size in bytes.
  */
u32 usbh_uac_get_frame_size(u8 stream);

/**
  * @brief  Synchronously read the current mute state from the device.
  *         Issues a GET_CUR(MUTE) on the selected channel in the caller thread and blocks until
  *         the response arrives or the 5 s control timeout of the host core elapses.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by USBH_CTRL_XFER_TIMEOUT_MS.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  ch:     Channel index (0 = master, 1..N = individual channels).
  * @param  mute:   Output pointer that receives the device's mute state.
  * @return 0 on success, non-zero on failure.
  */
int usbh_uac_get_mute(u8 stream, u8 ch, u8 *mute);

/**
  * @brief  Set the mute state.
  * @note   Blocking: task context only, not from a class or host callback. One SET_CUR(MUTE) per channel runs in
  *         the caller thread, each bounded by USBH_CTRL_XFER_TIMEOUT_MS; the first failure ends the sequence.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  mute:   1 to mute, 0 to unmute.
  * @return 0 on success, non-zero on failure.
  */
int usbh_uac_set_mute(u8 stream, u8 mute);

/**
  * @brief  Synchronously read the current volume from the device.
  *         Issues a GET_CUR(VOLUME) on the selected channel in the caller thread and blocks until
  *         the response arrives or the 5 s control timeout of the host core elapses. The min/max
  *         range is returned from the cache populated at attach time.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by USBH_CTRL_XFER_TIMEOUT_MS.
  * @param  stream:  Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  ch:      Channel index (0 = master, 1..N = individual channels).
  * @param  volume:  Output pointer that receives the current volume in raw dB units.
  * @param  vol_min: Output pointer for minimum volume; may be NULL.
  * @param  vol_max: Output pointer for maximum volume; may be NULL.
  * @return 0 on success, non-zero on failure.
  */
int usbh_uac_get_volume(u8 stream, u8 ch, s16 *volume, s16 *vol_min, s16 *vol_max);

/**
  * @brief  Synchronously read the current volume from the device as a percentage, the scale of
  *         @ref usbh_uac_set_volume.
  * @details Reads the first channel with a Volume control and a valid range, the master first, and maps the raw
  *          dB value onto its cached range, rounded: a value @ref usbh_uac_set_volume wrote reads back as the same
  *          percentage. Use it to step the volume from what the device holds, not from a value assumed at attach:
  *          a device keeps its own volume across an attach.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by USBH_CTRL_XFER_TIMEOUT_MS.
  * @param  stream:  Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  percent: Output pointer that receives the volume percentage, 0-100.
  * @return RTK_SUCCESS on success, -RTK_ERR_BADARG on invalid arguments or without a Volume control with a valid
  *         range, otherwise the error of @ref usbh_uac_get_volume.
  */
int usbh_uac_get_volume_percent(u8 stream, u8 *percent);

/**
  * @brief  Set the volume level percentage.
  * @note   A channel whose volume range could not be read at attach is skipped with a warning.
  * @note   Blocking: task context only, not from a class or host callback. One SET_CUR(VOLUME) per channel runs in
  *         the caller thread, each bounded by USBH_CTRL_XFER_TIMEOUT_MS; the first failure ends the sequence.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  volume: Volume level (0-100).
  * @return 0 on success, non-zero on failure.
  */
int usbh_uac_set_volume(u8 stream, u8 volume);

/**
  * @brief  Get the parsed Feature Unit info of an audio stream. The returned struct exposes bma_controls[0..num_channels]
  *         (mirroring the UAC1 bmaControls layout: index 0 = master,
  *         indices 1..num_channels = per-channel), so callers can iterate
  *         uniformly and filter against any UAC1 control bit
  *         (USB_UAC1_CONTROL_VOLUME, USB_UAC1_CONTROL_MUTE, ...).
  *         set_volume() and set_mute() walk this same structure, so callers
  *         can reuse the iteration pattern to verify exactly what was written.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @return Pointer to the FU info, or NULL if the device has no Feature
  *         Unit on this stream. Valid until the device is detached.
  */
const usbh_uac_fu_info_t *usbh_uac_get_volume_ctrl_info(u8 stream);

/**
  * @brief  Start the audio playback process.
  *         Opens the playback stream: ISOC OUT transfers start once usbh_uac_playback_queue() queues data and pause
  *         while the ring buffer is empty; the feedback endpoint, if any, is polled meanwhile.
  */
void usbh_uac_playback_start(void);

/**
  * @brief  Stop the audio playback process.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by the ISOC transfer in flight.
  */
void usbh_uac_playback_stop(void);

/**
  * @brief  Queue playback (ISOC OUT) PCM data to the playback ring, sent to the device.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by timeout_ms, see below.
  * @note   Single producer: call it from one thread at a time.
  * @param  buffer: Pointer to the PCM data buffer.
  * @param  size: Size of data to queue (in bytes), at most 0x7FFFFFFF.
  * @param  timeout_ms: Maximum wait in milliseconds each time the buffer is full; 0 for
  *         non-blocking. The call returns once all data is queued, or when no space frees
  *         up within timeout_ms, so it may block longer than timeout_ms while playback progresses.
  * @return > 0: bytes queued, less than size when the buffer stayed full or the stream ended midway;
  *         0: the stream runs but the buffer stayed full, nothing was queued;
  *         -RTK_ERR_BADARG: invalid argument or no playback interface;
  *         -RTK_ERR_BUSY: playback is not started;
  *         -RTK_ERR_IO: the device is not connected.
  */
int usbh_uac_playback_queue(const u8 *buffer, u32 size, u32 timeout_ms);

/**
  * @brief  Start the audio capture process (microphone recording).
  *         Starts the ISOC IN transfers, which fill the record ring dequeued by usbh_uac_record_dequeue().
  */
void usbh_uac_record_start(void);

/**
  * @brief  Stop the audio capture process.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by the ISOC transfer in flight.
  */
void usbh_uac_record_stop(void);

/**
  * @brief  Dequeue record (ISOC IN) PCM data the device sent, from the record ring.
  * @note   Blocking: task context only, not from a class or host callback. Bounded by timeout_ms.
  * @note   Single consumer: call it from one thread at a time.
  * @param  buffer: Pointer to the buffer that receives the PCM data.
  * @param  size: Size of the buffer (in bytes).
  * @param  timeout_ms: Total budget in milliseconds this call may spend waiting for data, not a
  *                      per-packet allowance; 0 for non-blocking. May return fewer than @p size
  *                      bytes when the budget runs out.
  * @return > 0: bytes dequeued;
  *         0: the stream runs but no data arrived within timeout_ms;
  *         -RTK_ERR_BADARG: invalid argument or no record interface;
  *         -RTK_ERR_BUSY: capture is not started;
  *         -RTK_ERR_IO: the device is not connected.
  */
int usbh_uac_record_dequeue(u8 *buffer, u32 size, u32 timeout_ms);

/** @} End of Host_UAC_Functions group */
/** @} End of USB_Host_Functions group */

/** @} End of USB_Host_API group */

#ifdef __cplusplus
}
#endif

#endif /* USBH_UAC_H */
