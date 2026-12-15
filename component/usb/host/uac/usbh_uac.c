/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include "usbh_uac.h"

/* Private defines -----------------------------------------------------------*/

#define USBH_UAC_WAIT_SLICE_MS                      5
/* EP0 data of every class request issued here: the UAC2 sampling frequency RANGE of
   USBH_UAC2_FREQ_RANGE_LEN bytes is the largest. A D2H request reserves whole EP0 packets as
   its DMA window, refer to usb_get_dma_len(), so the buffer holds two maximum EP0 packets */
#define USBH_UAC_AUDIO_CTRL_BUF_MAX_LEN             (2U * USB_MAX_EP0_SIZE)
#define USBH_UAC_FU_IDX_NONE                        0xFFU  /* No feature unit picked for a direction */
#define USBH_UAC_ISOC_BUF_LENGTH                    1024U
#define USBH_UAC_RW_LEN_MAX                         0x7FFFFFFFU /**< Largest size usbh_uac_record_dequeue()/usbh_uac_playback_queue() can report in an int */
#define USBH_UAC_SAMPLING_FREQ_CONTROL              0x100U
#define USBH_UAC_BIT_TO_BYTE                        8U
#define USBH_UAC_ONE_KHZ                            1000U
#define USBH_UAC_HS_MICROFRAMES_PER_MS              8U    /**< 1 ms = 8 HS microframes */
#define USBH_UAC_LEGACY_FS_SIZE_RATIO_MIN           4U    /**< wMaxPacketSize/compliant-size ratio that flags a legacy FS-style bInterval on a HS bus */
/* Minimum bLength needed to safely read each AS class-specific descriptor's fields */
#define USBH_UAC_FORMAT_TYPE_I_FIXED_LEN            (8U)  /**< fixed fields before tSamFreq[] */
#define USBH_UAC_SUBFRAME_SIZE_MAX                  (4U)  /**< bSubframeSize is 1..4 bytes, Ref Audio Formats 1.0 2.2.5 */
#define USBH_UAC_SAM_FREQ_ENTRY_SIZE                (3U)  /**< bytes per tSamFreq entry */
#define USBH_UAC_SAM_FREQ_CONTINUOUS                (0U)  /**< bSamFreqType == 0 : continuous range (tLower/tUpperSamFreq) */
#define USBH_UAC_SAM_FREQ_RANGE_CNT                 (2U)  /**< tLowerSamFreq + tUpperSamFreq entries */
#define USBH_UAC_CS_EP_FIXED_LEN                    (4U)  /**< enough to read bmAttributes */
#define USBH_UAC_FU_FIXED_LEN                       (7U)  /**< Feature Unit bytes besides bmaControls: 6 header + iFeature */
#define USBH_UAC_FU_BMA_OFFSET                      (6U)  /**< Feature Unit offset of bmaControls(0) */
/* Playback feedback, Ref UAC1 4.6.2 and USB 2.0 5.12.4.2 */
#define USBH_UAC_EP_REFRESH_OFFSET                  (7U)  /**< bRefresh of a 9-byte audio endpoint descriptor */
#define USBH_UAC_EP_SYNCH_ADDR_OFFSET               (8U)  /**< bSynchAddress of a 9-byte audio endpoint descriptor */
#define USBH_UAC_EP_SYNC_ASYNC                      (1U)  /**< bmAttributes D3..2: asynchronous */
#define USBH_UAC_EP_USAGE_FEEDBACK                  (1U)  /**< bmAttributes D5..4: feedback endpoint */
#define USBH_UAC_FB_BUF_LEN                         64U   /**< Feedback DMA buffer, also the largest feedback wMaxPacketSize taken */
#define USBH_UAC_FB_FS_LEN                          3U    /**< FS feedback: 10.14 in 3 bytes; HS: 16.16 in 4 */
#define USBH_UAC_FB_FS_SHIFT                        2U    /**< 10.14 to 16.16 */
#define USBH_UAC_FB_FRAC_BITS                       16U   /**< Feedback rates are kept in 16.16 samples */
#define USBH_UAC_FB_FRAC_MASK                       0xFFFFU
#define USBH_UAC_FB_TOLERANCE_SHIFT                 3U    /**< Take a feedback within 1/8 of the nominal rate */
#define USBH_UAC_FB_REFRESH_MAX                     9U    /**< bRefresh is 1..9, a period of 2^bRefresh ms */
/* Owner of the core-driven xfer of a stream, see usbh_uac_xfer_kick() */
#define USBH_UAC_XFER_IDLE                          0U    /**< No xfer bound, a task may start the stream */
#define USBH_UAC_XFER_KICK                          1U    /**< A task is starting the stream */
#define USBH_UAC_XFER_ISR                           2U    /**< The completion keeps the stream going */
#define USBH_UAC_EP_USAGE_IMPLICIT_FB               (2U)  /**< bmAttributes D5..4: implicit feedback data endpoint */
/* UAC 2.0 descriptor fields, Ref UAC2 4.7.2 and 4.9.2, Audio Formats 2.0 2.3.1.6 */
#define USBH_UAC2_IT_CLOCK_OFFSET                   (7U)  /**< bCSourceID of an Input Terminal */
#define USBH_UAC2_OT_CLOCK_OFFSET                   (8U)  /**< bCSourceID of an Output Terminal */
#define USBH_UAC2_CLK_SEL_LEN_MIN                   (6U)  /**< Clock Selector up to baCSourceID(1) */
#define USBH_UAC2_CLK_MUL_LEN                       (7U)  /**< Clock Multiplier descriptor */
#define USBH_UAC2_CLK_FREQ_CTRL_MASK                (0x03U) /**< Clock Source bmControls D1..0: Clock Frequency Control */
#define USBH_UAC2_EFFECT_SOURCE_OFFSET              (6U)  /**< bSourceID of an Effect Unit */
#define USBH_UAC2_SRC_SOURCE_OFFSET                 (4U)  /**< bSourceID of a Sampling Rate Converter */
#define USBH_UAC2_FU_FIXED_LEN                      (6U)  /**< Feature Unit bytes besides bmaControls: 5 header + iFeature */
#define USBH_UAC2_FU_BMA_OFFSET                     (5U)  /**< Feature Unit offset of bmaControls(0) */
#define USBH_UAC2_FU_CONTROL_SIZE                   (4U)  /**< Each bmaControls entry is a 4-byte bitmap */
#define USBH_UAC2_FU_CONTROL_CNT                    (15U) /**< Mute..Overflow, 2 bits each in D29..0 */
#define USBH_UAC2_CTRL_PROGRAMMABLE                 (0x03U) /**< 11b: the control is host programmable */
#define USBH_UAC2_AS_NR_CHANNELS_OFFSET             (10U) /**< bNrChannels of the AS General descriptor */
#define USBH_UAC2_FMT_SUBSLOT_OFFSET                (4U)  /**< bSubslotSize of the Type I Format descriptor */
#define USBH_UAC2_FMT_BIT_RES_OFFSET                (5U)  /**< bBitResolution of the Type I Format descriptor */
#define USBH_UAC2_RANGE_HEADER_LEN                  (2U)  /**< wNumSubRanges of a RANGE parameter block */
#define USBH_UAC2_FREQ_SUBRANGE_LEN                 (12U) /**< dMIN/dMAX/dRES of a layout 3 subrange */
#define USBH_UAC2_FREQ_RANGE_LEN                    (USBH_UAC2_RANGE_HEADER_LEN + (USBH_UAC_FREQ_FORMAT_MAX * USBH_UAC2_FREQ_SUBRANGE_LEN))
#define USBH_UAC2_FREQ_CUR_LEN                      (4U)  /**< dCUR of the Sampling Frequency Control */
#define USBH_UAC2_VOL_RANGE_LEN                     (8U)  /**< wNumSubRanges and the first wMIN/wMAX/wRES */
#if USBH_UAC_FB_DEBUG
#define USBH_UAC_FB_LOG_INTERVAL_MS                 1000U
#endif
#if USBH_UAC_DEBUG
#define USBH_UAC_DEBUG_LOOP_TIME      1000
#endif

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

#define USBH_LE16(addr)                             (((u16)(addr)[0]) | ((u16)(((u32)(addr)[1]) << 8)))
#define USBH_UAC_FREQ(freq)                         (((u32)(freq)[0]) | (((u32)(freq)[1]) << 8) | (((u32)(freq)[2]) << 16))
#define USBH_LE32(addr)                             (USBH_UAC_FREQ(addr) | (((u32)(addr)[3]) << 24))
#define USBH_UAC_IS_V2(uac)                         ((uac)->ip_version == USB_UAC_IP_VERSION_2)

/* Private function prototypes -----------------------------------------------*/

static int usbh_uac_attach(usb_host_t *host);
static void usbh_uac_detach(usb_host_t *host);
static int usbh_uac_setup(usb_host_t *host);
static int usbh_uac2_get_freq(usb_host_t *host, usbh_uac_as_itf_info_t *as_itf);
static void usbh_uac_isoc_out_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_uac_isoc_in_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_uac_feedback_done(usb_host_t *host, usbh_xfer_t *xfer);
static void usbh_uac_feedback_received(const usbh_uac_as_itf_info_t *as_itf, const usbh_xfer_t *xfer);
static void usbh_uac_deinit_pipe(u8 stream);
static void usbh_uac_deinit_all_pipe(void);
static void usbh_uac_release_dev(void);
static void usbh_uac_free_resources(void);
static int usbh_uac_parse_itf_desc(usb_host_t *host);
static int usbh_uac_parse_ac(usbh_itf_t *ac_itf);
static int usbh_uac_parse_as(usbh_itf_t *as_itf);
static bool usbh_uac_dev_is_configured(const usb_host_t *host);
static int usbh_uac_usb_status_check(void);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "UAC";

/* USB UAC device identification */
static const usbh_dev_id_t uac_devs[] = {
	{
		.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS,
		.bInterfaceClass = USB_UAC_CLASS_CODE,
		.bInterfaceSubClass = USB_UAC_SUBCLASS_AUDIOSTREAMING,
	},
	{
	},
};

/* USB Class Driver */
static const usbh_class_driver_t usbh_uac_driver = {
	.id_table = uac_devs,
	.attach = usbh_uac_attach,
	.detach = usbh_uac_detach,
	.setup = usbh_uac_setup,
};

static usbh_uac_t usbh_uac;

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Tell whether the device of the class is configured, Ref USB 2.0 9.1.1.5
  * @note   True from setup() on, not only once the core marks the device ready: usbh_uac_cb_t::setup runs
  *         inside setup(), and the application starts its requests from there.
  * @param  host: Host handle, NULL with no device
  * @retval true if the device is configured, being set up or set up
  */
static bool usbh_uac_dev_is_configured(const usb_host_t *host)
{
	return (host != NULL) && (usbh_dev_is_ready(host) || (usbh_dev_get_state(host) == USBH_STATE_ATTACH));
}

/**
  * @brief  Check whether the USB host connection is ready.
  * @retval RTK_SUCCESS if the device is configured, -RTK_ERR_BUSY otherwise.
  */
static int usbh_uac_usb_status_check(void)
{
	/* Read once: a detach in the host task on another core may clear it */
	if (usbh_uac_dev_is_configured(usbh_uac.host)) {
		return RTK_SUCCESS;
	}

	return -RTK_ERR_BUSY;
}

#if USBH_UAC_DEBUG
/**
  * @brief  Print all alternate settings of an audio streaming interface for debugging.
  * @param  as_info: Pointer to the AS interface info structure.
  * @retval void
  */
static void usbh_uac_dump_as_desc(usbh_uac_as_itf_info_t *as_info)
{
	usbh_uac_as_itf_alt_info_t *as_alt_info = NULL;
	usbh_uac_format_cfg_t *fmt = NULL;
	usbh_ep_desc_t *audio_ep = NULL;
	int i, k;
	if (as_info == NULL) {
		return;
	}

	for (i = 0; i < as_info->alt_setting_cnt; i ++) {
		as_alt_info = &(as_info->itf_array[i]);
		RTK_LOGS(TAG, RTK_LOG_INFO, "Intf=%d alts %d\n", as_info->as_itf_num, as_alt_info->alt_setting);
		fmt = &(as_alt_info->format_info);
		audio_ep = &(as_alt_info->ep_desc);
		RTK_LOGS(TAG, RTK_LOG_INFO, "Ep%02x MPS %d %d\n", audio_ep->bEndpointAddress, audio_ep->wMaxPacketSize, audio_ep->bInterval);

		RTK_LOGS(TAG, RTK_LOG_INFO, "Ch %d byte %d freqcnt %d\n", fmt->channels, fmt->bit_width, fmt->freq_cnt);
		if (fmt->freq_continuous != 0U) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "\t\tFre:%d-%dhz\n", fmt->freq[0], fmt->freq[1]);
		} else {
			for (k = 0; k < fmt->freq_cnt; k++) {
				RTK_LOGS(TAG, RTK_LOG_INFO, "\t\tFre:%dhz\n", fmt->freq[k]);
			}
		}
	}
}

/**
  * @brief  Log current UAC TX/RX buffer states, transfer counters, and ISR timing metrics.
  * @retval void
  */
static void usbh_uac_status_dump(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_channel_t *uac_channel = NULL;
	usbh_uac_buf_ctrl_t *buf_ctrl = NULL;

	if (usbh_uac_usb_status_check() == RTK_SUCCESS) {
		if (uac->isoc_out.as_itf != NULL) {
			uac_channel = &(uac->isoc_out);
			buf_ctrl = &(uac_channel->buf_ctrl);
			RTK_LOGS(NOTAG, RTK_LOG_INFO, "UAC TX:%d-%d-%d-%d/xfer=%d-%d %d-%d\n",
					 buf_ctrl->ring_buf.capacity, usb_ring_buf_get_count(&(buf_ctrl->ring_buf)),
					 buf_ctrl->next_xfer, buf_ctrl->xfer_busy,
					 buf_ctrl->xfer_start_cnt, buf_ctrl->xfer_done_cnt,
					 buf_ctrl->xfer_buf_empty_cnt, buf_ctrl->xfer_buf_err_cnt);
		}
		if (uac->isoc_in.as_itf != NULL) {
			uac_channel = &(uac->isoc_in);
			buf_ctrl = &(uac_channel->buf_ctrl);
			RTK_LOGS(NOTAG, RTK_LOG_INFO, "RX %d-%d-%d-%d/xfer=%d-%d-%d %d\n",
					 buf_ctrl->ring_buf.capacity, usb_ring_buf_get_count(&(buf_ctrl->ring_buf)),
					 buf_ctrl->next_xfer, buf_ctrl->xfer_busy,
					 buf_ctrl->xfer_start_cnt, buf_ctrl->xfer_done_cnt, buf_ctrl->last_xfer_len,
					 buf_ctrl->xfer_buf_err_cnt);
		}

#if USBH_TP_TRACE_DEBUG
		if (uac->host != NULL) {
			usb_host_t *host = uac->host;

			RTK_LOGS(NOTAG, RTK_LOG_INFO, "IsrC %u-%u/isrT %u-%u\n\n",
					 (u32)host->isr_process_time_max, (u32)host->isr_process_time,
					 (u32)host->isr_enter_period_max, (u32)host->isr_enter_period);
		}
#endif

	}
}

/**
  * @brief  Periodic debug thread that calls status_dump every USBH_UAC_DEBUG_LOOP_TIME ms.
  * @param  param: Unused.
  * @retval void
  */
static void usbh_uac_status_dump_thread(void *param)
{
	UNUSED(param);
	usbh_uac_t *uac = &usbh_uac;

	uac->dump_status_task_alive = 1;
	uac->dump_status_task_exit = 1;

	while (uac->dump_status_task_exit != 0U) {

		usbh_uac_status_dump();

		rtos_time_delay_ms(USBH_UAC_DEBUG_LOOP_TIME);
	}

	uac->dump_status_task_alive = 0;
	rtos_task_delete(NULL);
}

/**
  * @brief  Reset host ISR processing time and entry period maximum values to zero.
  * @retval void
  */
static void usbh_uac_reset_isr_time(void)
{
#if USBH_TP_TRACE_DEBUG
	usbh_uac_t *uac = &usbh_uac;
	usb_host_t *host;

	if (uac && uac->host != NULL) {
		host = uac->host;

		host->isr_process_time_max = 0;
		host->isr_enter_period_max = 0;
		host->isr_enter_time = 0;
	}
#endif
}

/**
  * @brief  Zero all transfer debug counters for both IN and OUT buffer control structures.
  * @retval void
  */
static void usbh_uac_reset_test_cnt(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *buf_ctrl_out = &(uac->isoc_out.buf_ctrl);
	usbh_uac_buf_ctrl_t *buf_ctrl_in = &(uac->isoc_in.buf_ctrl);

	buf_ctrl_out->xfer_start_cnt = 0;
	buf_ctrl_out->xfer_done_cnt = 0;
	buf_ctrl_out->xfer_buf_empty_cnt = 0;
	buf_ctrl_out->xfer_buf_err_cnt = 0;
	buf_ctrl_in->xfer_start_cnt = 0;
	buf_ctrl_in->xfer_done_cnt = 0;
	buf_ctrl_in->xfer_buf_empty_cnt = 0;
	buf_ctrl_in->xfer_buf_err_cnt = 0;
}
#endif

/**
  * @brief  Convert a UAC1 16-bit little-endian control word to a signed value.
  * @note   UAC1 5.2.2.4.3.2 carries the volume as a two's complement s16; going through s32
  *         keeps the conversion defined for words above 0x7FFF (MISRA C:2012 Rule 10.3).
  * @param  buf: Pointer to the two received bytes.
  * @retval Signed volume in 1/256 dB.
  */
static s16 usbh_uac_le16_to_s16(const u8 *buf)
{
	s32 val = (s32)USBH_LE16(buf);

	if (val > 0x7FFF) {
		val -= 0x10000;
	}

	return (s16)val;
}

/**
  * @brief  Convert a 0-100 percent volume to raw device dB units by linear interpolation.
  * @note   The caller shall pass a channel whose range_valid is set, so vol_min <= vol_max.
  * @param  uac_dev: Pointer to the volume info structure carrying vol_min/vol_max.
  * @param  percent: Volume percentage (0-100).
  * @retval Raw dB value clamped to [vol_min, vol_max].
  */
static s16 usbh_uac_volume_to_db(const usbh_uac_volume_info_t *uac_dev, u8 percent)
{
	/* Use s32 for range/raw: vol_min/vol_max are s16 dB values, so a device
	   reporting a wide range (e.g. vol_min=0x8001) makes vol_max-vol_min exceed
	   the s16 limit and overflow. */
	s32 range;
	s32 raw;

	if (uac_dev == NULL) {
		return 0;
	}

	if (percent == 0) {
		return uac_dev->vol_min;       // 0% min / mute
	} else if (percent >= 100) {
		return uac_dev->vol_max;       // 100% max
	}

	// uac = vol_min + (percent / 100) x (vol_max - vol_min)
	// Integer arithmetic only: avoids pulling in soft-float on FPU-less targets.
	// percent is 1..99 here and range at most 65535, so the product stays far below S32_MAX.
	range = (s32)uac_dev->vol_max - (s32)uac_dev->vol_min;
	raw = (s32)uac_dev->vol_min + (((s32)percent * range) / 100);

	if (raw < (s32)uac_dev->vol_min) {
		raw = (s32)uac_dev->vol_min;
	} else if (raw > (s32)uac_dev->vol_max) {
		raw = (s32)uac_dev->vol_max;
	} else {
		/* within range */
	}

	return (s16)raw;
}

/**
  * @brief  Dump parsed audio streaming descriptors for both IN and OUT interfaces (debug only).
  * @retval void
  */
static void usbh_uac_dump_cfgdesc(void)
{
#if USBH_UAC_DEBUG
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_as_itf_info_t *as_info = NULL;
	RTK_LOGS(TAG, RTK_LOG_INFO, "--------------------AS Dump Start------------------------------\n");

	if (uac->isoc_out.as_itf != NULL) {
		as_info = uac->isoc_out.as_itf;
		RTK_LOGS(TAG, RTK_LOG_INFO, "USB OUT at_cnt %d itf %d\n", as_info->alt_setting_cnt, as_info->as_itf_num);
		usbh_uac_dump_as_desc(as_info);
	}

	if (uac->isoc_in.as_itf != NULL) {
		as_info = uac->isoc_in.as_itf;
		RTK_LOGS(TAG, RTK_LOG_INFO, "USB IN at_cnt %d itf %d\n", as_info->alt_setting_cnt, as_info->as_itf_num);
		usbh_uac_dump_as_desc(as_info);
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "---------------------AS Dump End-----------------------------\n");
#endif
}

/**
  * @brief  Return the AS interface info structure of an audio stream.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval Pointer to the AS interface info, or NULL if that stream is not present.
  */
static usbh_uac_as_itf_info_t *usbh_uac_get_as_itf_instance(u8 stream)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_as_itf_info_t *as_itf = NULL;

	if (stream == USBH_UAC_PLAYBACK) {
		as_itf = uac->isoc_out.as_itf;
	} else {
		as_itf = uac->isoc_in.as_itf;
	}

	if (as_itf == NULL) {
		return NULL;
	}

	return as_itf;
}

/**
  * @brief  Populate the flattened fmt_array from all alternate settings of an AS interface.
  * @note   fmt_array holds USBH_UAC_ALT_SETTING_MAX * USBH_UAC_FREQ_FORMAT_MAX entries, the most
  *         the parser can store, so every parsed format fits.
  * @param  as_info: Pointer to the AS interface info structure.
  * @retval void
  */
static void usbh_uac_get_audio_format(usbh_uac_as_itf_info_t *as_info)
{
	const usbh_uac_format_cfg_t *fmt;
	usbh_uac_audio_fmt_t *pfmt_info;
	u8 fmt_idx = 0U;
	u8 i;
	u8 k;

	if (as_info == NULL) {
		return;
	}

	for (i = 0U; i < as_info->alt_setting_cnt; i++) {
		fmt = &(as_info->itf_array[i].format_info);
		for (k = 0U; k < fmt->freq_cnt; k++) {
			pfmt_info = &(as_info->fmt_array[fmt_idx]);
			fmt_idx++;

			pfmt_info->sampling_freq = fmt->freq[k];
			pfmt_info->sampling_freq_max = fmt->freq[k];
			pfmt_info->bit_width = fmt->bit_width;
			pfmt_info->ch_cnt = fmt->channels;
			pfmt_info->subframe_size = fmt->subframe_size;
			pfmt_info->freq_continuous = fmt->freq_continuous;
			if (fmt->freq_continuous != 0U) {
				/* freq[0]/freq[1] are the two bounds of one range, parse_format() keeps
				   freq_cnt at 2 for it: list the range once */
				pfmt_info->sampling_freq_max = fmt->freq[1];
				break;
			}
		}
	}
	as_info->fmt_array_cnt = fmt_idx;
}

/**
  * @brief  Close and clear the USB isochronous pipe of an audio stream.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval void
  */
static void usbh_uac_deinit_pipe(u8 stream)
{
	usbh_uac_t *uac = &usbh_uac;
	usb_host_t *host = uac->host;
	usbh_uac_as_itf_info_t *as_itf;
	usbh_pipe_t *pipe = NULL;

	as_itf = usbh_uac_get_as_itf_instance(stream);
	if (as_itf == NULL) {
		return ;
	}

	pipe = &(as_itf->fb_pipe);
	if (pipe->pipe_num && host != NULL) {
		usbh_pipe_close(host, pipe);
		pipe->pipe_num = 0U;
	}

	pipe = &(as_itf->pipe);
	if (pipe->pipe_num && host != NULL) {
		usbh_pipe_close(host, pipe);
		pipe->pipe_num = 0U;
	}
}

/**
  * @brief  Close and clear both OUT and IN isochronous pipes.
  * @retval void
  */
static void  usbh_uac_deinit_all_pipe(void)
{
	usbh_uac_deinit_pipe(USBH_UAC_PLAYBACK);
	usbh_uac_deinit_pipe(USBH_UAC_RECORD);
}

/**
  * @brief  Append a terminal descriptor entry to the AC interface list if space remains.
  * @param  list: Pointer to the AC interface info structure.
  * @param  term: Pointer to the terminal entry to copy.
  * @retval void
  */
static void usbh_uac_add_terminal(usbh_uac_ac_itf_info_t *list, const usbh_uac_term_info_t *term)
{
	if (list && term && list->terminal_count < USBH_UAC_TERM_MAX_CNT) {
		usb_os_memcpy((void *) & (list->terminals[list->terminal_count]), (const void *)term, sizeof(usbh_uac_term_info_t));
		list->terminal_count++;
	}
}

/**
  * @brief  Append a Feature Unit volume control entry to the AC interface list if space remains.
  * @param  list: Pointer to the AC interface info structure.
  * @param  info: Pointer to the Feature Unit entry to copy.
  * @retval void
  */
static void usbh_uac_add_vol_ctrl(usbh_uac_ac_itf_info_t *list, const usbh_uac_fu_info_t *info)
{
	if (list && info && list->volume_ctrl_count < USBH_UAC_FU_MAX_CNT) {
		usb_os_memcpy((void *) & (list->fu_controls[list->volume_ctrl_count]), (const void *)info, sizeof(usbh_uac_fu_info_t));
		list->volume_ctrl_count++;
	}
}

/**
  * @brief  Get the bSourceID layout of an intermediate Unit descriptor.
  * @note   Every Unit places bUnitID at offset 3. UAC1 4.3.2.3..4.3.2.6: Mixer/Selector carry bNrInPins
  *         at 4, Processing/Extension at 6, each followed by that many bSourceID bytes. UAC2 4.7.2.6..
  *         4.7.2.12 keeps that for Mixer/Selector/Processing/Extension, while an Effect Unit (bSourceID
  *         at 6) and a Sampling Rate Converter (bSourceID at 4) have a single source. UAC2 renumbered
  *         the subtypes, so the same value names a different Unit in each version.
  * @param  subtype: bDescriptorSubtype of the descriptor.
  * @param  v2:      1 for a UAC 2.0 device.
  * @param  pin_off: Output, offset of bNrInPins, or of the bSourceID of a single-source Unit.
  * @param  single:  Output, 1 for a single-source Unit.
  * @retval 1 when the subtype is a Unit tracked for topology walks, 0 otherwise.
  */
static u8 usbh_uac_unit_layout(u8 subtype, u8 v2, u8 *pin_off, u8 *single)
{
	*pin_off = 4U;
	*single = 0U;

	if ((subtype == USB_UAC1_MIXER_UNIT) || (subtype == USB_UAC1_SELECTOR_UNIT)) {
		return 1U;
	}

	if (v2 == 0U) {
		if ((subtype == USB_UAC1_PROCESSING_UNIT) || (subtype == USB_UAC1_EXTENSION_UNIT)) {
			*pin_off = 6U;
			return 1U;
		}
		return 0U;
	}

	if ((subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_PROCESSING_UNIT) || (subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_EXTENSION_UNIT)) {
		*pin_off = 6U;
		return 1U;
	}
	if (subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_EFFECT_UNIT) {
		*pin_off = USBH_UAC2_EFFECT_SOURCE_OFFSET;
		*single = 1U;
		return 1U;
	}
	if (subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_SAMPLE_RATE_CONVERTER) {
		*pin_off = USBH_UAC2_SRC_SOURCE_OFFSET;
		*single = 1U;
		return 1U;
	}

	return 0U;
}

/**
  * @brief  Record one intermediate Unit and its bSourceID list, laid out as usbh_uac_unit_layout() reports.
  * @param  list:    Pointer to the AC interface info structure.
  * @param  desc:    Pointer to the Unit descriptor.
  * @param  len:     bLength of the Unit descriptor.
  * @param  pin_off: Offset of bNrInPins, or of the bSourceID of a single-source Unit.
  * @param  single:  1 for a single-source Unit.
  * @retval void
  */
static void usbh_uac_add_unit(usbh_uac_ac_itf_info_t *list, const u8 *desc, u8 len, u8 pin_off, u8 single)
{
	usbh_uac_unit_info_t *unit;
	u8 src_off;
	u8 nr_pins;
	u8 i;

	if ((list == NULL) || (list->unit_count >= USBH_UAC_UNIT_MAX_CNT)) {
		return;
	}

	if (single != 0U) {
		if (len <= pin_off) {
			return;
		}
		nr_pins = 1U;
		src_off = pin_off;
	} else {
		/* Need bUnitID, bNrInPins and at least one bSourceID to be of any use. */
		if (len < (pin_off + 2U)) {
			return;
		}

		nr_pins = desc[pin_off];
		if (nr_pins == 0U) {
			return;
		}

		/* Clamp against both the descriptor's own length and the tracked array. */
		if ((u16)nr_pins > (u16)(len - pin_off - 1U)) {
			nr_pins = (u8)(len - pin_off - 1U);
		}
		if (nr_pins > USBH_UAC_UNIT_SRC_MAX_CNT) {
			nr_pins = USBH_UAC_UNIT_SRC_MAX_CNT;
		}
		src_off = pin_off + 1U;
	}

	unit = &(list->units[list->unit_count]);
	unit->unit_id = desc[3];
	unit->source_cnt = nr_pins;
	for (i = 0; i < nr_pins; i++) {
		unit->source_ids[i] = desc[src_off + i];
	}

	list->unit_count++;
}

/**
  * @brief  Record one UAC 2.0 Clock Entity, Ref UAC2 4.7.2.1..4.7.2.3.
  * @note   A Clock Selector is followed through baCSourceID(1), the input it selects by default.
  * @param  list:    Pointer to the AC interface info structure.
  * @param  desc:    Pointer to the Clock Entity descriptor.
  * @param  len:     bLength of the descriptor.
  * @param  subtype: bDescriptorSubtype of the descriptor.
  * @retval void
  */
static void usbh_uac_add_clock(usbh_uac_ac_itf_info_t *list, const u8 *desc, u8 len, u8 subtype)
{
	usbh_uac_clock_info_t *clock;

	if (list->clock_count >= USBH_UAC_CLOCK_MAX_CNT) {
		return;
	}

	clock = &(list->clocks[list->clock_count]);
	if ((subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SOURCE) && (len >= USB_UAC2_LEN_CLK_SRC_DESC)) {
		clock->source_id = 0U;
		clock->controls = desc[5];
	} else if ((subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SELECTOR) && (len >= USBH_UAC2_CLK_SEL_LEN_MIN) && (desc[4] != 0U)) {
		clock->source_id = desc[5];
		clock->controls = 0U;
	} else if ((subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_MULTIPLIER) && (len >= USBH_UAC2_CLK_MUL_LEN)) {
		clock->source_id = desc[4];
		clock->controls = 0U;
	} else {
		return;
	}

	clock->clock_id = desc[3];
	clock->subtype = subtype;
	list->clock_count++;
}

/**
  * @brief  Map a UAC 2.0 bmaControls entry onto the UAC 1.0 control bitmap.
  * @note   UAC2 4.7.2.8 gives control n (Mute = 0, Volume = 1, ...) the bits D(2n+1)..D(2n), in the
  *         order UAC1 4.3.2.5 gives control n bit Dn. Only a host programmable control (11b) is kept:
  *         this driver writes every control it uses.
  * @param  bma: bmaControls entry.
  * @retval UAC 1.0 style control bitmap.
  */
static u16 usbh_uac2_map_controls(u32 bma)
{
	u16 controls = 0U;
	u8 k;

	for (k = 0U; k < USBH_UAC2_FU_CONTROL_CNT; k++) {
		if (((bma >> (2U * k)) & USBH_UAC2_CTRL_PROGRAMMABLE) == USBH_UAC2_CTRL_PROGRAMMABLE) {
			controls |= (u16)(1U << k);
		}
	}

	return controls;
}

/**
  * @brief  Parse the controls of a Feature Unit descriptor.
  * @note   UAC1 4.3.2.5: bLength = 7 + (ch + 1) * bControlSize, bmaControls from offset 6. UAC2 4.7.2.8:
  *         bLength = 6 + (ch + 1) * 4, bmaControls from offset 5. Either way the master entry
  *         is required, so the channel count below cannot underflow.
  * @param  vol_info: Output Feature Unit info.
  * @param  desc:     Pointer to the Feature Unit descriptor.
  * @param  len:      bLength of the descriptor.
  * @param  v2:       1 for a UAC 2.0 device.
  * @retval 1 when the descriptor is usable, 0 when it is malformed.
  */
static u8 usbh_uac_parse_fu_controls(usbh_uac_fu_info_t *vol_info, const u8 *desc, u8 len, u8 v2)
{
	u32 fixed = (v2 != 0U) ? USBH_UAC2_FU_FIXED_LEN : USBH_UAC_FU_FIXED_LEN;
	u32 offset = (v2 != 0U) ? USBH_UAC2_FU_BMA_OFFSET : USBH_UAC_FU_BMA_OFFSET;
	u32 size;
	const u8 *bma;
	u8 ch;

	if (len < fixed) {
		return 0U;
	}
	size = (v2 != 0U) ? USBH_UAC2_FU_CONTROL_SIZE : desc[5];
	if ((size == 0U) || (len < (fixed + size))) {
		return 0U;
	}

	vol_info->unit_id = desc[3];
	vol_info->source_id = desc[4];
	vol_info->control_size = (u8)size;
	ch = (u8)((((u32)len - fixed) / size) - 1U);
	vol_info->num_channels = (ch > USBH_UAC_MAX_CHANNEL) ? (u8)USBH_UAC_MAX_CHANNEL : ch;

	/* UAC1 defines bits D0..D9 only, so the low two bytes of an entry hold every control used */
	for (ch = 0U; ch <= vol_info->num_channels; ch++) {
		bma = &desc[offset + ((u32)ch * size)];
		if (v2 != 0U) {
			vol_info->bma_controls[ch] = usbh_uac2_map_controls(USBH_LE32(bma));
		} else {
			vol_info->bma_controls[ch] = (size == 1U) ? (u16)bma[0] : USBH_LE16(bma);
		}
	}

	return 1U;
}

/**
  * @brief  Walk the audio topology from one entity ID back towards the sources, looking for a
  *         Feature Unit. UAC1 3.13/4.3.2 allow units to be chained, so an Output Terminal may
  *         reach its Feature Unit through one or more intermediate Units.
  * @param  ac_info: Pointer to the AC interface info structure.
  * @param  entity_id: ID of the entity to start from (an Output Terminal's bSourceID).
  * @param  fu_id:   ID of the Feature Unit to look for.
  * @retval 1 when fu_id is reachable from entity_id, 0 otherwise.
  */
static u8 usbh_uac_topo_reaches_fu(const usbh_uac_ac_itf_info_t *ac_info, u8 entity_id, u8 fu_id)
{
	u8 pending[USBH_UAC_TOPO_DEPTH_MAX];
	u8 visited[USBH_UAC_TOPO_DEPTH_MAX];
	u8 pending_cnt = 0U;
	u8 visited_cnt = 0U;
	u8 cur;
	u8 i;
	u8 u;
	u8 seen;

	pending[pending_cnt++] = entity_id;

	/* Bounded breadth-first walk: every iteration pops one entity and the visited[]
	 * set caps the total work, so a descriptor with a cyclic bSourceID chain cannot
	 * make this loop run forever. */
	while (pending_cnt > 0U) {
		pending_cnt--;
		cur = pending[pending_cnt];

		if (cur == fu_id) {
			return 1U;
		}

		seen = 0U;
		for (i = 0; i < visited_cnt; i++) {
			if (visited[i] == cur) {
				seen = 1U;
				break;
			}
		}
		if (seen != 0U) {
			continue;
		}
		if (visited_cnt >= USBH_UAC_TOPO_DEPTH_MAX) {
			break;
		}
		visited[visited_cnt++] = cur;

		/* Not the Feature Unit: if it is a tracked intermediate Unit, queue its sources. */
		for (u = 0; u < ac_info->unit_count; u++) {
			if (ac_info->units[u].unit_id != cur) {
				continue;
			}
			for (i = 0; i < ac_info->units[u].source_cnt; i++) {
				if (pending_cnt >= USBH_UAC_TOPO_DEPTH_MAX) {
					break;
				}
				pending[pending_cnt++] = ac_info->units[u].source_ids[i];
			}
			break;
		}
	}

	return 0U;
}

/**
  * @brief  Scan all parsed Feature Units and select the highest-priority one for each direction.
  *         Priority is determined by terminal type (Headphones > Speaker > other for OUT;
  *         Microphone > Desktop Microphone > other for IN) and master channel support.
  *         Results are stored in ac_info->out_best_idx and ac_info->in_best_idx.
  * @retval RTK_SUCCESS.
  */
static int usbh_uac_find_best_ac(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);

#if USBH_UAC_DEBUG
	usbh_uac_fu_info_t *info = NULL;
#endif
	usbh_uac_fu_info_t *current;
	int out_best_prio = -1, in_best_prio = -1;
	int priority;
	u32 i;

	ac_info->out_best_idx = USBH_UAC_FU_IDX_NONE;
	ac_info->in_best_idx = USBH_UAC_FU_IDX_NONE;

	for (i = 0; i < ac_info->volume_ctrl_count; i++) {
		current = &(ac_info->fu_controls[i]);
		priority = 0;

		/* Output terminal types are 0x03xx; values above UNDEFINED(0x300) are
		   defined output terminals (speaker/headphones/...), everything else
		   is treated as an input (microphone) terminal. */
		if (current->sink_type > USB_UAC_OUTPUT_TERMINAL_UNDEFINED) {
			if (current->sink_type == USB_UAC_OUTPUT_TERMINAL_HEADPHONES) {
				priority = 3;
			} else if (current->sink_type == USB_UAC_OUTPUT_TERMINAL_SPEAKER) {
				priority = 2;
			} else {
				priority = 1;
			}

			if (current->bma_controls[0] != 0U) {
				priority += 10;
			}

			if (priority > out_best_prio) {
				out_best_prio = priority;
				ac_info->out_best_idx = i;
			}
		} else {
			if (current->sink_type == USB_UAC_INPUT_TERMINAL_MICROPHONE) {
				priority = 3;
			} else if (current->sink_type == USB_UAC_INPUT_TERMINAL_DESKTOP_MICROPHONE) {
				priority = 2;
			} else {
				priority = 1;
			}

			if (current->bma_controls[0] != 0U) {
				priority += 10;
			}

			if (priority > in_best_prio) {
				in_best_prio = priority;
				ac_info->in_best_idx = i;
			}
		}
	}

#if USBH_UAC_DEBUG
	info = NULL;
	if (ac_info->out_best_idx != USBH_UAC_FU_IDX_NONE) {
		info = &(ac_info->fu_controls[ac_info->out_best_idx]);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "UAC 1.0 OUT %d:\n", ac_info->out_best_idx);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tID: 0x%02x\n", info->sink_id);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tID(unit_id): 0x%02x\n", info->unit_id);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tID(link): 0x%02x\n", info->source_id);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tsize: %dbyte\n", info->control_size);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tnum_channels: %d\n", info->num_channels);

		for (int i = 0; i <= info->num_channels; i++) {
			RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tch %d%s support: %02x\n",
					 i, (i == 0) ? " (master)" : "", info->bma_controls[i]);
		}
	}
	if (ac_info->in_best_idx != USBH_UAC_FU_IDX_NONE) {
		info = &(ac_info->fu_controls[ac_info->in_best_idx]);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "UAC 1.0 IN %d:\n", ac_info->in_best_idx);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tID: 0x%02x\n", info->sink_id);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tID(unit_id): 0x%02x\n", info->unit_id);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tID(link): 0x%02x\n", info->source_id);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tsize: %dbyte\n", info->control_size);
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tnum_channels: %d\n", info->num_channels);

		for (int i = 0; i <= info->num_channels; i++) {
			RTK_LOGS(NOTAG, RTK_LOG_INFO, "\tch %d%s support: %02x\n",
					 i, (i == 0) ? " (master)" : "", info->bma_controls[i]);
		}
	}
#endif

	return RTK_SUCCESS;
}

/**
  * @brief  Parse audio control interface
  * @param  itf_data: interface descriptor buffer
  * @retval Status
  */
static int usbh_uac_parse_ac(usbh_itf_t *itf_data)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);
	usb_ac_itf_desc_header_t *ac_header;
	u8 *desc;
	u8 t;
	u8 type;
	u8 subtype;
	u8 len;
	u8 pin_off;
	u8 single;
	u8 v2 = USBH_UAC_IS_V2(uac) ? 1U : 0U;
	u16 itf_total_len = 0;

	desc = itf_data->raw_data;
	//save the first interface number as the ac itf_idx
	ac_info->ac_itf_idx = desc[2];

	/* Both passes walk a device-supplied buffer, so every descriptor is framed by bLength and
	 * checked against the remaining bytes before any field is read (Ref USB 2.0 9.5). A bLength
	 * below the header or past the end leaves no resync point, so the walk stops there. */
	while (((u32)itf_total_len + USB_LEN_DESC_HEADER) <= itf_data->raw_data_len) {
		len = desc[0];
		if ((len < USB_LEN_DESC_HEADER) || (((u32)itf_total_len + len) > itf_data->raw_data_len)) {
			break;
		}

		type = desc[1];
		if (type == USB_DESC_TYPE_INTERFACE) {
			if ((len < USB_LEN_IF_DESC) || (desc[2] != ac_info->ac_itf_idx)) { //find another itf, maybe it is the as itf, should return
				break;
			}
		} else if ((type == USB_UAC_CS_INTERFACE) && (len > USB_LEN_DESC_HEADER)) {
			ac_header = (usb_ac_itf_desc_header_t *)desc;
			subtype = ac_header->bDescriptorSubtype;

			if (subtype == USB_UAC_AC_INPUT_TERMINAL) {
				if (len >= ((v2 != 0U) ? USB_UAC2_LEN_AC_IN_TTY_DESC : USB_UAC1_AC_IN_TTY_DESC_LEN)) {
					usbh_uac_term_info_t term = {
						.terminal_id = desc[3],
						.terminal_type = (u16)(((u32)desc[5] << 8U) | (u32)desc[4]),
						.clock_id = (v2 != 0U) ? desc[USBH_UAC2_IT_CLOCK_OFFSET] : 0U,
						.is_input = 1
					};
					usbh_uac_add_terminal(ac_info, &term);
				}
			} else if (subtype == USB_UAC_AC_OUTPUT_TERMINAL) {
				if (len >= ((v2 != 0U) ? USB_UAC2_LEN_AC_OUT_TTY_DESC : USB_UAC1_AC_OUT_TTY_DESC_LEN)) {
					usbh_uac_term_info_t term = {
						.terminal_id = desc[3],
						.terminal_type = (u16)(((u32)desc[5] << 8U) | (u32)desc[4]),
						.source_id = desc[7],
						.clock_id = (v2 != 0U) ? desc[USBH_UAC2_OT_CLOCK_OFFSET] : 0U,
						.is_input = 0
					};
					usbh_uac_add_terminal(ac_info, &term);
				}
			} else if (usbh_uac_unit_layout(subtype, v2, &pin_off, &single) != 0U) {
				/* Track the link structure so an Output Terminal reached through these can still
				 * be attributed to the Feature Unit behind them (UAC1 3.13/4.3.2). */
				usbh_uac_add_unit(ac_info, desc, len, pin_off, single);
			} else if ((v2 != 0U) && ((subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SOURCE) ||
									  (subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SELECTOR) ||
									  (subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_MULTIPLIER))) {
				usbh_uac_add_clock(ac_info, desc, len, subtype);
			} else {
				/* AC HEADER and any other subtype carry nothing this driver needs. */
			}
		} else {
			/* not a descriptor this pass needs */
		}

		desc += len;
		itf_total_len += len;
	}

	desc = itf_data->raw_data;
	itf_total_len = 0;
	while (((u32)itf_total_len + USB_LEN_DESC_HEADER) <= itf_data->raw_data_len) {
		len = desc[0];
		if ((len < USB_LEN_DESC_HEADER) || (((u32)itf_total_len + len) > itf_data->raw_data_len)) {
			break;
		}

		type = desc[1];
		if (type == USB_DESC_TYPE_INTERFACE) {
			if ((len < USB_LEN_IF_DESC) || (desc[2] != ac_info->ac_itf_idx)) { //find another itf, maybe it is the as itf, should return
				break;
			}
		} else if ((type == USB_UAC_CS_INTERFACE) && (len > USB_LEN_DESC_HEADER) && (desc[2] == USB_UAC_AC_FEATURE_UNIT)) {
			usbh_uac_fu_info_t vol_info = {0};
			if (usbh_uac_parse_fu_controls(&vol_info, desc, len, v2) == 0U) {
				desc += len;
				itf_total_len += len;
				continue;
			}

			/* Prefer a direct connection, then fall back to a transitive walk through
			 * intermediate Units: UAC1 3.13/4.3.2 let an Output Terminal reach its
			 * Feature Unit via a Mixer/Selector/Processing/Extension chain, e.g.
			 * IT(USB streaming) -> FU -> Mixer -> OT(Speaker). */
			for (t = 0; t < ac_info->terminal_count; t++) {
				if ((ac_info->terminals[t].is_input == 0U) &&
					ac_info->terminals[t].source_id == vol_info.unit_id) { // find output information

					vol_info.sink_id = ac_info->terminals[t].terminal_id;
					vol_info.sink_type = ac_info->terminals[t].terminal_type;
					break;
				}
			}

			if (vol_info.sink_type == 0U) {
				for (t = 0; t < ac_info->terminal_count; t++) {
					if (ac_info->terminals[t].is_input != 0U) {
						continue;
					}
					if (usbh_uac_topo_reaches_fu(ac_info, ac_info->terminals[t].source_id, vol_info.unit_id) != 0U) {
						vol_info.sink_id = ac_info->terminals[t].terminal_id;
						vol_info.sink_type = ac_info->terminals[t].terminal_type;
						break;
					}
				}
			}

			if ((vol_info.bma_controls[0] != 0U) || (vol_info.num_channels > 0U)) {
				usbh_uac_add_vol_ctrl(ac_info, &vol_info);
			}
		} else {
			/* not a Feature Unit, or a malformed one: skip it */
		}

		desc += len;
		itf_total_len += len;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Check whether a descriptor is an isochronous audio data endpoint.
  * @note   UAC1 4.6.1.1: an audio data endpoint is isochronous; a synch (feedback) endpoint
  *         carries usage type 01b in bmAttributes D5..4 and no audio samples. An implicit
  *         feedback data endpoint (10b, USB 2.0 9.6.6), common on UAC 2.0 capture, still carries audio.
  * @param  desc: Pointer to an endpoint descriptor whose bLength fits the parsed buffer.
  * @retval 1 for an isochronous data endpoint, 0 otherwise.
  */
static u8 usbh_uac_is_data_ep(const u8 *desc)
{
	const usbh_ep_desc_t *ep_desc = (const usbh_ep_desc_t *)desc;
	u8 usage = (ep_desc->bmAttributes >> 4) & 0x03U;

	if ((desc[0] < USB_LEN_EP_DESC) || ((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) != USB_CH_EP_TYPE_ISOC) ||
		((usage != 0U) && (usage != USBH_UAC_EP_USAGE_IMPLICIT_FB))) {
		return 0U;
	}

	return 1U;
}

/**
  * @brief  Check whether a descriptor is the feedback endpoint of a playback data endpoint.
  * @note   UAC1 4.6.2.1: an asynchronous OUT data endpoint names its feedback IN endpoint in
  *         bSynchAddress. Some devices leave bSynchAddress 0 or drop its direction bit, so a
  *         feedback usage type (USB 2.0 9.6.6) is taken as well.
  * @param  data_ep: Data endpoint of the alternate setting.
  * @param  desc: Pointer to an endpoint descriptor whose bLength fits the parsed buffer.
  * @param  synch_addr: bSynchAddress of the data endpoint, 0 when absent.
  * @retval 1 for the feedback endpoint, 0 otherwise.
  */
static u8 usbh_uac_is_feedback_ep(const usbh_ep_desc_t *data_ep, const u8 *desc, u8 synch_addr)
{
	const usbh_ep_desc_t *ep_desc = (const usbh_ep_desc_t *)desc;

	if ((desc[0] < USB_LEN_EP_DESC) || USB_EP_IS_IN(data_ep->bEndpointAddress) ||
		(((data_ep->bmAttributes >> 2) & 0x03U) != USBH_UAC_EP_SYNC_ASYNC) || !USB_EP_IS_IN(ep_desc->bEndpointAddress) ||
		((ep_desc->bmAttributes & USB_EP_XFER_TYPE_MASK) != USB_CH_EP_TYPE_ISOC)) {
		return 0U;
	}

	if ((((u32)synch_addr | USB_D2H) == ep_desc->bEndpointAddress) || (((ep_desc->bmAttributes >> 4) & 0x03U) == USBH_UAC_EP_USAGE_FEEDBACK)) {
		return 1U;
	}

	return 0U;
}

/**
  * @brief  Get the audio stream of an AS interface from the direction of its first isochronous data endpoint.
  * @note   UAC1 4.5/4.6.1.1: an AS interface has at most one data endpoint, so that endpoint
  *         gives the direction of the whole interface: OUT is the playback stream, IN the record stream.
  * @param  itf_data: Interface descriptor buffer.
  * @param  stream:   Output, the audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval RTK_SUCCESS when a data endpoint is found, -RTK_ERR_BADARG otherwise.
  */
static int usbh_uac_get_as_stream(const usbh_itf_t *itf_data, u8 *stream)
{
	const u8 *desc = itf_data->raw_data;
	u32 offset = 0U;
	u8 len;

	while ((offset + USB_LEN_DESC_HEADER) <= itf_data->raw_data_len) {
		len = desc[offset];
		if ((len < USB_LEN_DESC_HEADER) || ((offset + len) > itf_data->raw_data_len)) {
			break;
		}
		if ((desc[offset + 1U] == USB_DESC_TYPE_INTERFACE) && (len >= USB_LEN_IF_DESC) && (desc[offset + 2U] != desc[2])) {
			break;
		}
		if ((desc[offset + 1U] == USB_DESC_TYPE_ENDPOINT) && (usbh_uac_is_data_ep(&desc[offset]) != 0U)) {
			*stream = USB_EP_IS_IN(desc[offset + 2U]) ? USBH_UAC_RECORD : USBH_UAC_PLAYBACK;
			return RTK_SUCCESS;
		}
		offset += len;
	}

	return -RTK_ERR_BADARG;
}

/**
  * @brief  Parse one Type I Format Type descriptor into an alternate setting.
  * @param  format_info: Format of the alternate setting being parsed.
  * @param  desc: Pointer to the descriptor, bLength >= USBH_UAC_FORMAT_TYPE_I_FIXED_LEN.
  * @retval void
  */
static void usbh_uac_parse_format(usbh_uac_format_cfg_t *format_info, const u8 *desc)
{
	const usb_uac1_format_type_i_desc_t *psubtype = (const usb_uac1_format_type_i_desc_t *)desc;
	u8 subframe = psubtype->bSubframeSize;
	u8 k;

	format_info->channels = psubtype->bNrChannels;
	format_info->bit_width = psubtype->bBitResolution;

	/* Audio Formats 1.0 2.2.5: a sample occupies bSubframeSize (1..4) bytes on the bus and
	 * bBitResolution of them are significant, e.g. 24-bit audio in a 4-byte container */
	if ((subframe == 0U) || (subframe > USBH_UAC_SUBFRAME_SIZE_MAX) || ((u32)format_info->bit_width > ((u32)subframe * USBH_UAC_BIT_TO_BYTE))) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Bad subframe %d bits %d\n", subframe, format_info->bit_width);
		subframe = (u8)(((u32)format_info->bit_width + USBH_UAC_BIT_TO_BYTE - 1U) / USBH_UAC_BIT_TO_BYTE);
	}
	format_info->subframe_size = subframe;

	if (psubtype->bSamFreqType == USBH_UAC_SAM_FREQ_CONTINUOUS) {
		/* Audio Formats 1.0 2.2.5: bSamFreqType==0 means a continuous range carried as
		 * tLowerSamFreq followed by tUpperSamFreq; keep both bounds in freq[0]/freq[1]. */
		format_info->freq_cnt = USBH_UAC_SAM_FREQ_RANGE_CNT;
		format_info->freq_continuous = 1U;
	} else {
		format_info->freq_cnt = psubtype->bSamFreqType;
		format_info->freq_continuous = 0U;

		if (format_info->freq_cnt > USBH_UAC_FREQ_FORMAT_MAX) {
			RTK_LOGS(TAG, RTK_LOG_WARN, "Freq cnt(%d) > cfg(%d) limit\n", format_info->freq_cnt, USBH_UAC_FREQ_FORMAT_MAX);
			format_info->freq_cnt = USBH_UAC_FREQ_FORMAT_MAX;
		}
	}

	if ((subframe == 0U) || (subframe > USBH_UAC_SUBFRAME_SIZE_MAX) ||
		(desc[0] < (USBH_UAC_FORMAT_TYPE_I_FIXED_LEN + (u16)format_info->freq_cnt * USBH_UAC_SAM_FREQ_ENTRY_SIZE))) {
		format_info->freq_cnt = 0;
		format_info->freq_continuous = 0U;
	} else {
		/* tSamFreq[] is read by byte offset: the shared descriptor type declares fewer
		 * entries than a device may report (MISRA C:2012 Rule 18.1) */
		for (k = 0; k < format_info->freq_cnt; k++) {
			format_info->freq[k] = USBH_UAC_FREQ(&desc[USBH_UAC_FORMAT_TYPE_I_FIXED_LEN + ((u32)k * USBH_UAC_SAM_FREQ_ENTRY_SIZE)]);
		}
		/* A degenerate or inverted range is unusable; drop the alt setting. */
		if ((format_info->freq_continuous != 0U) && (format_info->freq[0] > format_info->freq[1])) {
			format_info->freq_cnt = 0;
			format_info->freq_continuous = 0U;
		}
	}
}

/**
  * @brief  Parse one UAC 2.0 Type I Format Type descriptor into an alternate setting.
  * @note   Audio Formats 2.0 2.3.1.6: only bSubslotSize and bBitResolution are carried; the channel
  *         count comes from the AS General descriptor and the sampling frequencies from the Clock
  *         Source, read in setup(), so freq_cnt stays 0 until then.
  * @param  format_info: Format of the alternate setting being parsed.
  * @param  desc: Pointer to the descriptor, bLength >= USB_UAC2_LEN_AS_FRT_TYPE_ALT_SET_DESC.
  * @param  channels: bNrChannels of the AS General descriptor.
  * @retval void
  */
static void usbh_uac2_parse_format(usbh_uac_format_cfg_t *format_info, const u8 *desc, u8 channels)
{
	u8 subslot = desc[USBH_UAC2_FMT_SUBSLOT_OFFSET];

	format_info->channels = channels;
	format_info->bit_width = desc[USBH_UAC2_FMT_BIT_RES_OFFSET];
	format_info->freq_cnt = 0U;
	format_info->freq_continuous = 0U;

	if ((subslot == 0U) || (subslot > USBH_UAC_SUBFRAME_SIZE_MAX) || ((u32)format_info->bit_width > ((u32)subslot * USBH_UAC_BIT_TO_BYTE))) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Bad subslot %d bits %d\n", subslot, format_info->bit_width);
		subslot = (u8)(((u32)format_info->bit_width + USBH_UAC_BIT_TO_BYTE - 1U) / USBH_UAC_BIT_TO_BYTE);
		if ((subslot == 0U) || (subslot > USBH_UAC_SUBFRAME_SIZE_MAX)) {
			/* No usable sample size: leave the alt setting without format */
			format_info->bit_width = 0U;
		}
	}
	format_info->subframe_size = subslot;
}

/**
  * @brief  Find the Clock Source clocking a UAC 2.0 AS interface.
  * @note   UAC2 4.7.2: the Terminal named by bTerminalLink is clocked by bCSourceID, which may be a
  *         Clock Selector or Multiplier in front of the Clock Source; the walk is bounded by the
  *         entities tracked. Without a resolvable link the first Clock Source is used.
  * @param  as_itf: AS interface, with terminal_link parsed.
  * @retval void
  */
static void usbh_uac2_resolve_clock(usbh_uac_as_itf_info_t *as_itf)
{
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);
	const usbh_uac_clock_info_t *clock = NULL;
	u8 id = 0U;
	u8 hop;
	u8 i;

	for (i = 0U; i < ac_info->terminal_count; i++) {
		if (ac_info->terminals[i].terminal_id == as_itf->terminal_link) {
			id = ac_info->terminals[i].clock_id;
			break;
		}
	}

	for (hop = 0U; (id != 0U) && (hop < USBH_UAC_CLOCK_MAX_CNT); hop++) {
		clock = NULL;
		for (i = 0U; i < ac_info->clock_count; i++) {
			if (ac_info->clocks[i].clock_id == id) {
				clock = &(ac_info->clocks[i]);
				break;
			}
		}
		if ((clock == NULL) || (clock->subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SOURCE)) {
			break;
		}
		id = clock->source_id;
	}

	if ((clock == NULL) || (clock->subtype != USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SOURCE)) {
		clock = NULL;
		for (i = 0U; i < ac_info->clock_count; i++) {
			if (ac_info->clocks[i].subtype == USB_UAC2_AC_IF_DESC_SUBTYPE_CLOCK_SOURCE) {
				clock = &(ac_info->clocks[i]);
				break;
			}
		}
	}

	if (clock == NULL) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "AS itf %d no clock\n", as_itf->as_itf_num);
		return;
	}

	as_itf->clock_id = clock->clock_id;
	as_itf->clock_freq_ctrl = ((clock->controls & USBH_UAC2_CLK_FREQ_CTRL_MASK) == USBH_UAC2_CTRL_PROGRAMMABLE) ? 1U : 0U;
}

/**
  * @brief  Parse audio streaming interface
  * @note   The interface is parsed into the storage of the direction its data endpoint gives,
  *         and an alternate setting is kept only once its data endpoint is found, so the two
  *         directions never share an AS interface and every kept alternate setting can stream.
  * @param  itf_data: interface descriptor buffer
  * @retval Status
  */
static int usbh_uac_parse_as(usbh_itf_t *itf_data)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_channel_t *ch;
	usbh_uac_as_itf_info_t *as_itf;
	usbh_uac_as_itf_alt_info_t *alt_setting = NULL;
	const usb_uac1_as_ep_desc_t *cs_ep_desc;
	u8 *desc = itf_data->raw_data;
	u32 itf_total_len = 0U;
	u8 ep_found = 0U;
	u8 synch_addr = 0U;
	u8 v2_channels = 0U;
	u8 stream = USBH_UAC_PLAYBACK;
	u8 len;

	if (usbh_uac_get_as_stream(itf_data, &stream) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "AS itf %d no data EP\n", desc[2]);
		return RTK_SUCCESS;
	}

	ch = (stream == USBH_UAC_RECORD) ? &(uac->isoc_in) : &(uac->isoc_out);
	if (ch->as_itf_mem == NULL) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Drop %s: cfg disable\n", (stream == USBH_UAC_RECORD) ? "IN" : "OUT");
		return RTK_SUCCESS;
	}
	if (ch->as_itf != NULL) {
		/* The first AS interface of a direction is the one used */
		return RTK_SUCCESS;
	}

	as_itf = ch->as_itf_mem;
	usb_os_memset((void *)as_itf, 0x00, sizeof(usbh_uac_as_itf_info_t));
	as_itf->as_itf_num = desc[2];

	while ((itf_total_len + USB_LEN_DESC_HEADER) <= itf_data->raw_data_len) {
		len = desc[0];
		if (len < USB_LEN_DESC_HEADER) {
			break;
		}
		if ((itf_total_len + len) > itf_data->raw_data_len) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "AS desc len OOB\n");
			return -RTK_ERR_BADARG;
		}

		if (desc[1] == USB_DESC_TYPE_INTERFACE) {
			if ((len < USB_LEN_IF_DESC) || (desc[2] != as_itf->as_itf_num)) {
				break;
			}
			ep_found = 0U;
			v2_channels = 0U;
			if (desc[3] == 0U) {
				/* Alt 0 is the zero-bandwidth setting, it carries no format */
				alt_setting = NULL;
			} else if (as_itf->alt_setting_cnt >= USBH_UAC_ALT_SETTING_MAX) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "As alt %d > cfg %d limit\n", as_itf->alt_setting_cnt, USBH_UAC_ALT_SETTING_MAX);
				break;
			} else {
				/* Reuse a slot an earlier alt setting without data endpoint left uncommitted */
				alt_setting = &(as_itf->itf_array[as_itf->alt_setting_cnt]);
				usb_os_memset((void *)alt_setting, 0x00, sizeof(usbh_uac_as_itf_alt_info_t));
				alt_setting->alt_setting = desc[3];
			}
		} else if (desc[1] == USB_UAC_CS_INTERFACE) {
			/* Audio Formats 1.0 2.1.6/2.2/2.3: only a Type I Format Type descriptor lays out
			 * bNrChannels/bSubframeSize/bBitResolution/bSamFreqType; Type II/III (and the extended
			 * variants) use a different layout, so reading these fields there yields garbage.
			 * FORMAT_TYPE_I_FIXED_LEN covers the bDescriptorSubtype and bFormatType reads. */
			if (USBH_UAC_IS_V2(uac)) {
				/* UAC2 4.9.2: AS General carries bTerminalLink and bNrChannels; Audio Formats 2.0
				 * 2.3.1.6: the Type I Format Type descriptor follows it */
				if ((alt_setting != NULL) && (len >= USB_UAC2_LEN_AS_IF_ALT_SET_DESC) && (desc[2] == USB_UAC_AS_GENERAL)) {
					as_itf->terminal_link = desc[3];
					v2_channels = desc[USBH_UAC2_AS_NR_CHANNELS_OFFSET];
				} else if ((alt_setting != NULL) && (len >= USB_UAC2_LEN_AS_FRT_TYPE_ALT_SET_DESC) &&
						   (desc[2] == USB_UAC_AS_FORMAT_TYPE) && (desc[3] == USB_UAC1_FORMAT_TYPE_I)) {
					usbh_uac2_parse_format(&(alt_setting->format_info), desc, v2_channels);
				} else {
					/* not a descriptor this pass needs */
				}
			} else if ((alt_setting != NULL) && (len >= USBH_UAC_FORMAT_TYPE_I_FIXED_LEN) &&
					   (desc[2] == USB_UAC_AS_FORMAT_TYPE) && (desc[3] == USB_UAC1_FORMAT_TYPE_I)) {
				usbh_uac_parse_format(&(alt_setting->format_info), desc);
			} else {
				/* not a descriptor this pass needs */
			}
		} else if (desc[1] == USB_DESC_TYPE_ENDPOINT) {
			/* The feedback endpoint follows the data endpoint (UAC1 4.6.2) and may carry data usage
			 * in bmAttributes, so it is matched before being taken as an extra data endpoint */
			if ((alt_setting != NULL) && (ep_found != 0U) && (alt_setting->fb_ep_desc.bEndpointAddress == 0U) &&
				(usbh_uac_is_feedback_ep(&(alt_setting->ep_desc), desc, synch_addr) != 0U)) {
				usb_os_memcpy((void *) & (alt_setting->fb_ep_desc), (const void *)desc, sizeof(usbh_ep_desc_t));
				alt_setting->fb_ep_desc.wMaxPacketSize = (u16)(alt_setting->fb_ep_desc.wMaxPacketSize & USB_EP_MPS_SIZE_MASK);
				alt_setting->fb_refresh = (len > USBH_UAC_EP_REFRESH_OFFSET) ? desc[USBH_UAC_EP_REFRESH_OFFSET] : 0U;
			} else if ((alt_setting != NULL) && (usbh_uac_is_data_ep(desc) != 0U)) {
				if (ep_found != 0U) {
					RTK_LOGS(TAG, RTK_LOG_WARN, "AS itf %d extra EP%02x\n", as_itf->as_itf_num, desc[2]);
				} else if ((USB_EP_IS_IN(desc[2]) ? USBH_UAC_RECORD : USBH_UAC_PLAYBACK) != stream) {
					RTK_LOGS(TAG, RTK_LOG_WARN, "AS itf %d EP%02x stream mismatch\n", as_itf->as_itf_num, desc[2]);
				} else {
					usb_os_memcpy((void *) & (alt_setting->ep_desc), (const void *)desc, sizeof(usbh_ep_desc_t));
					/* wMaxPacketSize D12..11 count additional transactions only on a HS endpoint
					 * and are reserved otherwise, Ref USB 2.0 9.6.6 */
					if (usbh_dev_get_speed(uac->host) != USB_SPEED_HIGH) {
						alt_setting->ep_desc.wMaxPacketSize = (u16)(alt_setting->ep_desc.wMaxPacketSize & USB_EP_MPS_SIZE_MASK);
					}
					ep_found = 1U;
					as_itf->alt_setting_cnt++;
					synch_addr = (len > USBH_UAC_EP_SYNCH_ADDR_OFFSET) ? desc[USBH_UAC_EP_SYNCH_ADDR_OFFSET] : 0U;
				}
			} else {
				/* not an endpoint this driver uses */
			}
		} else if (desc[1] == USB_UAC_CS_ENDPOINT) {
			cs_ep_desc = (const usb_uac1_as_ep_desc_t *)desc;
			/* UAC2 sets the sampling frequency on the Clock Source, not on the endpoint */
			if ((alt_setting != NULL) && (ep_found != 0U) && (len >= USBH_UAC_CS_EP_FIXED_LEN) && !USBH_UAC_IS_V2(uac)) {
				alt_setting->freq_ctrl_supported = ((cs_ep_desc->bmAttributes & USB_UAC1_EP_ATTR_SAMPLING_FREQ_CONTROL) != 0U) ? 1U : 0U;
			}
		} else {
			/* not a descriptor this pass needs */
		}

		desc += len;
		itf_total_len += len;
	}

	if (as_itf->alt_setting_cnt == 0U) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "AS itf %d no alt\n", as_itf->as_itf_num);
		return RTK_SUCCESS;
	}

	if (USBH_UAC_IS_V2(uac)) {
		usbh_uac2_resolve_clock(as_itf);
	}

	/* Publish the content before the pointer: the API reads it lock-free */
	usb_os_mem_sync();
	ch->as_itf = as_itf;

	return RTK_SUCCESS;
}

/**
  * @brief	Parse configuration descriptor
  * @param	host: usb host structure
  * @retval Status
  */
static int usbh_uac_parse_itf_desc(usb_host_t *host)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_dev_id_t dev_id = {0,};
	dev_id.bInterfaceClass = USB_UAC_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_UAC_SUBCLASS_AUDIOCONTROL;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS;
	usbh_itf_t *itf_data = usbh_desc_find_itf(host, &dev_id);
	int ret = RTK_SUCCESS;

	if (itf_data != NULL) {
		/* The standard AC interface bInterfaceProtocol encodes the Audio Class
		   version: 0x00 = UAC1, 0x20 = UAC2. It selects the descriptor layout and
		   the class request set for the whole device, at either speed. */
		u8 proto = itf_data->itf_desc_array[0].bInterfaceProtocol;
		if ((proto != USB_UAC_IP_VERSION_1) && (proto != USB_UAC_IP_VERSION_2)) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Bad v%02x\n", proto);
			return -RTK_ERR_BADARG;
		}
		uac->ip_version = proto;
		RTK_LOGS(TAG, RTK_LOG_INFO, "UAC %s\n", (proto == USB_UAC_IP_VERSION_2) ? "2.0" : "1.0");

		ret = usbh_uac_parse_ac(itf_data);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "AC parse fail\n");
			return ret;
		} else {
			usbh_uac_find_best_ac();
		}
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No AC itf\n");
		return -RTK_ERR_BADARG;
	}

	dev_id.bInterfaceClass = USB_UAC_CLASS_CODE;
	dev_id.bInterfaceSubClass = USB_UAC_SUBCLASS_AUDIOSTREAMING;
	dev_id.mMatchFlags = USBH_DEV_ID_MATCH_ITF_CLASS | USBH_DEV_ID_MATCH_ITF_SUBCLASS;
	itf_data = usbh_desc_find_itf(host, &dev_id);
	while (itf_data != NULL) {
		if (itf_data->itf_desc_array[0].bAlternateSetting == 0) {
			ret = usbh_uac_parse_as(itf_data);
			if (ret != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "AS parse fail\n");
				return ret;
			}
		}
		itf_data = itf_data->next;
	}

	return ret;
}

/**
  * @brief  Send one Feature Unit control request of a direction on audio_ctrl_buf and wait for it.
  * @note   The caller owns audio_ctrl_buf: the setup() of the host task, or a sync API under alt_set_mutex.
  *         A device may end the data stage of a GET early (USB 2.0 8.5.3.2); the bytes it did not send
  *         would be read from what an earlier request left in audio_ctrl_buf, so a short reply fails.
  * @param  host:     Pointer to the USB host handle.
  * @param  stream:   Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD, selects the Feature Unit.
  * @param  type:     USB_H2D or USB_D2H.
  * @param  request:  bRequest, e.g. USB_UAC1_SET_CUR, USB_UAC1_GET_MIN or USB_UAC_REQ_RANGE.
  * @param  selector: Control selector, USB_UAC_FU_MUTE or USB_UAC_FU_VOLUME.
  * @param  ch:       Channel number (0 = master, 1..N = individual channels).
  * @param  len:      wLength, the whole control value a GET shall return.
  * @retval The usbh_ctrl_xfer() status, -RTK_ERR_BADARG without a Feature Unit or for a short reply.
  */
static int usbh_uac_fu_ctrl(usb_host_t *host, u8 stream, u8 type, u8 request, u8 selector, u8 ch, u16 len)
{
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);
	u8 idx = (stream == USBH_UAC_RECORD) ? ac_info->in_best_idx : ac_info->out_best_idx;
	usbh_setup_req_t setup;
	u32 rx_len = 0U;
	int ret;

	if (idx == USBH_UAC_FU_IDX_NONE) {
		/* No Feature Unit on this direction; avoid fu_controls[255] OOB. */
		return -RTK_ERR_BADARG;
	}

	setup.req.bmRequestType = type | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest = request;
	setup.req.wValue = (u16)(((u16)selector << 8) | (u16)ch);
	setup.req.wIndex = (u16)(((u16)ac_info->fu_controls[idx].unit_id << 8) | (u16)ac_info->ac_itf_idx);
	setup.req.wLength = len;

	ret = usbh_ctrl_xfer(host, &setup, uac->audio_ctrl_buf, &rx_len, 0U);
	if ((ret == RTK_SUCCESS) && (type == USB_D2H) && (rx_len < len)) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Short ctrl rsp %d/%d\n", rx_len, len);
		ret = -RTK_ERR_BADARG;
	}

	return ret;
}

/**
  * @brief  Send one UAC 2.0 Clock Source Sampling Frequency Control request on audio_ctrl_buf and wait for it.
  * @param  host:     Pointer to the USB host handle.
  * @param  type:     USB_H2D or USB_D2H.
  * @param  request:  USB_UAC_REQ_CUR or USB_UAC_REQ_RANGE.
  * @param  clock_id: Clock Source ID.
  * @param  len:      wLength.
  * @param  rx_len:   Data stage bytes moved, NULL if not needed.
  * @retval The usbh_ctrl_xfer() status.
  */
static int usbh_uac2_clock_ctrl(usb_host_t *host, u8 type, u8 request, u8 clock_id, u16 len, u32 *rx_len)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_setup_req_t setup;

	setup.req.bmRequestType = type | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_INTERFACE;
	setup.req.bRequest = request;
	setup.req.wValue = (u16)((u16)USB_UAC_CS_SAM_FREQ_CONTROL << 8);
	setup.req.wIndex = (u16)(((u16)clock_id << 8) | (u16)uac->ac_isoc_desc.ac_itf_idx);
	setup.req.wLength = len;

	return usbh_ctrl_xfer(host, &setup, uac->audio_ctrl_buf, rx_len, 0U);
}

/**
  * @brief  Program the sampling frequency of the active alternate setting of a direction and wait for it:
  *         SET_CUR to the isochronous endpoint (UAC 1.0) or to the Clock Source (UAC 2.0).
  * @note   Caller holds alt_set_mutex. A device without a programmable rate is left alone.
  * @param  host:   Pointer to the USB host handle.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  as_itf: AS interface of stream, choose_alt_idx and the rate of the stream already committed.
  * @retval RTK_SUCCESS when done or nothing to send, otherwise the usbh_ctrl_xfer() status.
  */
static int usbh_uac_set_freq(usb_host_t *host, u8 stream, const usbh_uac_as_itf_info_t *as_itf)
{
	usbh_setup_req_t setup;
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_as_itf_alt_info_t *alt = &(as_itf->itf_array[as_itf->choose_alt_idx]);
	/* The rate the caller actually selected: for a continuous-range alt setting (bSamFreqType==0)
	 * freq[] only holds the range bounds, so no freq[] index can identify it. */
	u32 freq = (stream == USBH_UAC_PLAYBACK) ? uac->isoc_out.buf_ctrl.sample_freq : uac->isoc_in.buf_ctrl.sample_freq;
	u8 programmable = USBH_UAC_IS_V2(uac) ? (((as_itf->clock_id != 0U) && (as_itf->clock_freq_ctrl != 0U)) ? 1U : 0U) : alt->freq_ctrl_supported;

	/* UAC2 5.2.5.1.1: the rate is the CUR of the Clock Source Sampling Frequency Control, a 4-byte dCUR.
	 * A fixed or read-only clock, or a UAC 1.0 endpoint without the control, already runs at the matched rate. */
	if (programmable == 0U) {
		if (alt->format_info.freq_continuous != 0U) {
			/* Audio Formats 1.0 2.2.5: a range the host can not program leaves the device rate unknown */
			RTK_LOGS(TAG, RTK_LOG_WARN, "Range w/o freq ctrl, %dHz unsent\n", freq);
		}
		return RTK_SUCCESS;
	}

	uac->audio_ctrl_buf[0] = (u8)(freq & 0xFFU);
	uac->audio_ctrl_buf[1] = (u8)((freq >> 8) & 0xFFU);
	uac->audio_ctrl_buf[2] = (u8)((freq >> 16) & 0xFFU);
	uac->audio_ctrl_buf[3] = (u8)((freq >> 24) & 0xFFU);

	if (USBH_UAC_IS_V2(uac)) {
		return usbh_uac2_clock_ctrl(host, USB_H2D, USB_UAC_REQ_CUR, as_itf->clock_id, USBH_UAC2_FREQ_CUR_LEN, NULL);
	}

	setup.req.bmRequestType = USB_H2D | USB_REQ_TYPE_CLASS | USB_REQ_RECIPIENT_ENDPOINT;
	setup.req.bRequest = USB_UAC1_SET_CUR;
	setup.req.wValue = (u16)USBH_UAC_SAMPLING_FREQ_CONTROL;
	setup.req.wIndex = (u16)as_itf->pipe.ep_addr;
	setup.req.wLength = 3U;

	return usbh_ctrl_xfer(host, &setup, uac->audio_ctrl_buf, NULL, 0U);
}

/**
  * @brief  Validate a volume range just read, so that it is used only as an ordered pair.
  * @param  vi: Volume info of the channel, vol_min and vol_max set.
  * @param  ch: Channel number, for the log.
  * @retval void
  */
static void usbh_uac_set_volume_range_valid(usbh_uac_volume_info_t *vi, u8 ch)
{
	/* An inverted range would map every percent to vol_min */
	if (vi->vol_min <= vi->vol_max) {
		vi->range_valid = 1;
	} else {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Bad vol range ch%d\n", ch);
	}
}

/**
  * @brief  Read the volume range of every channel of the Feature Unit of a direction: UAC 1.0
  *         GET_MIN then GET_MAX, UAC 2.0 one RANGE. The current mute and volume are not read here:
  *         the get API asks the device each time.
  * @note   Host task, from setup(). Every request is optional: a channel whose range can not be read
  *         keeps range_valid 0, and set_volume() skips it.
  * @param  host:   Pointer to the USB host handle.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval RTK_SUCCESS, or -RTK_ERR_TIMEOUT when the device stopped answering.
  */
static int usbh_uac_scan_volume(usb_host_t *host, u8 stream)
{
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_fu_info_t *info = usbh_uac_get_volume_ctrl_info(stream);
	usbh_uac_volume_info_t *vi;
	int ret;
	u8 ch;

	if (info == NULL) {
		return RTK_SUCCESS;
	}

	for (ch = 0U; ch <= info->num_channels; ch++) {
		/* Without a volume control there is no range to read */
		if ((info->bma_controls[ch] & USB_UAC1_CONTROL_VOLUME) == 0U) {
			continue;
		}
		vi = (stream == USBH_UAC_PLAYBACK) ? &(uac->isoc_out.volume_info[ch]) : &(uac->isoc_in.volume_info[ch]);

		if (USBH_UAC_IS_V2(uac)) {
			/* UAC2 5.2.3.2: one RANGE returns wMIN/wMAX/wRES; only the first subrange is read */
			ret = usbh_uac_fu_ctrl(host, stream, USB_D2H, USB_UAC_REQ_RANGE, USB_UAC_FU_VOLUME, ch, USBH_UAC2_VOL_RANGE_LEN);
			if ((ret == RTK_SUCCESS) && (USBH_LE16(uac->audio_ctrl_buf) != 0U)) {
				vi->vol_min = usbh_uac_le16_to_s16(&(uac->audio_ctrl_buf[2]));
				vi->vol_max = usbh_uac_le16_to_s16(&(uac->audio_ctrl_buf[4]));
				usbh_uac_set_volume_range_valid(vi, ch);
			} else {
				/* Failed, or no subrange: no range */
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Get vol range err %d\n", ret);
			}
		} else {
			ret = usbh_uac_fu_ctrl(host, stream, USB_D2H, USB_UAC1_GET_MIN, USB_UAC_FU_VOLUME, ch, 2U);
			if (ret == RTK_SUCCESS) {
				vi->vol_min = usbh_uac_le16_to_s16(uac->audio_ctrl_buf);
				ret = usbh_uac_fu_ctrl(host, stream, USB_D2H, USB_UAC1_GET_MAX, USB_UAC_FU_VOLUME, ch, 2U);
				if (ret == RTK_SUCCESS) {
					vi->vol_max = usbh_uac_le16_to_s16(uac->audio_ctrl_buf);
					usbh_uac_set_volume_range_valid(vi, ch);
#if USBH_UAC_DEBUG
					RTK_LOGS(TAG, RTK_LOG_INFO, "Cur is %s, ch %d\n", ((stream) ? ("IN") : ("OUT")), ch);
					RTK_LOGS(TAG, RTK_LOG_INFO, "\tvolume min 0x%04x\n", (u16)vi->vol_min);
					RTK_LOGS(TAG, RTK_LOG_INFO, "\tvolume max 0x%04x\n", (u16)vi->vol_max);
#endif
				} else {
					RTK_LOGS(TAG, RTK_LOG_ERROR, "Get vol max err %d\n", ret);
				}
			} else {
				/* Without a minimum the range is unusable: skip GET_MAX and end this channel */
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Get vol min err %d\n", ret);
			}
		}

		/* A request the device left unanswered for the whole control timeout ends the setup */
		if (ret == -RTK_ERR_TIMEOUT) {
			return ret;
		}
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Initialize a core-driven ISOC xfer of the class.
  * @note   Only while the xfer is not bound to its pipe: at attach, or once the pipe is reopened.
  * @param  xfer:    Transfer to initialize.
  * @param  pipe:    Open ISOC pipe it runs on.
  * @param  buf:     DMA buffer of the transfer.
  * @param  buf_len: Capacity of buf.
  * @param  len:     Bytes per service interval, at most ep_mps * ep_trans; the OUT completion sets it per packet.
  * @param  cb:      Completion callback.
  * @retval void
  */
static void usbh_uac_xfer_init(usbh_xfer_t *xfer, usbh_pipe_t *pipe, u8 *buf, u32 buf_len, u32 len, usbh_xfer_cb_t cb)
{
	usb_os_memset((void *)xfer, 0x00, sizeof(usbh_xfer_t));
	xfer->pipe = pipe;
	xfer->buf = buf;
	xfer->buf_len = buf_len;
	xfer->len = len;
	xfer->complete = cb;
	xfer->flags = USBH_XFER_CB_IN_ISR;
}

/**
  * @brief  Bind the data xfer of a direction to its freshly opened pipe.
  * @note   Task context, the stream stopped. An IN xfer asks for the largest packet of the format, one
  *         wMaxPacketSize before usbh_uac_set_format(); an OUT one takes its length from each ring packet.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  as_itf: AS interface of that stream.
  * @retval void
  */
static void usbh_uac_data_xfer_init(u8 stream, usbh_uac_as_itf_info_t *as_itf)
{
	usbh_uac_t *uac = &usbh_uac;
	u32 len;

	if (stream == USBH_UAC_RECORD) {
		len = (as_itf->packet_size_large != 0U) ? as_itf->packet_size_large : as_itf->pipe.ep_mps;
		usbh_uac_xfer_init(&(uac->isoc_in.xfer), &(as_itf->pipe), uac->isoc_in.xfer_buf, USBH_UAC_ISOC_BUF_LENGTH, len, usbh_uac_isoc_in_done);
	} else {
		usbh_uac_xfer_init(&(uac->isoc_out.xfer), &(as_itf->pipe), uac->isoc_out.xfer_buf, USBH_UAC_ISOC_BUF_LENGTH, 0U, usbh_uac_isoc_out_done);
	}
}

/**
  * @brief  Dequeue the next playback packet from the OUT ring buffer into the OUT xfer.
  * @note   Called by the OUT completion in ISR context, or by usbh_uac_xfer_kick() while it holds the stream,
  *         so the ring has one consumer at a time. Signals the ring buffer semaphore after the dequeue.
  * @param  xfer:       OUT xfer, not bound to its pipe.
  * @param  pdata_ctrl: OUT buffer control.
  * @retval RTK_SUCCESS with xfer->len set, -RTK_ERR_BUSY when the ring buffer is empty, -RTK_ERR_IO for an empty node.
  */
static int usbh_uac_isoc_out_fill(usbh_xfer_t *xfer, usbh_uac_buf_ctrl_t *pdata_ctrl)
{
	usb_ring_buf_t *ring_buf = &(pdata_ctrl->ring_buf);
	u32 read_len;
	u8 zlp = 0;

	if (usb_ring_buf_is_empty(ring_buf)) {
#if USBH_UAC_DEBUG
		pdata_ctrl->xfer_buf_empty_cnt++;
#endif
		return -RTK_ERR_BUSY;
	}

	read_len = usb_ring_buf_remove_head(ring_buf, xfer->buf, USBH_UAC_ISOC_BUF_LENGTH, &zlp);
	if (pdata_ctrl->sema_valid != 0U) {
		usb_os_sema_give(pdata_ctrl->isoc_sema);
	}
	if (read_len == 0U) {
#if USBH_UAC_DEBUG
		pdata_ctrl->xfer_buf_err_cnt++;
#endif
		return -RTK_ERR_IO;
	}

	xfer->len = read_len;
#if USBH_UAC_DEBUG
	pdata_ctrl->xfer_start_cnt++;
#endif

	return RTK_SUCCESS;
}

/**
  * @brief  Start the core-driven ISOC xfer of a stream from task context, unless it already runs.
  * @note   The stream is owned by one party at a time, recorded in *busy under the USB critical section:
  *         USBH_UAC_XFER_KICK while this function starts it, USBH_UAC_XFER_ISR once the completion keeps it
  *         going, USBH_UAC_XFER_IDLE when no xfer is bound. A completion that does not resubmit sets IDLE, so a
  *         writer that queues data after the completion found the ring empty finds IDLE here and restarts the
  *         stream: the claim and the completion's emptiness check are ordered by the USB lock, none is lost.
  *         A stop while this runs leaves the stream to it: the next_xfer test below withdraws the xfer again.
  * @param  host:     Pointer to the USB host handle, read once by the caller.
  * @param  buf_ctrl: Buffer control of the stream, next_xfer gates it.
  * @param  busy:     Stream owner flag, xfer_busy or fb_busy.
  * @param  xfer:     Transfer to start.
  * @param  fill:     1 to take the payload from the OUT ring buffer, which shall not be empty then.
  * @retval RTK_SUCCESS when started or nothing to do, otherwise the usbh_xfer_submit() error.
  */
static int usbh_uac_xfer_kick(usb_host_t *host, usbh_uac_buf_ctrl_t *buf_ctrl, __IO u8 *busy, usbh_xfer_t *xfer, u8 fill)
{
	int ret = RTK_SUCCESS;
	u8 claimed = 0U;

	usb_os_enter_critical();
	/* A bound xfer never leaves its pipe IDLE outside the ISR: one the core withdrew without completion,
	 * e.g. on a port reset, left the stream to nobody */
	if ((*busy == USBH_UAC_XFER_ISR) && (xfer->pipe != NULL) && usbh_pipe_is_idle(xfer->pipe)) {
		*busy = USBH_UAC_XFER_IDLE;
	}
	if ((buf_ctrl->next_xfer != 0U) && (*busy == USBH_UAC_XFER_IDLE) && ((fill == 0U) || !usb_ring_buf_is_empty(&(buf_ctrl->ring_buf)))) {
		*busy = USBH_UAC_XFER_KICK;
		claimed = 1U;
	}
	usb_os_exit_critical();

	if (claimed == 0U) {
		return RTK_SUCCESS;
	}

	if (fill != 0U) {
		ret = usbh_uac_isoc_out_fill(xfer, buf_ctrl);
	}
	if (ret == RTK_SUCCESS) {
		ret = usbh_xfer_submit(host, xfer);
	}

	usb_os_enter_critical();
	if ((ret == RTK_SUCCESS) && (buf_ctrl->next_xfer == 0U)) {
		/* Stopped meanwhile: the stop left the stream to this call */
		usbh_xfer_cancel(host, xfer);
	}
	if ((ret != RTK_SUCCESS) || (buf_ctrl->next_xfer == 0U)) {
		*busy = USBH_UAC_XFER_IDLE;
	} else if (*busy == USBH_UAC_XFER_KICK) {
		/* Not ended yet by a completion that found nothing to resubmit */
		*busy = USBH_UAC_XFER_ISR;
	} else {
		/* Already IDLE again */
	}
	usb_os_exit_critical();

	return ret;
}

/**
  * @brief  Stop a stream and withdraw its xfer, from task context.
  * @note   No completion runs for a withdrawn xfer. The channel is not halted: an ISOC transaction
  *         already on the bus ends within its (micro)frame, and the xfer buffers are freed only after
  *         usbh_pipe_close(). A usbh_uac_xfer_kick() in progress on another task withdraws
  *         its xfer itself, and is waited out, so on return no task uses the xfer any more.
  * @param  host:     Pointer to the USB host handle, NULL once the device is released.
  * @param  buf_ctrl: Buffer control of the stream.
  * @param  busy:     Stream owner flag, xfer_busy or fb_busy.
  * @param  xfer:     Transfer of the stream.
  * @retval void
  */
static void usbh_uac_xfer_stop(usb_host_t *host, usbh_uac_buf_ctrl_t *buf_ctrl, __IO u8 *busy, usbh_xfer_t *xfer)
{
	usb_os_enter_critical();
	buf_ctrl->next_xfer = 0U;
	if (*busy == USBH_UAC_XFER_ISR) {
		usbh_xfer_cancel(host, xfer);
		*busy = USBH_UAC_XFER_IDLE;
	}
	usb_os_exit_critical();

	/* A start between its claim and its submit, which never blocks for long */
	while (*busy == USBH_UAC_XFER_KICK) {
		usb_os_sleep_ms(1U);
	}
}

/**
  * @brief  Completion of an isochronous OUT (playback) transfer: send the next packet of the ring buffer.
  * @note   Channel ISR, inside the USB critical section: no blocking, allocation or logging. An empty ring
  *         buffer pauses the stream, usbh_uac_playback_queue() starts it again once it queues a packet.
  * @param  host: Pointer to the USB host handle.
  * @param  xfer: The OUT xfer.
  * @retval void
  */
static void usbh_uac_isoc_out_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = &(uac->isoc_out.buf_ctrl);

#if USBH_UAC_DEBUG
	pdata_ctrl->xfer_done_cnt++;
	if (xfer->status != RTK_SUCCESS) {
		pdata_ctrl->xfer_buf_err_cnt++;
	}
#endif

	/* A detach() on another core may NULL as_itf */
	if ((uac->isoc_out.as_itf != NULL) && (pdata_ctrl->next_xfer != 0U) && (usbh_uac_isoc_out_fill(xfer, pdata_ctrl) == RTK_SUCCESS) &&
		(usbh_xfer_submit(host, xfer) == RTK_SUCCESS)) {
		return;
	}

	pdata_ctrl->xfer_busy = USBH_UAC_XFER_IDLE;
}

/**
  * @brief  Completion of an isochronous IN (record) transfer: queue the received data and receive the next interval.
  * @note   Channel ISR, inside the USB critical section: no blocking, allocation or logging. A failed or empty
  *         interval is skipped; the stream goes on while recording.
  * @param  host: Pointer to the USB host handle.
  * @param  xfer: The IN xfer.
  * @retval void
  */
static void usbh_uac_isoc_in_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = &(uac->isoc_in.buf_ctrl);
	u32 len = xfer->actual_len;

	/* A detach() on another core may NULL as_itf */
	if ((uac->isoc_in.as_itf == NULL) || (pdata_ctrl->next_xfer == 0U)) {
		pdata_ctrl->xfer_busy = USBH_UAC_XFER_IDLE;
		return;
	}

#if USBH_UAC_DEBUG
	pdata_ctrl->xfer_done_cnt++;
	if (xfer->status != RTK_SUCCESS) {
		pdata_ctrl->xfer_buf_err_cnt++;
	} else if (len > 0U) {
		pdata_ctrl->last_xfer_len = len;
	} else {
		/* Empty interval */
	}
#endif

	if ((xfer->status == RTK_SUCCESS) && (len > 0U) && (!usb_ring_buf_is_full(&(pdata_ctrl->ring_buf)))) {
		usb_ring_buf_add_tail(&(pdata_ctrl->ring_buf), xfer->buf, len, 1);
		if (pdata_ctrl->sema_valid != 0U) {
			usb_os_sema_give(pdata_ctrl->isoc_sema);
		}
	}

	if (usbh_xfer_submit(host, xfer) == RTK_SUCCESS) {
#if USBH_UAC_DEBUG
		pdata_ctrl->xfer_start_cnt++;
#endif
		return;
	}

	pdata_ctrl->xfer_busy = USBH_UAC_XFER_IDLE;
}

/**
  * @brief  Decode a received feedback packet into the samples per playback packet.
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `usb_os_sema_take`) are not permitted.
  *         USB 2.0 5.12.4.2 sends 10.14 in 3 bytes at FS and 16.16 in 4 bytes at HS; some FS devices
  *         send 16.16 in 4 bytes, so a 4-byte value is tried as 16.16 first. A value outside the
  *         accepted range is dropped and the last valid one kept.
  * @param  as_itf: OUT AS interface, read once by the caller.
  * @param  xfer:   Completed feedback xfer.
  * @retval void
  */
static void usbh_uac_feedback_received(const usbh_uac_as_itf_info_t *as_itf, const usbh_xfer_t *xfer)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = &(uac->isoc_out.buf_ctrl);
	const u8 *buf = xfer->buf;
	u32 len = xfer->actual_len;
	u64 rate;
	u32 value;

#if USBH_UAC_FB_DEBUG
	pdata_ctrl->fb_rx_cnt++;
	pdata_ctrl->fb_raw_len = len;
	if (len >= USBH_UAC_FB_FS_LEN) {
		pdata_ctrl->fb_raw = (u32)buf[0] | ((u32)buf[1] << 8) | ((u32)buf[2] << 16) | ((len > USBH_UAC_FB_FS_LEN) ? ((u32)buf[3] << 24) : 0U);
	}
#endif

	if ((len < USBH_UAC_FB_FS_LEN) || (pdata_ctrl->fb_max == 0U)) {
		return;
	}

	value = (u32)buf[0] | ((u32)buf[1] << 8) | ((u32)buf[2] << 16);
	if (len > USBH_UAC_FB_FS_LEN) {
		rate = (u64)(value | ((u32)buf[3] << 24)) * as_itf->pipe.ep_interval;
		if ((rate >= pdata_ctrl->fb_min) && (rate <= pdata_ctrl->fb_max)) {
			pdata_ctrl->fb_rate = (u32)rate;
#if USBH_UAC_FB_DEBUG
			pdata_ctrl->fb_ok_cnt++;
#endif
			return;
		}
	}

	rate = (u64)(value << USBH_UAC_FB_FS_SHIFT) * as_itf->pipe.ep_interval;
	if ((rate >= pdata_ctrl->fb_min) && (rate <= pdata_ctrl->fb_max)) {
		pdata_ctrl->fb_rate = (u32)rate;
#if USBH_UAC_FB_DEBUG
		pdata_ctrl->fb_ok_cnt++;
#endif
	}
}

/**
  * @brief  Completion of a playback feedback transfer: take the value and poll the next feedback interval.
  * @note   Channel ISR, inside the USB critical section: no blocking, allocation or logging. The core
  *         schedules the next poll one feedback interval later; a failed one is skipped.
  * @param  host: Pointer to the USB host handle.
  * @param  xfer: The feedback xfer.
  * @retval void
  */
static void usbh_uac_feedback_done(usb_host_t *host, usbh_xfer_t *xfer)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = &(uac->isoc_out.buf_ctrl);
	/* Read once: a detach() on another core may NULL it */
	const usbh_uac_as_itf_info_t *as_itf = uac->isoc_out.as_itf;

	if ((as_itf != NULL) && (pdata_ctrl->next_xfer != 0U)) {
		if (xfer->status == RTK_SUCCESS) {
			usbh_uac_feedback_received(as_itf, xfer);
		}
		if (usbh_xfer_submit(host, xfer) == RTK_SUCCESS) {
			return;
		}
	}

	pdata_ctrl->fb_busy = USBH_UAC_XFER_IDLE;
}

#if USBH_UAC_FB_DEBUG
/**
  * @brief  Print the playback feedback statistics once per second, in task context.
  * @note   rx/ok: feedback packets received/taken; raw: last packet as received; rate: 16.16
  *         samples per packet used by the write path, nominal and accepted range; out: samples per
  *         second actually queued. With a working feedback rate differs from nominal and out
  *         follows the device clock.
  * @param  pdata_ctrl: OUT buffer control.
  * @param  queued: Bytes just queued by usbh_uac_playback_queue().
  * @retval void
  */
static void usbh_uac_feedback_dump(usbh_uac_buf_ctrl_t *pdata_ctrl, u32 queued)
{
	u32 now = usb_os_get_timestamp_ms();
	u32 elapsed;
	u32 rx;
	u32 ok;

	pdata_ctrl->fb_log_bytes += queued;
	elapsed = now - pdata_ctrl->fb_log_ms;
	if (elapsed < USBH_UAC_FB_LOG_INTERVAL_MS) {
		return;
	}

	rx = pdata_ctrl->fb_rx_cnt;
	ok = pdata_ctrl->fb_ok_cnt;
	pdata_ctrl->fb_rx_cnt = 0U;
	pdata_ctrl->fb_ok_cnt = 0U;

	RTK_LOGS(TAG, RTK_LOG_INFO, "FB rx %d ok %d raw %08x/%d rate %08x [%08x-%08x] out %d\n", rx, ok, pdata_ctrl->fb_raw, pdata_ctrl->fb_raw_len,
			 pdata_ctrl->fb_step, pdata_ctrl->fb_min, pdata_ctrl->fb_max,
			 (pdata_ctrl->frame_bytes != 0U) ? (u32)(((u64)pdata_ctrl->fb_log_bytes * 1000U) / pdata_ctrl->frame_bytes / elapsed) : 0U);

	pdata_ctrl->fb_log_ms = now;
	pdata_ctrl->fb_log_bytes = 0U;
}
#endif

/**
  * @brief  Device attach callback: parse configuration descriptors and open isochronous pipes.
  *         The control requests follow in setup().
  * @param  host: Pointer to the USB host handle.
  * @retval RTK_SUCCESS on success, or an error code if descriptor parsing fails.
  */
static int usbh_uac_attach(usb_host_t *host)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_channel_t *ch;
	usbh_uac_as_itf_info_t *as_itf;
	int status;
	u8 stream;

	uac->host = host;

	status = usbh_uac_parse_itf_desc(host);
	if (status != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Cfg parse fail\n");
		/* The core calls no detach() for a failed attach: unbind here, or the next attach
		 * would find the slots taken and keep this device's descriptors */
		usbh_uac_release_dev();
		return status;
	}
	usbh_uac_dump_cfgdesc();

	for (stream = USBH_UAC_PLAYBACK; stream <= USBH_UAC_RECORD; stream++) {
		ch = (stream == USBH_UAC_RECORD) ? &(uac->isoc_in) : &(uac->isoc_out);
		as_itf = ch->as_itf;
		if (as_itf == NULL) {
			continue;
		}
		usbh_uac_get_audio_format(as_itf);
		as_itf->choose_alt_idx = 0;
		if (usbh_pipe_open(host, &(as_itf->pipe), &(as_itf->itf_array[0].ep_desc), &usbh_uac_driver) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Open isoc %d pipe fail\n", stream);
			usbh_uac_release_dev();
			return -RTK_ERR_BADARG;
		}
		usbh_uac_data_xfer_init(stream, as_itf);
	}

	if ((uac->cb != NULL) && (uac->cb->attached != NULL)) {
		uac->cb->attached();
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Device detach callback: stop all isochronous transfers and notify the application.
  * @param  host: Pointer to the USB host handle (unused).
  * @retval None
  */
static void usbh_uac_detach(usb_host_t *host)
{
	usbh_uac_t *uac = &usbh_uac;
	UNUSED(host);

	/* Physical unplug reaches the driver only through detach() (the core does not call
	 * deinit()). Stop the streams and unbind this device so a re-attach parses fresh
	 * descriptors. The AS interface storage itself lives until usbh_uac_deinit(): an
	 * application thread may still hold a pointer into it at this point. A thread inside
	 * set_format/set_volume/set_mute/get_mute/get_volume holds alt_set_mutex, which the release
	 * below takes: the core already ended its control request with -RTK_ERR_IO and refuses new
	 * ones, so the sequence ends at once and the wait is short. */
	usbh_uac_record_stop();
	usbh_uac_playback_stop();
	usbh_uac_release_dev();

	if ((uac->cb != NULL) && (uac->cb->detached != NULL)) {
		uac->cb->detached();
	}
}

/**
  * @brief  Reset an AS interface to alt 0 (zero-bandwidth) and wait for it.
  * @note   itf_array[] only contains the non-zero-bandwidth alternates, so indexing it here would
  *         push a streaming alt to the device before the host is ready to receive isoc traffic.
  *         SET_INTERFACE(alt 0) is confirmation, not a state change: SET_CONFIGURATION already
  *         left every interface at alternate setting 0 (USB 2.0 9.1.1.5/9.4.5), so a device that
  *         STALLs it is still in the zero-bandwidth state asked for. The rejection is ignored.
  * @param  host:   Pointer to the USB host handle.
  * @param  as_itf: AS interface, NULL when the direction is absent.
  * @param  name:   "OUT" or "IN", for the log.
  * @retval RTK_SUCCESS, or -RTK_ERR_TIMEOUT when the device stopped answering.
  */
static int usbh_uac_reset_alt(usb_host_t *host, const usbh_uac_as_itf_info_t *as_itf, const char *name)
{
	int ret;

	if ((as_itf == NULL) || (as_itf->alt_setting_cnt == 0U)) {
		return RTK_SUCCESS;
	}

	ret = usbh_ctrl_set_itf_alt(host, as_itf->as_itf_num, 0U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "%s set alt0 err %d, ignore\n", name, ret);
	}

	return (ret == -RTK_ERR_TIMEOUT) ? ret : RTK_SUCCESS;
}

/**
  * @brief  Class setup callback, host task: scan the Feature Unit volume range of all channels
  *         (OUT then IN), read the UAC 2.0 Clock Source sampling frequencies (OUT then IN), reset
  *         both AS interfaces to alt 0, then fire cb->setup(). The requests are waited for in place.
  * @note   Every request is optional: a STALL, a short reply or a transfer error falls back as before. A
  *         request the device leaves unanswered for the whole control timeout ends the setup with
  *         -RTK_ERR_TIMEOUT: the core then drops the class instead of holding the host task on the remaining
  *         requests, as its setup watchdog did before. After an unplug every request fails at once.
  * @param  host: Pointer to the USB host handle.
  * @retval RTK_SUCCESS when setup is complete, -RTK_ERR_TIMEOUT when the device stopped answering.
  */
static int usbh_uac_setup(usb_host_t *host)
{
	usbh_uac_t *uac = &usbh_uac;
	int ret;

	/* Each step goes on only while the device answers, see the note above */
	ret = usbh_uac_scan_volume(host, USBH_UAC_PLAYBACK);
	if (ret == RTK_SUCCESS) {
		ret = usbh_uac_scan_volume(host, USBH_UAC_RECORD);
	}
	/* UAC 2.0 carries no rate in the format descriptor: ask the Clock Source */
	if ((ret == RTK_SUCCESS) && USBH_UAC_IS_V2(uac)) {
		ret = usbh_uac2_get_freq(host, uac->isoc_out.as_itf);
		if (ret == RTK_SUCCESS) {
			ret = usbh_uac2_get_freq(host, uac->isoc_in.as_itf);
		}
	}
	if (ret == RTK_SUCCESS) {
		ret = usbh_uac_reset_alt(host, uac->isoc_out.as_itf, "OUT");
	}
	if (ret == RTK_SUCCESS) {
		ret = usbh_uac_reset_alt(host, uac->isoc_in.as_itf, "IN");
	}
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Setup err %d\n", ret);
		return ret;
	}

	if ((uac->cb != NULL) && (uac->cb->setup != NULL)) {
		uac->cb->setup();
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Compute the byte size of the next isochronous packet using the fractional accumulator.
  *         Adds sample_rem to sample_accum; if the result reaches packet_rate, one extra
  *         sample is included (packet_size_large); otherwise packet_size_small is used.
  *         Saves the new accumulator value in last_sample_accum for rollback on ring-buffer full.
  * @param  pdata_ctrl: Pointer to the buffer control structure carrying the accumulator state.
  * @param  stream:     Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval Byte size of the next packet (packet_size_small or packet_size_large).
  */
static u32 usbh_uac_next_packet_size(usbh_uac_buf_ctrl_t *pdata_ctrl, u8 stream)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_as_itf_info_t *as_itf;
	u32 sample_accum = 0;
	u32 ret;

	if (stream == USBH_UAC_PLAYBACK) {
		as_itf = uac->isoc_out.as_itf;
	} else {
		as_itf = uac->isoc_in.as_itf;
	}

	/* as_itf may be freed/NULLed by a concurrent usbh_uac_detach(); fall back to mps. */
	if (as_itf == NULL) {
		return pdata_ctrl->mps;
	}

	/* Asynchronous playback: the device feedback, in 16.16 samples per packet, paces the stream.
	 * fb_step only changes when a packet is committed, so a staged packet keeps its size. A packet
	 * never exceeds a ring node, which set_format() sized for the largest feedback taken. */
	if (pdata_ctrl->fb_step != 0U) {
		sample_accum = pdata_ctrl->sample_accum + pdata_ctrl->fb_step;
		pdata_ctrl->last_sample_accum = sample_accum & USBH_UAC_FB_FRAC_MASK;
		ret = (sample_accum >> USBH_UAC_FB_FRAC_BITS) * pdata_ctrl->frame_bytes;
		if (ret > pdata_ctrl->node_size) {
			ret = pdata_ctrl->node_size - (pdata_ctrl->node_size % pdata_ctrl->frame_bytes);
		}
		return ret;
	}

	sample_accum = pdata_ctrl->sample_accum + pdata_ctrl->sample_rem;
	if (sample_accum >= pdata_ctrl->packet_rate) {
		sample_accum -= pdata_ctrl->packet_rate;
		ret = as_itf->packet_size_large;
	} else {
		ret = as_itf->packet_size_small;
	}

	pdata_ctrl->last_sample_accum = sample_accum;

	return ret;
}

/**
  * @brief  Commit the packet sized by the last usbh_uac_next_packet_size() and take the latest feedback.
  * @param  pdata_ctrl: Pointer to the OUT buffer control structure.
  * @retval void
  */
static void usbh_uac_commit_packet(usbh_uac_buf_ctrl_t *pdata_ctrl)
{
	u32 fb_rate = pdata_ctrl->fb_rate;

	pdata_ctrl->sample_accum = pdata_ctrl->last_sample_accum;
	/* The nominal remainder and the feedback fraction have different units: restart on a switch */
	if ((pdata_ctrl->fb_step == 0U) && (fb_rate != 0U)) {
		pdata_ctrl->sample_accum = 0U;
	}
	pdata_ctrl->fb_step = fb_rate;
}

/**
  * @brief  Write PCM data into the OUT ring buffer, packing input into fixed isochronous packet slots.
  *         Handles partial packets across calls using the ring_buf_partial_write_buf staging buffer.
  * @param  pdata_ctrl: Pointer to the buffer control structure.
  * @param  buffer:     Pointer to input PCM data buffer.
  * @param  size:       Number of bytes to write.
  * @param  written_len: Accumulated number of bytes actually written (updated in-place).
  * @note   Single writer: the ring buffer has one producer, this function, and one consumer, the ISR.
  * @retval 0 when all input was consumed, 1 when the ring buffer became full before consuming all input.
  */
static int usbh_uac_write_ring_buf(usbh_uac_buf_ctrl_t *pdata_ctrl, const u8 *buffer, u32 size, u32 *written_len)
{
	usbh_uac_t *uac = &usbh_uac;
	usb_ring_buf_t *handle = &(pdata_ctrl->ring_buf);
	u32 written_size = pdata_ctrl->written;
	u32 offset = 0;
	u32 xfer_len = 0;
	u32 can_copy_len;
	u32 copy_len;

	if (written_size != 0U) {
		xfer_len = usbh_uac_next_packet_size(pdata_ctrl, USBH_UAC_PLAYBACK);
		if (xfer_len <= written_size) {
			/* Staged bytes no longer fit the current packet geometry: drop them rather than
			 * underflowing can_copy_len below and writing past ring_buf_partial_write_buf. */
			pdata_ctrl->written = 0;
			written_size = 0;
		}
	}

	if (written_size != 0U) {
		can_copy_len = xfer_len - written_size; /* xfer_len set above whenever written_size != 0 */
		if (size >= can_copy_len && usb_ring_buf_is_full(handle)) {
			return 1;
		}

		copy_len = size < can_copy_len ? size : can_copy_len;

		usb_os_memcpy((void *)(uac->ring_buf_partial_write_buf + written_size), (const void *)buffer, copy_len);
		pdata_ctrl->written += copy_len;

		offset += copy_len;
		*written_len += copy_len;

		if (size >= can_copy_len) {
			/* The single writer saw room above and only the ISR consumes, so this can not
			 * fail; undo the staged copy anyway if it does, so nothing is counted twice */
			if (usb_ring_buf_add_tail(handle, uac->ring_buf_partial_write_buf, xfer_len, 1) != RTK_SUCCESS) {
				pdata_ctrl->written -= copy_len;
				*written_len -= copy_len;
				return 1;
			}
			size -= copy_len;
			usbh_uac_commit_packet(pdata_ctrl);
			pdata_ctrl->written = 0;
		} else {
			return 0;
		}
	}

	do {
		if (usb_ring_buf_is_full(handle)) {
			return 1;
		}

		xfer_len = usbh_uac_next_packet_size(pdata_ctrl, USBH_UAC_PLAYBACK);

		if (size >= xfer_len) {
			if (usb_ring_buf_add_tail(handle, buffer + offset, xfer_len, 1) != RTK_SUCCESS) {
				return 1;
			}

			*written_len += xfer_len;
			size -= xfer_len;
			offset += xfer_len;

			usbh_uac_commit_packet(pdata_ctrl);
		} else {
			break;
		}
	} while (1);

	if (size > 0U) {
		if (usb_ring_buf_is_full(handle)) {
			return 1;
		}

		/* offset is the length consumed above, the remainder starts there */
		usb_os_memcpy((void *)(uac->ring_buf_partial_write_buf), (const void *)(buffer + offset), size);
		pdata_ctrl->written = size;
		*written_len += size;
	}
	return 0;
}

/**
  * @brief  Read available IN packets from the ring buffer into the caller's buffer.
  *         Stops when the destination buffer cannot fit another full MPS packet or is full.
  * @param  buf_ctrl:      Pointer to the IN buffer control structure.
  * @param  buffer:        Destination buffer for received PCM data.
  * @param  size:          Capacity of the destination buffer in bytes.
  * @param  copy_len:      Accumulated bytes copied (updated in-place).
  * @retval 0 when no more data can be dequeued, non-zero to signal the caller to continue reading.
  */
static u32 usbh_uac_read_ring_buf(usbh_uac_buf_ctrl_t *buf_ctrl, u8 *buffer, u32 size, u32 *copy_len)
{
	usb_ring_buf_t *buf_list = &(buf_ctrl->ring_buf);
	u32 read_len;
	u8 valid = 0;

	do {
		/* should exit : 1) Enough data has been obtained; 2) the next data cannot be saved completely.
		 * The headroom to reserve is a whole ring node, not one mps: on a high-bandwidth endpoint a
		 * node holds a multi-transaction packet, and usb_ring_buf_remove_head() would truncate it to
		 * the space left in the caller's buffer and drop the remainder with the node. */
		if ((*copy_len >= size) || (*copy_len + buf_ctrl->node_size > size)) {
			return 0;
		}

		read_len = usb_ring_buf_remove_head(buf_list, buffer + *copy_len, (size - *copy_len), &valid);
		*copy_len += read_len;
	} while (!usb_ring_buf_is_empty(&(buf_ctrl->ring_buf)));

	/* should return 0 : enough data has been obtained; */
	if (*copy_len >= size) {
		return 0;
	}

	return 1;
}

/**
  * @brief  Deinitialize UAC endpoint buffer control structure
  * @param  buf_ctrl: Pointer to the UAC buffer control structure
  * @retval void
  */
static void usbh_uac_ep_buf_ctrl_deinit(usbh_uac_buf_ctrl_t *buf_ctrl)
{
	/* Bounded wait for any in-flight reader/writer to observe sema_valid=0
	 * and clear wait_sema. Without a timeout this loop deadlocks deinit
	 * if the waiter was killed or never gets a chance to run.
	 * usb_os_sleep_ms yields the CPU so the waiter can actually run. */
	u16 wait_ms = 10U; /* 10 ms total */

	buf_ctrl->mps = 0;
	buf_ctrl->node_size = 0;
	buf_ctrl->next_xfer = 0;

	/* No xfer completion runs any more: every caller stopped the stream and closed the pipe
	 * before, or never registered the class */

	/* The ring buffer and the packet geometry are rebuilt by the following ep_buf_ctrl_init(),
	 * so any bytes staged in ring_buf_partial_write_buf for the old packet size are stale: keep
	 * them and the next usbh_uac_playback_queue() would index the staging buffer past the new packet. */
	buf_ctrl->written = 0;
	buf_ctrl->sample_accum = 0;
	buf_ctrl->last_sample_accum = 0;
	buf_ctrl->fb_min = 0;
	buf_ctrl->fb_max = 0;
	buf_ctrl->fb_rate = 0;
	buf_ctrl->fb_step = 0;
#if USBH_UAC_FB_DEBUG
	buf_ctrl->fb_rx_cnt = 0;
	buf_ctrl->fb_ok_cnt = 0;
	buf_ctrl->fb_raw = 0;
	buf_ctrl->fb_raw_len = 0;
	buf_ctrl->fb_log_ms = usb_os_get_timestamp_ms();
	buf_ctrl->fb_log_bytes = 0;
#endif

	if (buf_ctrl->sema_valid != 0U) {
		buf_ctrl->sema_valid = 0;

		if (buf_ctrl->wait_sema != 0U) {
			usb_os_sema_give(buf_ctrl->isoc_sema);
		}
		while (buf_ctrl->wait_sema && wait_ms > 0U) {
			usb_os_sleep_ms(1U);
			wait_ms--;
		}
		/* Final handshake: if a waiter set wait_sema=1 right before the
		 * forced clear below, give the sema once more so the pending
		 * sema_take can complete safely, then sleep to let the waiter
		 * observe sema_valid==0 before we delete the semaphore. */
		buf_ctrl->wait_sema = 0;
		usb_os_sema_give(buf_ctrl->isoc_sema);
		usb_os_sleep_ms(1U);

		usb_os_sema_delete(buf_ctrl->isoc_sema);
	}
	usb_ring_buf_mgr_deinit(&(buf_ctrl->ring_buf));
}

/**
  * @brief  Unbind the attached device: close its pipes and forget its descriptors.
  * @note   Shared by detach() and a failed attach(). Runs under alt_set_mutex, so no sync API
  *         is inside a control sequence that reads what is cleared here. A sync API holding it is
  *         not waited for long: the core ended its request with -RTK_ERR_IO before detach() and
  *         refuses new ones, and every sequence ends at its first failed request. The AS interface
  *         storage is only unbound, never freed: usbh_uac_deinit() releases it once the
  *         application has stopped calling the class API.
  * @retval void
  */
static void usbh_uac_release_dev(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);
	u8 locked = 1U;

	/* The unbind cannot be skipped: a lock that gives up (OS unable to switch tasks) is
	 * reported and the device released anyway */
	if ((uac->alt_set_mutex != NULL) && (usb_os_lock(uac->alt_set_mutex) != RTK_SUCCESS)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Release lock fail\n");
		locked = 0U;
	}

	/* Close the pipes while host and as_itf still name them */
	usbh_uac_deinit_all_pipe();
	uac->isoc_out.as_itf = NULL;
	uac->isoc_in.as_itf = NULL;

	/* The next device may not support GET_MIN/GET_MAX: do not carry this one's range over */
	usb_os_memset((void *)uac->isoc_out.volume_info, 0x00, sizeof(uac->isoc_out.volume_info));
	usb_os_memset((void *)uac->isoc_in.volume_info, 0x00, sizeof(uac->isoc_in.volume_info));

	/* Reset AC parse accumulators so a re-attach re-populates terminals / feature units from
	 * index 0 (fixed in-struct arrays, so only the counts need clearing). out/in_best_idx are
	 * left as they are: the sync APIs index fu_controls[] with them before taking the lock,
	 * and find_best_ac() sets them again on the next attach. */
	ac_info->terminal_count = 0;
	ac_info->volume_ctrl_count = 0;
	ac_info->unit_count = 0;
	ac_info->clock_count = 0;
	uac->ip_version = USB_UAC_IP_VERSION_1;

	uac->host = NULL;

	if ((uac->alt_set_mutex != NULL) && (locked != 0U)) {
		usb_os_unlock(uac->alt_set_mutex);
	}
}

/**
  * @brief  Release every class resource allocated by usbh_uac_init().
  * @note   Safe on a partially initialized class: every member is NULL until allocated.
  * @retval void
  */
static void usbh_uac_free_resources(void)
{
	usbh_uac_t *uac = &usbh_uac;

	usbh_uac_ep_buf_ctrl_deinit(&(uac->isoc_out.buf_ctrl));
	usbh_uac_ep_buf_ctrl_deinit(&(uac->isoc_in.buf_ctrl));

	uac->isoc_out.as_itf = NULL;
	uac->isoc_in.as_itf = NULL;
	usb_os_mfree((void *)uac->isoc_out.as_itf_mem);
	uac->isoc_out.as_itf_mem = NULL;
	usb_os_mfree((void *)uac->isoc_in.as_itf_mem);
	uac->isoc_in.as_itf_mem = NULL;

	usb_os_mfree((void *)uac->isoc_out.xfer_buf);
	uac->isoc_out.xfer_buf = NULL;
	usb_os_mfree((void *)uac->isoc_in.xfer_buf);
	uac->isoc_in.xfer_buf = NULL;

	usb_os_mfree((void *)uac->ring_buf_partial_write_buf);
	uac->ring_buf_partial_write_buf = NULL;

	usb_os_mfree((void *)uac->fb_buf);
	uac->fb_buf = NULL;

	usb_os_mfree((void *)uac->audio_ctrl_buf);
	uac->audio_ctrl_buf = NULL;

	if (uac->alt_set_mutex != NULL) {
		usb_os_lock_delete(uac->alt_set_mutex);
		uac->alt_set_mutex = NULL;
	}
}

/**
  * @brief  Initialize UAC endpoint buffer control structure
  * @param  buf_ctrl: Pointer to the UAC buffer control structure
  * @param  pipe: Pointer to pipe parameters structure
  * @param  packet_size: Largest audio packet this alt setting produces, in bytes
  * @retval Status
  */
static int usbh_uac_ep_buf_ctrl_init(usbh_uac_buf_ctrl_t *buf_ctrl, usbh_pipe_t *pipe, u16 packet_size)
{
	int ret = -RTK_ERR_NOMEM;
	u8 buf_list_cnt;
	u16 node_size;

	buf_list_cnt = buf_ctrl->frame_cnt;
	buf_ctrl->mps = pipe->ep_mps;

	if (buf_list_cnt == 0 || buf_ctrl->mps == 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Err param: cnt=%d, mps=%d\n", buf_list_cnt, buf_ctrl->mps);
		return ret;
	}

	/* USB 2.0 5.6.3: a high-bandwidth isochronous endpoint may move up to three transactions
	 * per service interval, so one audio packet can be larger than a single wMaxPacketSize -
	 * usbh_uac_set_format() accepts any packet up to ep_mps * ep_trans. A ring node must therefore be
	 * sized for the whole packet, not for one transaction: usb_ring_buf_add_tail() silently
	 * truncates anything longer than node_size, which would drop the tail of every packet and
	 * progressively shift the audio stream. */
	node_size = (packet_size > buf_ctrl->mps) ? packet_size : buf_ctrl->mps;
	buf_ctrl->node_size = node_size;

	ret = usb_ring_buf_mgr_init(&(buf_ctrl->ring_buf), buf_list_cnt, node_size, 1);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Ring buf init fail\n");
		return ret;
	}

	if (usb_os_sema_create(&(buf_ctrl->isoc_sema)) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "ISOC sema create fail\n");
		usb_ring_buf_mgr_deinit(&(buf_ctrl->ring_buf));
		buf_ctrl->isoc_sema = NULL;
		buf_ctrl->sema_valid = 0;
		return -RTK_ERR_NOMEM;
	}
	buf_ctrl->sema_valid = 1;

	return RTK_SUCCESS;
}

/**
  * @brief  Open the feedback pipe of a playback alternate setting, if it has one.
  * @note   Without a usable feedback endpoint the stream runs at the nominal rate. UAC1 4.6.2.1
  *         gives a FS feedback period of 2^bRefresh frames; a HS device paces it by bInterval. The core
  *         schedules the feedback xfer by the resulting ep_interval.
  * @param  host:    Pointer to the USB host handle.
  * @param  as_itf:  OUT AS interface.
  * @param  alt_idx: Index into itf_array[] of the alternate setting.
  * @retval 1 when the feedback pipe is open, 0 otherwise.
  */
static u8 usbh_uac_open_feedback_pipe(usb_host_t *host, usbh_uac_as_itf_info_t *as_itf, u8 alt_idx)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_as_itf_alt_info_t *alt = &(as_itf->itf_array[alt_idx]);
	usbh_pipe_t *pipe = &(as_itf->fb_pipe);

	if ((uac->fb_buf == NULL) || (alt->fb_ep_desc.bEndpointAddress == 0U)) {
		return 0U;
	}

	if ((alt->fb_ep_desc.wMaxPacketSize < USBH_UAC_FB_FS_LEN) || (alt->fb_ep_desc.wMaxPacketSize > USBH_UAC_FB_BUF_LEN)) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "FB EP%02x bad MPS %d\n", alt->fb_ep_desc.bEndpointAddress, alt->fb_ep_desc.wMaxPacketSize);
		return 0U;
	}

	if (usbh_pipe_open(host, pipe, &(alt->fb_ep_desc), &usbh_uac_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "FB EP%02x open fail\n", alt->fb_ep_desc.bEndpointAddress);
		pipe->pipe_num = 0U;
		return 0U;
	}

	if ((usbh_dev_get_speed(host) != USB_SPEED_HIGH) && (alt->fb_refresh != 0U) && (alt->fb_refresh <= USBH_UAC_FB_REFRESH_MAX)) {
		pipe->ep_interval = (u16)(1U << alt->fb_refresh);
	}

	usbh_uac_xfer_init(&(uac->fb_xfer), pipe, uac->fb_buf, USBH_UAC_FB_BUF_LEN, pipe->ep_mps, usbh_uac_feedback_done);

	RTK_LOGS(TAG, RTK_LOG_INFO, "FB EP%02x MPS %d itv %d\n", pipe->ep_addr, pipe->ep_mps, pipe->ep_interval);

	return 1U;
}

/**
  * @brief  Wait for an isochronous buffer to become available and check USB transfer status.
  * @param  pdata_ctrl: Pointer to the USB UAC buffer control structure.
  * @param  timeout_ms:  Time out
  * @param  waited_ms:  Optional out parameter receiving the time actually spent waiting, in ms.
  *                     Lets a caller that loops on this helper charge each wait against one
  *                     overall budget instead of granting the full timeout again per iteration.
  *                     May be NULL when the caller does not track a budget.
  * @retval RTK_SUCCESS once signaled, -RTK_ERR_TIMEOUT when timeout_ms ran out, -RTK_ERR_IO when the device
  *         is gone and -RTK_ERR_BUSY when the stream was torn down during the wait.
  */
static int usbh_uac_wait_isoc_with_status_check(usbh_uac_buf_ctrl_t *pdata_ctrl, uint32_t timeout_ms, u32 *waited_ms)
{
	int ret = -RTK_ERR_TIMEOUT;
	u32 elapsed = 0;
	u32 wait_time = 0;

	while (elapsed < timeout_ms) {
		if (usbh_uac_usb_status_check() != RTK_SUCCESS) {
			pdata_ctrl->wait_sema = 0;
			ret = -RTK_ERR_IO;
			goto exit;
		}

		wait_time = (timeout_ms - elapsed > USBH_UAC_WAIT_SLICE_MS) ? USBH_UAC_WAIT_SLICE_MS : (timeout_ms - elapsed);

		pdata_ctrl->wait_sema = 1;
		if (usb_os_sema_take(pdata_ctrl->isoc_sema, wait_time) == RTK_SUCCESS) {
			pdata_ctrl->wait_sema = 0;
			/* Charge the whole slice: the semaphore may have been given at any point inside it
			 * and the OS does not report when, so this over-counts by less than one slice. */
			elapsed += wait_time;
			if (pdata_ctrl->sema_valid == 0U) {
				ret = -RTK_ERR_BUSY;
				goto exit;
			}
			ret = RTK_SUCCESS;
			goto exit;
		}

		elapsed += wait_time;
	}

	pdata_ctrl->wait_sema = 0;

exit:
	if (waited_ms != NULL) {
		*waited_ms = elapsed;
	}
	return ret;
}

/**
  * @brief  Validate the audio stream argument and ensure the corresponding Audio
  *         Control Feature Unit was discovered during attach. Without a valid
  *         FU index, the Feature Unit requests of the sync APIs would
  *         dereference fu_controls[(u8)-1].
  * @param  stream: Audio stream to validate.
  * @retval RTK_SUCCESS if usable, -RTK_ERR_BADARG otherwise.
  */
static int usbh_uac_check_stream(u8 stream)
{
	usbh_uac_t *uac = &usbh_uac;
	int ret = RTK_SUCCESS;

	if ((stream != USBH_UAC_PLAYBACK) && (stream != USBH_UAC_RECORD)) {
		ret = -RTK_ERR_BADARG;
	} else if ((stream == USBH_UAC_PLAYBACK) && (uac->ac_isoc_desc.out_best_idx == (u8) - 1)) {
		ret = -RTK_ERR_BADARG;
	} else if ((stream == USBH_UAC_RECORD) && (uac->ac_isoc_desc.in_best_idx == (u8) - 1)) {
		ret = -RTK_ERR_BADARG;
	} else {
		/* The stream is valid and a Feature Unit was found */
	}

	return ret;
}

/**
  * @brief  Verify the active Feature Unit advertises a given control bit on at
  *         least the master channel. Used by set/get_volume/mute to fail fast
  *         when the FU does not support the requested control instead of
  *         silently returning RTK_SUCCESS without ever issuing a transfer.
  * @param  stream:      Audio stream to check.
  * @param  control_bit: USB_UAC1_CONTROL_VOLUME or USB_UAC1_CONTROL_MUTE.
  * @retval RTK_SUCCESS if supported, -RTK_ERR_BADARG otherwise.
  */
static int usbh_uac_check_capability(u8 stream, u16 control_bit)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac = &uac->ac_isoc_desc;
	usbh_uac_fu_info_t *fu;
	u8 idx = (stream == USBH_UAC_PLAYBACK) ? ac->out_best_idx : ac->in_best_idx;
	u8 i;

	if (idx == (u8) - 1) {
		return -RTK_ERR_BADARG;
	}
	fu = &ac->fu_controls[idx];
	for (i = 0; i <= fu->num_channels; i++) {
		if ((fu->bma_controls[i] & control_bit) != 0U) {
			return RTK_SUCCESS;
		}
	}
	return -RTK_ERR_BADARG;
}

/**
  * @brief  Take alt_set_mutex for a control sequence of a sync API on a set up device.
  * @note   Task context. The device is checked again under the lock: detach() takes it before it
  *         unbinds host and the AS interfaces, so both stay those of the set up device until the
  *         caller unlocks. The caller runs its requests in its own thread, see usbh_ctrl_xfer().
  * @param  host:      Output, the host handle to issue the requests on.
  * @param  not_ready: Status returned when no device is set up.
  * @retval RTK_SUCCESS with alt_set_mutex held, -RTK_ERR_BADARG from an ISR or before init,
  *         -RTK_ERR_BUSY if the lock can not be taken, not_ready with no device set up.
  */
static int usbh_uac_ctrl_lock(usb_host_t **host, int not_ready)
{
	usbh_uac_t *uac = &usbh_uac;

	if (usb_os_is_in_interrupt() || (uac->alt_set_mutex == NULL)) {
		return -RTK_ERR_BADARG;
	}

	if (usbh_uac_usb_status_check() != RTK_SUCCESS) {
		return not_ready;
	}

	if (usb_os_lock(uac->alt_set_mutex) != RTK_SUCCESS) {
		return -RTK_ERR_BUSY;
	}

	*host = uac->host;
	if (!usbh_uac_dev_is_configured(*host)) {
		usb_os_unlock(uac->alt_set_mutex);
		return not_ready;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Map the result of a control sequence onto the status the sync volume and mute APIs report.
  * @param  ret: Status of the last request of the sequence.
  * @retval -RTK_ERR_BADARG for a STALL, RTK_FAIL for a transfer error or a device that left, ret otherwise.
  */
static int usbh_uac_ctrl_status(int ret)
{
	if (ret == -RTK_ERR_USB_STALL) {
		return -RTK_ERR_BADARG;
	}
	if (ret == -RTK_ERR_IO) {
		return RTK_FAIL;
	}

	return ret;
}

/**
  * @brief  Store the sampling frequencies a UAC 2.0 Clock Source reported into every alternate setting.
  * @note   UAC2 5.2.3.3: a layout 3 RANGE block is wNumSubRanges followed by dMIN/dMAX/dRES per
  *         subrange; a subrange with dMIN == dMAX is one discrete rate. A single real range is kept
  *         as a continuous range, several are reduced to their bounds. The clock is shared by every
  *         alternate setting of the interface (UAC2 3.13.1).
  * @param  as_itf:  AS interface.
  * @param  buf:     Received parameter block; a single dCUR when is_cur is set.
  * @param  len:     Bytes received.
  * @param  is_cur:  1 when buf holds the 4-byte CUR value instead of a RANGE block.
  * @retval void
  */
static void usbh_uac2_store_freq(usbh_uac_as_itf_info_t *as_itf, const u8 *buf, u32 len, u8 is_cur)
{
	u32 freq[USBH_UAC_FREQ_FORMAT_MAX] = {0};
	const u8 *sub;
	u32 dmin;
	u32 dmax;
	u16 num;
	u16 k;
	u8 cnt = 0U;
	u8 continuous = 0U;
	u8 i;

	if (is_cur != 0U) {
		freq[0] = USBH_LE32(buf);
		cnt = (freq[0] != 0U) ? 1U : 0U;
	} else {
		num = USBH_LE16(buf);
		if ((u32)num > ((len - USBH_UAC2_RANGE_HEADER_LEN) / USBH_UAC2_FREQ_SUBRANGE_LEN)) {
			num = (u16)((len - USBH_UAC2_RANGE_HEADER_LEN) / USBH_UAC2_FREQ_SUBRANGE_LEN);
		}
		for (k = 0U; (k < num) && (cnt < USBH_UAC_FREQ_FORMAT_MAX); k++) {
			sub = &buf[USBH_UAC2_RANGE_HEADER_LEN + ((u32)k * USBH_UAC2_FREQ_SUBRANGE_LEN)];
			dmin = USBH_LE32(sub);
			dmax = USBH_LE32(&sub[4]);
			if ((dmin == 0U) || (dmin > dmax)) {
				continue;
			}
			if ((dmin != dmax) && (num == 1U)) {
				freq[0] = dmin;
				freq[1] = dmax;
				cnt = USBH_UAC_SAM_FREQ_RANGE_CNT;
				continuous = 1U;
				break;
			}
			freq[cnt++] = dmin;
			if ((dmin != dmax) && (cnt < USBH_UAC_FREQ_FORMAT_MAX)) {
				freq[cnt++] = dmax;
			}
		}
	}

	if (cnt == 0U) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "AS itf %d no freq\n", as_itf->as_itf_num);
	}

	for (i = 0U; i < as_itf->alt_setting_cnt; i++) {
		usbh_uac_format_cfg_t *fmt = &(as_itf->itf_array[i].format_info);
		/* An alt setting without a usable sample size stays without format */
		if (fmt->bit_width == 0U) {
			continue;
		}
		usb_os_memcpy((void *)fmt->freq, (const void *)freq, (u32)cnt * sizeof(u32));
		fmt->freq_cnt = cnt;
		fmt->freq_continuous = continuous;
	}

	usbh_uac_get_audio_format(as_itf);
}

/**
  * @brief  Read the sampling frequencies of the Clock Source clocking a UAC 2.0 AS interface.
  * @note   Host task, from setup(). RANGE first; a device that refuses it is asked for CUR, its one
  *         running rate. Every failure is optional: the interface is then left without formats.
  * @param  host:   Pointer to the USB host handle.
  * @param  as_itf: AS interface, NULL when the direction is absent.
  * @retval RTK_SUCCESS, or -RTK_ERR_TIMEOUT when the device stopped answering.
  */
static int usbh_uac2_get_freq(usb_host_t *host, usbh_uac_as_itf_info_t *as_itf)
{
	usbh_uac_t *uac = &usbh_uac;
	u32 len = 0U;
	int ret;

	if ((as_itf == NULL) || (as_itf->clock_id == 0U)) {
		return RTK_SUCCESS;
	}

	ret = usbh_uac2_clock_ctrl(host, USB_D2H, USB_UAC_REQ_RANGE, as_itf->clock_id, USBH_UAC2_FREQ_RANGE_LEN, &len);
	if ((ret == RTK_SUCCESS) && (len >= (USBH_UAC2_RANGE_HEADER_LEN + USBH_UAC2_FREQ_SUBRANGE_LEN))) {
		usbh_uac2_store_freq(as_itf, uac->audio_ctrl_buf, len, 0U);
		return RTK_SUCCESS;
	}
	RTK_LOGS(TAG, RTK_LOG_WARN, "Clk %d range err %d\n", as_itf->clock_id, ret);
	if (ret == -RTK_ERR_TIMEOUT) {
		return ret;
	}

	ret = usbh_uac2_clock_ctrl(host, USB_D2H, USB_UAC_REQ_CUR, as_itf->clock_id, USBH_UAC2_FREQ_CUR_LEN, &len);
	if ((ret == RTK_SUCCESS) && (len >= USBH_UAC2_FREQ_CUR_LEN)) {
		usbh_uac2_store_freq(as_itf, uac->audio_ctrl_buf, len, 1U);
		return RTK_SUCCESS;
	}
	RTK_LOGS(TAG, RTK_LOG_WARN, "Clk %d cur err %d\n", as_itf->clock_id, ret);

	return (ret == -RTK_ERR_TIMEOUT) ? ret : RTK_SUCCESS;
}

/**
  * @brief  Start or restart the playback streams, from usbh_uac_playback_start() or usbh_uac_playback_queue(): the OUT one its completion paused on an empty
  *         ring, and either one whose resubmit failed, e.g. across a port suspend. A no-op while they run.
  * @note   A failed start is retried by the next call, the queued packets are kept.
  * @retval void
  */
static void usbh_uac_playback_kick(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = &(uac->isoc_out.buf_ctrl);
	/* Read once: a detach in the host task on another core may clear them meanwhile */
	usb_host_t *host = uac->host;
	const usbh_uac_as_itf_info_t *as_itf = uac->isoc_out.as_itf;

	if ((host == NULL) || (as_itf == NULL)) {
		return;
	}
	if (usbh_uac_xfer_kick(host, pdata_ctrl, &(pdata_ctrl->xfer_busy), &(uac->isoc_out.xfer), 1U) != RTK_SUCCESS) {
		/* Retried by the next call */
	}
	if ((as_itf->fb_pipe.pipe_num != 0U) && (usbh_uac_xfer_kick(host, pdata_ctrl, &(pdata_ctrl->fb_busy), &(uac->fb_xfer), 0U) != RTK_SUCCESS)) {
		/* The stream goes on at the last feedback rate, or the nominal one */
	}
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Classify why a stream can not move data right now.
  * @param  buf_ctrl: Buffer control of the stream.
  * @retval RTK_SUCCESS when the stream runs, -RTK_ERR_IO when the device is gone, -RTK_ERR_BUSY when the
  *         stream is not started.
  */
static int usbh_uac_stream_status(const usbh_uac_buf_ctrl_t *buf_ctrl)
{
	if (usbh_uac_usb_status_check() != RTK_SUCCESS) {
		return -RTK_ERR_IO;
	}
	if ((buf_ctrl->next_xfer == 0U) || (buf_ctrl->sema_valid == 0U)) {
		return -RTK_ERR_BUSY;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Write PCM audio data to the playback ring buffer for isochronous OUT transmission.
  *         If the buffer is full and timeout_ms > 0, blocks until space is available or the
  *         timeout expires; if timeout_ms == 0, returns immediately when the buffer is full.
  * @param  buffer:     Pointer to the PCM data to transmit.
  * @param  size:       Number of bytes to write.
  * @param  timeout_ms: Maximum time to wait for buffer space, in milliseconds; 0 for non-blocking.
  * @retval Bytes queued, 0 when the buffer stayed full, or a negative RTK error, see usbh_uac.h.
  */
int usbh_uac_playback_queue(const u8 *buffer, u32 size, u32 timeout_ms)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = &(uac->isoc_out.buf_ctrl);
	u32 written_len = 0;
	u32 try_len, just_written;
	int status;
	u8 need_wait = 0, last_zero = 0;

	if ((buffer == NULL) || (size > USBH_UAC_RW_LEN_MAX) || (uac->isoc_out.as_itf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	status = usbh_uac_stream_status(pdata_ctrl);
	if (status != RTK_SUCCESS) {
		return status;
	}

	/* A ring left full by a stream that paused can only drain once it runs again */
	usbh_uac_playback_kick();

	while ((written_len < size) && (pdata_ctrl->next_xfer != 0U)) {
		need_wait = 0;

		if ((usb_ring_buf_is_full(&(pdata_ctrl->ring_buf))) || (last_zero != 0U)) {
			if (timeout_ms == 0U) {
				break;
			}
			need_wait = 1;
		}

		if (need_wait != 0U) {
			/* timeout_ms bounds each wait for ring space, not the whole call: a stream larger
			 * than the ring is queued in full as long as the device keeps consuming */
			status = usbh_uac_wait_isoc_with_status_check(pdata_ctrl, timeout_ms, NULL);
			if (status != RTK_SUCCESS) {
				break;
			}
			last_zero = 0;
		}

		try_len = size - written_len;
		just_written = 0;

		if ((usbh_uac_write_ring_buf(pdata_ctrl, buffer + written_len, try_len, &just_written) != 0) && (just_written == 0U)) {
			//ring full: wait sema and retry
			last_zero = 1;
		}

		written_len += just_written;

		/* Before waiting for room again, or returning */
		usbh_uac_playback_kick();
	}

#if USBH_UAC_FB_DEBUG
	usbh_uac_feedback_dump(pdata_ctrl, written_len);
#endif

	/* Report what was queued before the stream ended: the data is committed. Otherwise tell
	 * a stall on a running stream (0) from one that stopped or lost its device. */
	if (written_len == 0U) {
		status = usbh_uac_stream_status(pdata_ctrl);
		if (status != RTK_SUCCESS) {
			return status;
		}
	}

	return (int)written_len;
}
/**
  * @brief  Read PCM audio data from the recording ring buffer captured by isochronous IN transfers.
  *         If the buffer is empty and timeout_ms > 0, blocks until data arrives or the timeout
  *         expires; if timeout_ms == 0, returns immediately when the buffer is empty.
  * @param  buffer:      Pointer to the destination buffer for received PCM data.
  * @param  size:        Capacity of the destination buffer in bytes.
  * @param  timeout_ms: Maximum time to wait for data, in milliseconds; 0 for non-blocking.
  * @retval Bytes read, 0 when no data arrived in time, or a negative RTK error, see usbh_uac.h.
  */
int usbh_uac_record_dequeue(u8 *buffer, u32 size, u32 timeout_ms)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *buf_ctrl = &(uac->isoc_in.buf_ctrl);
	usb_host_t *host;
	u32 copy_len = 0;
	int status;

	if ((buffer == NULL) || (size > USBH_UAC_RW_LEN_MAX) || (uac->isoc_in.as_itf == NULL)) {
		return -RTK_ERR_BADARG;
	}

	status = usbh_uac_stream_status(buf_ctrl);
	if (status != RTK_SUCCESS) {
		return status;
	}

	/* Restart a stream whose resubmit failed in the completion, e.g. across a port suspend; a no-op while it
	 * runs. A failed start is retried on the next call, what the ring holds is read meanwhile. */
	host = uac->host;
	if ((host != NULL) && (usbh_uac_xfer_kick(host, buf_ctrl, &(buf_ctrl->xfer_busy), &(uac->isoc_in.xfer), 0U) != RTK_SUCCESS)) {
		RTK_LOGS(TAG, RTK_LOG_DEBUG, "RX restart fail\n");
	}

	if (timeout_ms == 0) {
		if (!usb_ring_buf_is_empty(&(buf_ctrl->ring_buf))) {
			usbh_uac_read_ring_buf(buf_ctrl, buffer, size, &copy_len);
		}
	} else {
		u32 elapsed = 0;
		u32 waited;

		do {
			if (usb_ring_buf_is_empty(&(buf_ctrl->ring_buf))) {
				/* timeout_ms is the budget for the whole call, not per wait. A sparse capture
				 * stream delivers a packet, fails to fill size, and empties the ring again; giving
				 * the full timeout to every iteration would let this block the caller without any
				 * upper bound, contrary to the timeout this API documents. */
				if (elapsed >= timeout_ms) {
					break;
				}
				waited = 0;
				status = usbh_uac_wait_isoc_with_status_check(buf_ctrl, timeout_ms - elapsed, &waited);
				elapsed += waited;
				if (status != RTK_SUCCESS) {
					break;
				}
				/* If deinit started while we waited, do not touch resources */
				if (buf_ctrl->sema_valid == 0U) {
					break;
				}
			} else {
				/* if did not read any pkt, loop to check the wr/rd pos*/
				if (usbh_uac_read_ring_buf(buf_ctrl, buffer, size, &copy_len) == 0U) {
					break;
				}
			}
		} while (buf_ctrl->next_xfer != 0U);

		/* Defensive clear: covers the next_xfer==0 exit and any future code path
		 * that could leave wait_sema set, so stop_record won't give the
		 * semaphore unnecessarily. */
		buf_ctrl->wait_sema = 0;
	}

	/* Same reporting as usbh_uac_playback_queue(): data read is returned even if the stream ended */
	if (copy_len == 0U) {
		status = usbh_uac_stream_status(buf_ctrl);
		if (status != RTK_SUCCESS) {
			return status;
		}
	}

	return (int)copy_len;
}
/**
  * @brief  Start UAC device play
  * @param  void
  * @retval void
  */
void usbh_uac_playback_start(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *buf_ctrl = &(uac->isoc_out.buf_ctrl);

	if (usbh_uac_usb_status_check() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Dev not ready\n");
		return;
	}

	if ((uac->host == NULL) || (uac->isoc_out.as_itf == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No ISOC OUT interface\n");
		return;
	}

#if USBH_UAC_DEBUG
	usbh_uac_reset_test_cnt();
	usbh_uac_reset_isr_time();
#endif

	buf_ctrl->next_xfer = 1;
	/* Poll the feedback from now on; the data starts with the first packet queued, or with what a
	 * previous playback left in the ring */
	usbh_uac_playback_kick();
}
/**
  * @brief  Stop isochronous OUT (playback) and feedback transfers: clear next_xfer and withdraw the xfers.
  * @retval void
  */
void usbh_uac_playback_stop(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *buf_ctrl = &(uac->isoc_out.buf_ctrl);
	usb_host_t *host = uac->host;

	usbh_uac_xfer_stop(host, buf_ctrl, &(buf_ctrl->xfer_busy), &(uac->isoc_out.xfer));
	usbh_uac_xfer_stop(host, buf_ctrl, &(buf_ctrl->fb_busy), &(uac->fb_xfer));

	if ((buf_ctrl->sema_valid != 0U) && (buf_ctrl->wait_sema != 0U)) {
		usb_os_sema_give(buf_ctrl->isoc_sema);
	}

#if USBH_UAC_DEBUG
	usbh_uac_reset_test_cnt();
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC stop playback\n");
#endif
}
/**
  * @brief  Start isochronous IN (recording) transfers.
  *         Sets next_xfer and submits the first IN xfer; its completion keeps the stream going.
  * @retval void
  */
void usbh_uac_record_start(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *buf_ctrl = &(uac->isoc_in.buf_ctrl);
	usb_host_t *host;

	if (usbh_uac_usb_status_check() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Dev not ready\n");
		return;
	}

	/* Read once: a detach in the host task on another core may clear them meanwhile */
	host = uac->host;
	if ((host == NULL) || (uac->isoc_in.as_itf == NULL)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "No ISOC IN interface\n");
		return;
	}

#if USBH_UAC_DEBUG
	usbh_uac_reset_test_cnt();
	usbh_uac_reset_isr_time();
	RTK_LOGS(TAG, RTK_LOG_INFO, "UAC start capture\n");
#endif

	buf_ctrl->next_xfer = 1;
	if (usbh_uac_xfer_kick(host, buf_ctrl, &(buf_ctrl->xfer_busy), &(uac->isoc_in.xfer), 0U) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "RX start fail\n");
	}
}
/**
  * @brief  Stop isochronous IN (recording) transfers: clear next_xfer and withdraw the xfer.
  * @retval void
  */
void usbh_uac_record_stop(void)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *buf_ctrl = &(uac->isoc_in.buf_ctrl);

	usbh_uac_xfer_stop(uac->host, buf_ctrl, &(buf_ctrl->xfer_busy), &(uac->isoc_in.xfer));

	if ((buf_ctrl->sema_valid != 0U) && (buf_ctrl->wait_sema != 0U)) {
		usb_os_sema_give(buf_ctrl->isoc_sema);
	}

#if USBH_UAC_DEBUG
	usbh_uac_reset_test_cnt();
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "UAC stop capture\n");
#endif
}
/**
  * @brief  Synchronously set the playback or recording volume.
  *         Iterates SET_CUR(VOLUME) over master + every individual channel of the active
  *         Feature Unit in the caller thread, and returns once the full sequence is done.
  *         The percentage is converted to device dB units using the cached vol_min/vol_max range.
  * @note   Values above 100 are silently clamped to 100; the device sees the
  *         clamped value, no error is returned. The sequence ends at the first channel that fails.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  volume: Volume percentage, 0-100 (clamped if higher).
  * @retval RTK_SUCCESS on success, -RTK_ERR_BUSY if the USB connection is not ready,
  *         -RTK_ERR_BADARG on invalid stream, a STALL, or if the active Feature Unit
  *         does not advertise the Volume control,
  *         -RTK_ERR_TIMEOUT if the device did not respond,
  *         RTK_FAIL on a transfer error or if the device disconnected mid-operation.
  */
int usbh_uac_set_volume(u8 stream, u8 volume)
{
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_fu_info_t *info;
	const usbh_uac_volume_info_t *volume_info;
	usb_host_t *host;
	u8 percent = (volume > 100U) ? 100U : volume;
	u16 db;
	u8 ch;
	int ret;

	if (usbh_uac_check_stream(stream) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}
	if (usbh_uac_check_capability(stream, USB_UAC1_CONTROL_VOLUME) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_uac_ctrl_lock(&host, -RTK_ERR_BUSY);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	info = usbh_uac_get_volume_ctrl_info(stream);
	volume_info = (stream == USBH_UAC_RECORD) ? uac->isoc_in.volume_info : uac->isoc_out.volume_info;
	/* Walk bma_controls[0..num_channels]: ch=0 is master, ch>0 are per-channel.
	   bma_controls indexes 1:1 with the UAC1 bmaControls array, so master and
	   per-channel use the same iteration. */
	for (ch = 0U; (info != NULL) && (ch <= info->num_channels); ch++) {
		if ((info->bma_controls[ch] & USB_UAC1_CONTROL_VOLUME) == 0U) {
			continue;
		}
		if (volume_info[ch].range_valid == 0U) {
			/* No usable range to map the percent onto: leave this channel as it is */
			RTK_LOGS(TAG, RTK_LOG_WARN, "Skip vol ch%d: no range\n", ch);
			continue;
		}
		db = (u16)usbh_uac_volume_to_db(&(volume_info[ch]), percent);
		uac->audio_ctrl_buf[0] = (u8)(db & 0xFFU);
		uac->audio_ctrl_buf[1] = (u8)((db >> 8) & 0xFFU);
		ret = usbh_uac_fu_ctrl(host, stream, USB_H2D, USB_UAC1_SET_CUR, USB_UAC_FU_VOLUME, ch, 2U);
		if (ret != RTK_SUCCESS) {
			/* The first failure ends the sequence: a device that left fails every channel at once */
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Set volume ch%d err %d\n", ch, ret);
			break;
		}
	}

	usb_os_unlock(uac->alt_set_mutex);
	return usbh_uac_ctrl_status(ret);
}
/**
  * @brief  Synchronously set the playback or recording mute state.
  *         Iterates SET_CUR(MUTE) over master + every individual channel of the active
  *         Feature Unit in the caller thread, and returns once the full sequence is done.
  * @note   Any non-zero value is normalized to 1; no error is returned. The sequence ends at the
  *         first channel that fails.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  mute:   0 = unmute, non-zero = mute.
  * @retval RTK_SUCCESS on success, -RTK_ERR_BUSY if the USB connection is not ready,
  *         -RTK_ERR_BADARG on invalid stream, a STALL, or if the active Feature Unit
  *         does not advertise the Mute control,
  *         -RTK_ERR_TIMEOUT if the device did not respond,
  *         RTK_FAIL on a transfer error or if the device disconnected mid-operation.
  */
int usbh_uac_set_mute(u8 stream, u8 mute)
{
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_fu_info_t *info;
	usb_host_t *host;
	u8 ch;
	int ret;

	if (usbh_uac_check_stream(stream) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}
	if (usbh_uac_check_capability(stream, USB_UAC1_CONTROL_MUTE) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_uac_ctrl_lock(&host, -RTK_ERR_BUSY);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	info = usbh_uac_get_volume_ctrl_info(stream);
	/* Walk bma_controls[0..num_channels]: ch=0 is master, ch>0 are per-channel. */
	for (ch = 0U; (info != NULL) && (ch <= info->num_channels); ch++) {
		if ((info->bma_controls[ch] & USB_UAC1_CONTROL_MUTE) == 0U) {
			continue;
		}
		uac->audio_ctrl_buf[0] = (mute == 0U) ? 0U : 1U;
		ret = usbh_uac_fu_ctrl(host, stream, USB_H2D, USB_UAC1_SET_CUR, USB_UAC_FU_MUTE, ch, 1U);
		if (ret != RTK_SUCCESS) {
			/* The first failure ends the sequence: a device that left fails every channel at once */
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Set mute ch%d err %d\n", ch, ret);
			break;
		}
	}

	usb_os_unlock(uac->alt_set_mutex);
	return usbh_uac_ctrl_status(ret);
}

/**
  * @brief  Initialize the UAC class driver: allocate DMA-safe buffers, create synchronization
  *         primitives, set ring buffer depths from the callback structure, and invoke cb->init().
  * @param  cb:        Pointer to the user callback structure. Must be non-NULL.
  * @retval RTK_SUCCESS on success, -RTK_ERR_NOMEM if a buffer allocation fails.
  */
int usbh_uac_init(const usbh_uac_cb_t *cb, const usbh_uac_config_t *cfg)
{
	usbh_uac_t *uac = &usbh_uac;
	int ret = -RTK_ERR_NOMEM;

	if (cb == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid user CB\n");
		return -RTK_ERR_BADARG;
	}

	if (cfg == NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cfg\n");
		return -RTK_ERR_BADARG;
	}

	/* A frame count of 0 disables that direction, so both being 0 would leave the class with
	   no stream at all. */
	if ((cfg->isoc_out_frm_cnt == 0U) && (cfg->isoc_in_frm_cnt == 0U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Pls cfg UAC frame cnt\n");
		return -RTK_ERR_BADARG;
	}

	/* alt_set_mutex is only created by a successful init and deleted by deinit: a second init
	   would leak every resource below and register the driver twice */
	if (uac->alt_set_mutex != NULL) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Already init\n");
		return -RTK_ERR_BADARG;
	}

	RTK_LOGS(TAG, RTK_LOG_DEBUG, "Config:\n");
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* isoc_in_frm_cnt: %d\n", cfg->isoc_in_frm_cnt);
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "* isoc_out_frm_cnt: %d\n", cfg->isoc_out_frm_cnt);

	usb_os_memset((void *)uac, 0x00, sizeof(usbh_uac_t));
	uac->ac_isoc_desc.out_best_idx = USBH_UAC_FU_IDX_NONE;
	uac->ac_isoc_desc.in_best_idx = USBH_UAC_FU_IDX_NONE;

	uac->audio_ctrl_buf = (u8 *)usb_os_malloc(USBH_UAC_AUDIO_CTRL_BUF_MAX_LEN);
	if (NULL == uac->audio_ctrl_buf) {
		goto alloc_fail;
	}

	/* The isoc DMA buffers and the AS interface storage belong to the class lifetime: allocate
	 * them here for every direction the configuration enables and release them only in
	 * usbh_uac_deinit(). Sizing them from the static configuration - not from what the
	 * currently attached device happens to offer - keeps a later hotplug from finding them
	 * missing, and keeps detach() from freeing memory an application thread may still read. */
	if (cfg->isoc_in_frm_cnt != 0U) {
		uac->isoc_in.xfer_buf = (u8 *)usb_os_malloc(USBH_UAC_ISOC_BUF_LENGTH);
		uac->isoc_in.as_itf_mem = (usbh_uac_as_itf_info_t *)usb_os_malloc(sizeof(usbh_uac_as_itf_info_t));
		if ((NULL == uac->isoc_in.xfer_buf) || (NULL == uac->isoc_in.as_itf_mem)) {
			goto alloc_fail;
		}
	}

	if (cfg->isoc_out_frm_cnt != 0U) {
		uac->isoc_out.xfer_buf = (u8 *)usb_os_malloc(USBH_UAC_ISOC_BUF_LENGTH);
		uac->isoc_out.as_itf_mem = (usbh_uac_as_itf_info_t *)usb_os_malloc(sizeof(usbh_uac_as_itf_info_t));
		/* Staging buffer of the write path only */
		uac->ring_buf_partial_write_buf = (u8 *)usb_os_malloc(USBH_UAC_ISOC_BUF_LENGTH);
		uac->fb_buf = (u8 *)usb_os_malloc(USBH_UAC_FB_BUF_LEN);
		if ((NULL == uac->isoc_out.xfer_buf) || (NULL == uac->isoc_out.as_itf_mem) || (NULL == uac->ring_buf_partial_write_buf) ||
			(NULL == uac->fb_buf)) {
			goto alloc_fail;
		}
	}

	if (usb_os_lock_create(&uac->alt_set_mutex) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Mutex create fail\n");
		uac->alt_set_mutex = NULL;
		goto alloc_fail;
	}

	uac->isoc_out.buf_ctrl.frame_cnt = cfg->isoc_out_frm_cnt;
	uac->isoc_in.buf_ctrl.frame_cnt = cfg->isoc_in_frm_cnt;

	if (cfg->isoc_out_frm_cnt == 0U) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "OUT disabled by config\n");
	}
	if (cfg->isoc_in_frm_cnt == 0U) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "IN disabled by config\n");
	}

	if (cb->init != NULL) {
		ret = cb->init();
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "UAC init fail\n");
			goto alloc_fail;
		}
	}

#if USBH_UAC_DEBUG
	if (rtos_task_create(&(uac->dump_status_task), ((const char *)"usbh_uac_status_dump_thread"), usbh_uac_status_dump_thread, NULL, 768,
						 1) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Dump task create fail\n");
	}
#endif

	uac->cb = cb;

	ret = usbh_class_register(&usbh_uac_driver);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Register class fail %d\n", ret);
		goto register_fail;
	}

	return RTK_SUCCESS;

register_fail:
#if USBH_UAC_DEBUG
	if (uac->dump_status_task_alive != 0U) {
		uac->dump_status_task_exit = 0;
		do {
			rtos_time_delay_ms(1);
		} while (uac->dump_status_task_alive != 0U);
	}
#endif
	/* cb->init() succeeded: undo what the application set up in it */
	if (cb->deinit != NULL) {
		cb->deinit();
	}
	uac->cb = NULL;

alloc_fail:
	usbh_uac_free_resources();

	return ret;
}
/**
  * @brief  De-initialize the UAC class driver: stop all transfers, invoke cb->deinit(),
  *         close isochronous pipes, destroy ring buffers, and free all allocated memory.
  * @note   The application shall have stopped calling the class API, every pointer it took
  *         from usbh_uac_get_formats() included, before calling this.
  */
void usbh_uac_deinit(void)
{
	usbh_uac_t *uac = &usbh_uac;

	/* First, before anything is freed: on RTK_SUCCESS no attach/setup/detach of this class runs
	 * any more, an EP0 request it left in flight is halted and an xfer completion still running
	 * on another core is waited out. Anything else means nothing was released. */
	if (usbh_class_unregister(&usbh_uac_driver) != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Deinit refused\n");
		return;
	}

	usbh_uac_record_stop();
	usbh_uac_playback_stop();

#if USBH_UAC_DEBUG
	if (uac->dump_status_task_alive != 0U) {
		uac->dump_status_task_exit = 0;
		do {
			rtos_time_delay_ms(1);
		} while (uac->dump_status_task_alive != 0U);
	}
#endif

	if ((uac->cb != NULL) && (uac->cb->deinit != NULL)) {
		uac->cb->deinit();
	}

	/* Close the pipes of a device still attached, then free: deinit_all_pipe needs host */
	usbh_uac_deinit_all_pipe();
	uac->host = NULL;
	usbh_uac_free_resources();
}
/**
  * @brief  Find the alternate setting matching the requested format, open the isochronous pipe,
  *         initialize the ring buffer, and send SET_INTERFACE + SET_CUR(frequency) to the device.
  *         The requests run in the caller thread, each bounded by the control timeout of the core.
  * @note   The stream of this stream is stopped first. If the pipe or the ring buffer of the new
  *         alternate setting can not be set up, the pipe of the previous one is reopened. If
  *         SET_INTERFACE or SET_CUR(frequency) fails, the host side keeps the new alternate setting:
  *         the caller shall set the alternate setting again before it starts the stream.
  * @param  stream:        Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  channels:      Requested channel count.
  * @param  bit_width:     Requested bit depth per sample.
  * @param  sampling_freq: Requested sampling frequency in Hz.
  * @retval RTK_SUCCESS on success, -RTK_ERR_BADARG if no matching format is found or the device STALLs a request,
  *         -RTK_ERR_TIMEOUT on timeout, -RTK_ERR_IO on a transfer error or if the device is gone,
  *         -RTK_ERR_NOMEM if the pipe or ring buffer can not be set up.
  */
int usbh_uac_set_format(u8 stream, u8 channels, u8 bit_width, u32 sampling_freq)
{
	const usbh_uac_format_cfg_t *fmt = NULL;
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_buf_ctrl_t *pdata_ctrl = NULL;
	usbh_uac_as_itf_info_t *as_itf = NULL;
	usbh_pipe_t *pipe = NULL;
	usbh_ep_desc_t *ep_desc = NULL;
	usb_host_t *host;
	int ret = -RTK_ERR_BADARG;
	u8 set_flag = 0U;
	u8 i = 0U;
	u8 j = 0U;
	u32 ep_cap = 0U;
	u32 binterval = 0U;
	u32 compliant_rate = 0U;
	u32 compliant_size = 0U;
	u32 frame_bytes = 0U;
	u32 size_small = 0U;
	u32 size_large = 0U;
	u32 fb_nominal = 0U;
	u32 fb_packet = 0U;
	u32 fb_max;
	u16 packet_rate = 0U;
	u16 ep_mps = 0U;
	u16 ep_trans = 0U;
	u8 legal_interval = 0U;

	if ((stream != USBH_UAC_PLAYBACK) && (stream != USBH_UAC_RECORD)) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_uac_ctrl_lock(&host, -RTK_ERR_IO);
	if (ret != RTK_SUCCESS) {
		if (ret == -RTK_ERR_IO) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Dev not ready\n");
		}
		return ret;
	}

	/* Read as_itf under the lock: detach() unbinds it under it, so it stays that of the
	 * attached device until this returns */
	as_itf = usbh_uac_get_as_itf_instance(stream);
	if (as_itf == NULL) {
		usb_os_unlock(uac->alt_set_mutex);
		return -RTK_ERR_BADARG;
	}
	pdata_ctrl = (stream == USBH_UAC_PLAYBACK) ? &(uac->isoc_out.buf_ctrl) : &(uac->isoc_in.buf_ctrl);

	//actually search from alt 1
	for (i = 0U; i < as_itf->alt_setting_cnt; i++) {
		fmt = &(as_itf->itf_array[i].format_info);

		// Check format type, channels, and sample frequency
		if ((fmt->bit_width != bit_width) || (fmt->channels != channels)) {
			continue;
		}

		// Check sample frequency
		if (fmt->freq_continuous != 0U) {
			/* Audio Formats 1.0 2.2.5: any rate within [tLowerSamFreq, tUpperSamFreq] is legal. */
			if ((fmt->freq_cnt >= USBH_UAC_SAM_FREQ_RANGE_CNT) && (sampling_freq >= fmt->freq[0]) && (sampling_freq <= fmt->freq[1])) {
				set_flag = 1U;
			}
		} else {
			for (j = 0U; j < fmt->freq_cnt; j++) {
				if (fmt->freq[j] == sampling_freq) {
					set_flag = 1U;// Return as soon as we find a match
					break;
				}
			}
		}

		if (set_flag != 0U) {
			break;
		}
	}

	if (set_flag == 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Alt not match %d %d %d\n", channels, bit_width, sampling_freq);
		usb_os_unlock(uac->alt_set_mutex);
		return -RTK_ERR_BADARG;
	}

	pipe = &(as_itf->pipe);
	ep_desc = &(as_itf->itf_array[i].ep_desc);
	/* Bytes of one sample frame on the bus: bSubframeSize, not bBitResolution, sets the size
	 * of each sample, Ref Audio Formats 1.0 2.2.5. At most 255 * 4. */
	frame_bytes = (u32)channels * fmt->subframe_size;

	/* An isochronous bInterval is an exponent on both speeds (period = 2^(bInterval-1) frames
	 * on FS, microframes on HS), so the same 1..16 range applies to each; see
	 * USB_ISOC_xS_BINTERVAL_MIN/MAX in usb_ch9.h. bInterval comes straight from the device
	 * descriptor and is therefore untrusted, and an out-of-range value used as a shift count
	 * would be undefined behaviour (MISRA C:2012 Rule 1.3).
	 *
	 * Clamp rather than reject, matching usbh_pipe_get_interval() in the host core: that function
	 * derives pipe->ep_interval from this very descriptor when usbh_pipe_open() runs below,
	 * and the packet rate computed here must describe the same service interval - one says
	 * how many bytes per interval, the other how often the interval comes round. Deriving
	 * them from different readings of the same field would silently drift the audio stream.
	 * Clamping does not weaken validation: a bInterval of 16 is legal yet still yields a zero
	 * packet rate, so the zero guards below reject both it and any clamped larger value. */
	binterval = MIN((MAX((u32)ep_desc->bInterval, USB_EP_BINTERVAL_EXP_MIN)), USB_EP_BINTERVAL_EXP_MAX);
	if (binterval != (u32)ep_desc->bInterval) {
		RTK_LOGS(TAG, RTK_LOG_WARN, "Clamp isoc bInterval %d to %d\n", ep_desc->bInterval, binterval);
	}

	ep_mps = ep_desc->wMaxPacketSize & USB_EP_MPS_SIZE_MASK;
	/* wMaxPacketSize bits 12:11 encode *additional* transactions per microframe (0-2), so +1 gives the actual count.
	 * HS only, as usbh_pipe_open() reads them: one ISOC xfer carries at most ep_mps * ep_trans bytes. */
	ep_trans = (usbh_dev_get_speed(host) == USB_SPEED_HIGH) ? (((ep_desc->wMaxPacketSize & USB_EP_MPS_TRANS_MASK) >> USB_EP_MPS_TRANS_POS) + 1U) : 1U;
	ep_cap = (u32)ep_mps * ep_trans;

	if (usbh_dev_get_speed(host) == USB_SPEED_HIGH) {
		/* HS isoc: bInterval encodes interval = 2^(bInterval-1) microframes (8000/s) */
		compliant_rate = (USBH_UAC_ONE_KHZ * USBH_UAC_HS_MICROFRAMES_PER_MS) >> (binterval - 1U);
		/* A legal bInterval of 14..16 shifts 8000 down to 0, i.e. a service interval longer
		 * than one second. No audio format this driver supports can be carried that way, and
		 * the value is used as a divisor right below, so reject the alt setting instead of
		 * dividing by zero. */
		if (compliant_rate == 0U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Isoc interval too long, bInterval %d\n", binterval);
			usb_os_unlock(uac->alt_set_mutex);
			return -RTK_ERR_BADARG;
		}
		/* Samples per packet first: sampling_freq is at most 0xFFFFFF, so this can not wrap */
		compliant_size = frame_bytes * ((sampling_freq + (compliant_rate - 1U)) / compliant_rate);

		/* A compliant HS isoc endpoint sizes wMaxPacketSize for the rate its own
		 * bInterval implies (e.g. bInterval=4 -> 1 ms -> ~48 samples @48kHz). A
		 * handful of non-compliant UAC1 devices keep an FS-style bInterval
		 * (1..3 meaning 1/2/4 ms, not a 2^(n-1)-microframe exponent) even in
		 * their HS descriptor; because the device itself scheduled the transfer
		 * at that slower FS-style rate, its wMaxPacketSize then comes out ~8x
		 * larger than what the compliant reading would need. A device that
		 * legitimately uses bInterval=1..3 on HS (125/250/500 us service) does
		 * not show this gap. Gate on that size mismatch, not on bInterval<4
		 * alone, so a compliant device is never misdetected. A UAC 2.0 device is HS-native and
		 * often sizes wMaxPacketSize for its highest rate, so the quirk is never applied to it. */
		legal_interval = (!USBH_UAC_IS_V2(uac) && (binterval < USBH_UAC_LEGACY_FS_SIZE_RATIO_MIN) && (compliant_size > 0U) &&
						  (ep_cap >= (compliant_size * USBH_UAC_LEGACY_FS_SIZE_RATIO_MIN))) ? 1U : 0U;

		if (legal_interval != 0U) {
			packet_rate = (u16)(USBH_UAC_ONE_KHZ / binterval);
		} else {
			packet_rate = (u16)compliant_rate;
		}
	} else {
		packet_rate = (u16)(USBH_UAC_ONE_KHZ >> (binterval - 1U));
	}

	/* packet_rate is the divisor of every packet-size term below. It can still be 0 for a
	 * bInterval that is legal but implies a service interval longer than the 1 ms (FS) or
	 * 1 s (HS) the rate is derived from, so it must be checked here rather than assumed
	 * non-zero from the bInterval range alone. */
	if (packet_rate == 0U) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Zero packet rate, bInterval %d\n", binterval);
		usb_os_unlock(uac->alt_set_mutex);
		return -RTK_ERR_BADARG;
	}

	/* Bound the samples per packet before multiplying, so the byte count below stays far
	 * from wrapping and fits the u16 fields it is stored in once accepted */
	size_large = (sampling_freq + ((u32)packet_rate - 1U)) / packet_rate;
	if (size_large > USBH_UAC_ISOC_BUF_LENGTH) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Rate %d too high\n", sampling_freq);
		usb_os_unlock(uac->alt_set_mutex);
		return -RTK_ERR_BADARG;
	}
	size_large *= frame_bytes;
	size_small = frame_bytes * (sampling_freq / packet_rate);

	/* Reject if the computed payload cannot fit the isoc xfer buffer or the
	 * endpoint's actual per-service-interval transaction capacity. An IN transfer
	 * reserves whole packets, each adjusted to the DWORD boundary, so its buffer
	 * shall hold that window rather than the payload alone. */
	if ((size_large > USBH_UAC_ISOC_BUF_LENGTH) || (size_large > ep_cap) ||
		((stream == USBH_UAC_RECORD) && (usb_get_dma_len(size_large, ep_mps) > USBH_UAC_ISOC_BUF_LENGTH))) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Packet size %d exceeds buf/ep cap %d\n", size_large, ep_cap);
		usb_os_unlock(uac->alt_set_mutex);
		return -RTK_ERR_BADARG;
	}

	/* Asynchronous playback: accept a feedback within 1/8 of the nominal samples per packet, and
	 * size the ring nodes for the largest packet such a feedback asks for, within the endpoint */
	if ((stream == USBH_UAC_PLAYBACK) && (frame_bytes != 0U) && (as_itf->itf_array[i].fb_ep_desc.bEndpointAddress != 0U)) {
		/* Split so no term wraps: the remainder is below packet_rate (at most 8000) */
		fb_nominal = ((sampling_freq / packet_rate) << USBH_UAC_FB_FRAC_BITS) + (((sampling_freq % packet_rate) << USBH_UAC_FB_FRAC_BITS) / packet_rate);
		fb_packet = (((fb_nominal + (fb_nominal >> USBH_UAC_FB_TOLERANCE_SHIFT)) >> USBH_UAC_FB_FRAC_BITS) + 1U) * frame_bytes;
		fb_packet = MIN(fb_packet, MIN(ep_cap, USBH_UAC_ISOC_BUF_LENGTH));
		fb_packet -= fb_packet % frame_bytes;
		if (fb_packet < size_large) {
			fb_packet = size_large;
		}
	}

	if (stream == USBH_UAC_PLAYBACK) {
		usbh_uac_playback_stop();
	} else {
		usbh_uac_record_stop();
	}

	//reinit pipe
	usbh_uac_deinit_pipe(stream);
	ret = usbh_pipe_open(host, pipe, ep_desc, &usbh_uac_driver);
	if (ret == RTK_SUCCESS) {
		if (legal_interval != 0U) {
			/* usbh_pipe_open() derives pipe->ep_interval from the HS microframe
			 * formula unconditionally; override it to the FS-style ms reading
			 * this device actually uses (see legal_interval above). */
			pipe->ep_interval = binterval * USBH_UAC_HS_MICROFRAMES_PER_MS;
		}
		usbh_uac_ep_buf_ctrl_deinit(pdata_ctrl);
		ret = usbh_uac_ep_buf_ctrl_init(pdata_ctrl, pipe, (u16)MAX(size_large, fb_packet));
		if (ret != RTK_SUCCESS) {
			usbh_uac_deinit_pipe(stream);
		}
	}

	if ((ret == RTK_SUCCESS) && (fb_packet != 0U) && (usbh_uac_open_feedback_pipe(host, as_itf, i) != 0U)) {
		/* Every packet stays within fb_packet, so the largest feedback taken yields at most it */
		fb_max = (fb_packet / frame_bytes) << USBH_UAC_FB_FRAC_BITS;
		pdata_ctrl->fb_min = fb_nominal - (fb_nominal >> USBH_UAC_FB_TOLERANCE_SHIFT);
		pdata_ctrl->fb_max = MIN(fb_nominal + (fb_nominal >> USBH_UAC_FB_TOLERANCE_SHIFT), fb_max - 1U);
	}

	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Isoc setup fail %d\n", ret);
		/* Put the pipe of the alt setting the device still runs back in place; choose_alt_idx
		 * is only committed below, so it still names that one */
		if (usbh_pipe_open(host, pipe, &(as_itf->itf_array[as_itf->choose_alt_idx].ep_desc), &usbh_uac_driver) != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Restore pipe fail\n");
		} else {
			usbh_uac_data_xfer_init(stream, as_itf);
		}
		usb_os_unlock(uac->alt_set_mutex);
		return -RTK_ERR_NOMEM;
	}

	/* Commit the new geometry only now that the pipe and ring buffer accept it */
	as_itf->choose_alt_idx = i;
	as_itf->packet_size_small = (u16)size_small;
	as_itf->packet_size_large = (u16)size_large;
	pdata_ctrl->packet_rate = packet_rate;
	pdata_ctrl->frame_bytes = (u16)frame_bytes;
	pdata_ctrl->sample_freq = sampling_freq;
	pdata_ctrl->sample_rem = sampling_freq % packet_rate;
	usbh_uac_data_xfer_init(stream, as_itf);

	/* Do NOT go on to SET_CUR(frequency) on an alt-set failure: writing the new sample rate to
	 * the old endpoint would either be silently accepted (caller thinks alt was switched) or
	 * STALL on a different request, confusing the diagnosis. Surface the real error. */
	ret = usbh_ctrl_set_itf_alt(host, as_itf->as_itf_num, as_itf->itf_array[i].alt_setting);
	if (ret == RTK_SUCCESS) {
		ret = usbh_uac_set_freq(host, stream, as_itf);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Set freq(%d) err %d\n", stream, ret);
		}
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Set alt(%d) err %d\n", stream, ret);
	}

	usb_os_unlock(uac->alt_set_mutex);
	return (ret == -RTK_ERR_USB_STALL) ? -RTK_ERR_BADARG : ret;
}
/**
  * @brief  Get alt setting structure and alt settings num for an interface.
  * @param  stream:  Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  fmt_cnt: Number of audio format
  * @retval Pointer to audio format array
  */
const usbh_uac_audio_fmt_t *usbh_uac_get_formats(u8 stream, u8 *fmt_cnt)
{
	usbh_uac_as_itf_info_t *as_itf = NULL;

	as_itf = usbh_uac_get_as_itf_instance(stream);
	if (as_itf == NULL) {
		return NULL;
	}

	if (fmt_cnt != NULL) {
		*fmt_cnt = as_itf->fmt_array_cnt;
	}

	return as_itf->fmt_array;
}

bool usbh_uac_is_sampling_freq_supported(const usbh_uac_audio_fmt_t *fmt, u32 sampling_freq)
{
	if (fmt == NULL) {
		return false;
	}

	if (fmt->freq_continuous != 0U) {
		return ((sampling_freq >= fmt->sampling_freq) && (sampling_freq <= fmt->sampling_freq_max));
	}

	return (sampling_freq == fmt->sampling_freq);
}
/**
  * @brief  Get frame size of current interface.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval frame size
  */
u32 usbh_uac_get_frame_size(u8 stream)
{
	usbh_uac_as_itf_info_t *as_itf = NULL;
	as_itf = usbh_uac_get_as_itf_instance(stream);
	if (as_itf == NULL) {
		return 0;
	}

	return as_itf->packet_size_large;
}

/**
  * @brief  Check if playback is usable.
  *         Returns true only if the device exposes an OUT streaming interface
  *         AND the application reserved a non-zero ring-buffer depth via
  *         usbh_uac_config_t::isoc_out_frm_cnt. The frame_cnt gate makes the answer match what
  *         set_format() can actually accomplish.
  * @return true if playback is supported and enabled, false otherwise.
  */
bool usbh_uac_is_playback_supported(void)
{
	usbh_uac_t *uac = &usbh_uac;
	return ((uac->isoc_out.as_itf != NULL) && (uac->isoc_out.buf_ctrl.frame_cnt > 0));
}

/**
  * @brief  Check if recording is usable.
  *         Returns true only if the device exposes an IN streaming interface
  *         AND the application reserved a non-zero ring-buffer depth via
  *         usbh_uac_config_t::isoc_in_frm_cnt. The frame_cnt gate makes the answer match what
  *         set_format() can actually accomplish.
  * @return true if recording is supported and enabled, false otherwise.
  */
bool usbh_uac_is_record_supported(void)
{
	usbh_uac_t *uac = &usbh_uac;
	return ((uac->isoc_in.as_itf != NULL) && (uac->isoc_in.buf_ctrl.frame_cnt > 0));
}

/**
  * @brief  Synchronously read the current mute state from the device.
  *         Issues a GET_CUR(MUTE) on the selected channel in the caller thread and waits for it.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  ch:     Channel index (0 = master, 1..N = individual channels).
  * @param  mute:   Output pointer that receives the device's mute state.
  * @return RTK_SUCCESS on success, -RTK_ERR_BUSY if not ready,
  *         -RTK_ERR_TIMEOUT if the device did not respond,
  *         -RTK_ERR_BADARG on invalid stream/channel, a STALL, a short reply, or if the active
  *         Feature Unit does not advertise the Mute control on this channel,
  *         RTK_FAIL on a transfer error or if the device disconnected mid-operation.
  */
int usbh_uac_get_mute(u8 stream, u8 ch, u8 *mute)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);
	usbh_uac_fu_info_t *info;
	usb_host_t *host;
	int ret;

	if ((mute == NULL) || (ch > USBH_UAC_MAX_CHANNEL)) {
		return -RTK_ERR_BADARG;
	}
	if (usbh_uac_check_stream(stream) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	info = &(ac_info->fu_controls[(stream == USBH_UAC_RECORD) ? ac_info->in_best_idx : ac_info->out_best_idx]);
	if (ch > info->num_channels || !(info->bma_controls[ch] & USB_UAC1_CONTROL_MUTE)) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_uac_ctrl_lock(&host, -RTK_ERR_BUSY);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ret = usbh_uac_fu_ctrl(host, stream, USB_D2H, USBH_UAC_IS_V2(uac) ? USB_UAC_REQ_CUR : USB_UAC1_GET_CUR, USB_UAC_FU_MUTE, ch, 1U);
	if (ret == RTK_SUCCESS) {
		*mute = uac->audio_ctrl_buf[0];
	} else if (ret == -RTK_ERR_TIMEOUT) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Query mute timeout\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Query mute err %d\n", ret);
	}

	usb_os_unlock(uac->alt_set_mutex);
	return usbh_uac_ctrl_status(ret);
}

/**
  * @brief  Synchronously read the current volume from the device.
  *         Issues a GET_CUR(VOLUME) on the selected channel in the caller thread and waits for it.
  *         The min/max range is taken from the cache populated at attach time; if the attach-time
  *         range query failed for this channel, *vol_min and *vol_max are filled with 0 to avoid
  *         exposing uninitialized cache values.
  * @param  stream:  Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  ch:      Channel index (0 = master, 1..N = individual channels).
  * @param  volume:  Output pointer that receives the current volume in raw dB units.
  * @param  vol_min: Output pointer for the cached minimum volume; may be NULL.
  * @param  vol_max: Output pointer for the cached maximum volume; may be NULL.
  * @return RTK_SUCCESS on success, -RTK_ERR_BUSY if not ready,
  *         -RTK_ERR_TIMEOUT if the device did not respond,
  *         -RTK_ERR_BADARG on invalid stream/channel, a STALL, a short reply, or if the active
  *         Feature Unit does not advertise the Volume control on this channel,
  *         RTK_FAIL on a transfer error or if the device disconnected mid-operation.
  */
int usbh_uac_get_volume(u8 stream, u8 ch, s16 *volume, s16 *vol_min, s16 *vol_max)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac_info = &(uac->ac_isoc_desc);
	usbh_uac_fu_info_t *info;
	const usbh_uac_volume_info_t *vi;
	usb_host_t *host;
	int ret;

	if ((volume == NULL) || (ch > USBH_UAC_MAX_CHANNEL)) {
		return -RTK_ERR_BADARG;
	}
	if (usbh_uac_check_stream(stream) != RTK_SUCCESS) {
		return -RTK_ERR_BADARG;
	}

	info = &(ac_info->fu_controls[(stream == USBH_UAC_RECORD) ? ac_info->in_best_idx : ac_info->out_best_idx]);
	if (ch > info->num_channels || !(info->bma_controls[ch] & USB_UAC1_CONTROL_VOLUME)) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_uac_ctrl_lock(&host, -RTK_ERR_BUSY);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ret = usbh_uac_fu_ctrl(host, stream, USB_D2H, USBH_UAC_IS_V2(uac) ? USB_UAC_REQ_CUR : USB_UAC1_GET_CUR, USB_UAC_FU_VOLUME, ch, 2U);
	if (ret == RTK_SUCCESS) {
		/* Expose the value just read and the min/max range cached by the attach scan */
		*volume = usbh_uac_le16_to_s16(uac->audio_ctrl_buf);
		vi = (stream == USBH_UAC_PLAYBACK) ? &(uac->isoc_out.volume_info[ch]) : &(uac->isoc_in.volume_info[ch]);
		/* attach-time GET_VOLUME_MIN/MAX may have failed for this channel; in
		 * that case vol_min/vol_max are uninitialized garbage. Only expose them
		 * to the caller when the setup() scan confirmed a valid range. */
		if (vol_min != NULL) {
			*vol_min = (vi->range_valid != 0U) ? vi->vol_min : 0;
		}
		if (vol_max != NULL) {
			*vol_max = (vi->range_valid != 0U) ? vi->vol_max : 0;
		}
	} else if (ret == -RTK_ERR_TIMEOUT) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Query vol timeout\n");
	} else {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Query vol err %d\n", ret);
	}

	usb_os_unlock(uac->alt_set_mutex);
	return usbh_uac_ctrl_status(ret);
}

/**
  * @brief  Synchronously read the current volume from the device as a percentage, the scale of usbh_uac_set_volume().
  *         Issues a GET_CUR(VOLUME) on the first channel of the active Feature Unit with a Volume control and a
  *         valid range, the master first, and maps it onto the cached vol_min/vol_max range, rounded: a value
  *         usbh_uac_set_volume() wrote reads back as the same percentage.
  * @param  stream:  Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @param  percent: Output pointer that receives the volume percentage, 0-100.
  * @return RTK_SUCCESS on success, -RTK_ERR_BADARG on invalid arguments or without a Volume control with a valid
  *         range, otherwise the error of usbh_uac_get_volume().
  */
int usbh_uac_get_volume_percent(u8 stream, u8 *percent)
{
	usbh_uac_t *uac = &usbh_uac;
	const usbh_uac_fu_info_t *info;
	const usbh_uac_volume_info_t *volume_info;
	s32 range;
	s32 value;
	s16 cur;
	s16 vol_min;
	s16 vol_max;
	u8 ch;
	int ret;

	if ((percent == NULL) || (usbh_uac_check_stream(stream) != RTK_SUCCESS)) {
		return -RTK_ERR_BADARG;
	}

	info = usbh_uac_get_volume_ctrl_info(stream);
	volume_info = (stream == USBH_UAC_RECORD) ? uac->isoc_in.volume_info : uac->isoc_out.volume_info;
	/* The channel usbh_uac_set_volume() writes first, so the step of a caller starts where that write lands */
	for (ch = 0U; (info != NULL) && (ch <= info->num_channels); ch++) {
		if (((info->bma_controls[ch] & USB_UAC1_CONTROL_VOLUME) != 0U) && (volume_info[ch].range_valid != 0U)) {
			break;
		}
	}
	if ((info == NULL) || (ch > info->num_channels)) {
		return -RTK_ERR_BADARG;
	}

	ret = usbh_uac_get_volume(stream, ch, &cur, &vol_min, &vol_max);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	/* The inverse of usbh_uac_volume_to_db(), rounded to the nearest percent */
	range = (s32)vol_max - (s32)vol_min;
	if (range <= 0) {
		value = 100;
	} else {
		value = ((((s32)cur - (s32)vol_min) * 100) + (range / 2)) / range;
	}
	*percent = (value < 0) ? 0U : ((value > 100) ? 100U : (u8)value);

	return RTK_SUCCESS;
}

/**
  * @brief  Get the parsed Feature Unit info for the active streaming
  *         direction. The returned struct exposes bma_controls[0..num_channels]
  *         (mirroring the UAC1 bmaControls layout: index 0 = master,
  *         indices 1..num_channels = per-channel), so callers can iterate
  *         uniformly and decide which channels to query/verify against
  *         any UAC1 control bit. set_volume() and set_mute() walk this
  *         same structure, so callers can reuse the iteration pattern to
  *         verify exactly what was written.
  * @param  stream: Audio stream, USBH_UAC_PLAYBACK or USBH_UAC_RECORD.
  * @retval Pointer to the FU info, or NULL if the device has no Feature
  *         Unit on this stream. Valid until the device is detached.
  */
const usbh_uac_fu_info_t *usbh_uac_get_volume_ctrl_info(u8 stream)
{
	usbh_uac_t *uac = &usbh_uac;
	usbh_uac_ac_itf_info_t *ac = &(uac->ac_isoc_desc);
	u8 idx = (stream == USBH_UAC_RECORD) ? ac->in_best_idx : ac->out_best_idx;

	if (idx == (u8) - 1) {
		return NULL;
	}
	return &(ac->fu_controls[idx]);
}
