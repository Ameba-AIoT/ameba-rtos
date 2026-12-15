/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _AMEBA_WIFICFG_COMMON_H_
#define _AMEBA_WIFICFG_COMMON_H_

#ifdef __cplusplus
extern "C" {
#endif

#define DFS_5G_BAND2 0x01 //ch 52,56,60,64  5260~5320MHz(20MHz)
#define DFS_5G_BAND3 0x02 //ch 100,104,108,112,116,120,124,128,132,136,140,144  5500~5720MHz(20MHz)
#define DFS_5G_BAND4 0x04 //ch 149,153,157,161,165,169,173,177  5745~5885MHz(20MHz)

#define COUNTRY_CODE_LEN 2


/** @addtogroup WIFI_API Wi-Fi APIs
 *  @brief      WIFI_API module
 *  @{
 */
/** @addtogroup WIFI_Exported_Types Wi-Fi Exported Types
* @{
*/
/** @addtogroup WIFI_Exported_Structure_Types Structure Type
 * @{
 */
/**
  * @brief  The structure is used to describe the wifi user configuration, can be configured in ameba_wificfg.c.
  */
struct wifi_user_conf {
	/*!	This effects EDCCA threshold, wifi won't TX if detected energy exceeds threshold.
		- \b RTW_EDCCA_NORM: Adjust EDCCA threshold dynamically;
		- \b RTW_EDCCA_ADAPT: For ESTI or SRRC;
		- \b RTW_EDCCA_CS: For japan;
		- \b RTW_EDCCA_DISABLE: Ingore EDCCA. */
	u8 rtw_edcca_mode;

	/*! For power by rate and power by limit table selection, refer to Ameba Wi-Fi TX Power and Country Code Setup Guideline.pdf.
		- 0: Disable power by limit, enable power by rate;
		- 1: Enable both power by limit and power by rate;
		- 2: Depend on efuse (flash). */
	u8 tx_pwr_table_selection;

	/*!	Enabled during TRP TIS certification. */
	u8 rtw_trp_tis_cert_en;

	/*!	Force wpa mode:
		- \b RTW_WPA_AUTO_MODE: Auto mode, follow AP;
		- \b RTW_WPA_ONLY_MODE: Wpa only;
		- \b RTW_WPA2_ONLY_MODE: Wpa2 only;
		- \b RTW_WPA3_ONLY_MODE: Wpa3 only;
		- \b RTW_WPA_WPA2_MIXED_MODE: Wpa and wpa2 mixed;
		- \b RTW_WPA2_WPA3_MIXED_MODE: Wpa2 and wpa3 mixed.*/
	u8 wifi_wpa_mode_force;

	/*!	TDMA DIG affects the range of RX, when enabled, both near and distant devices can be received.\n
		0: TDMA DIG off, 1: TDMA DIG on. */
	u8 tdma_dig_enable;

	/*!	Antdiv mode:
		- \b RTW_ANTDIV_AUTO: Auto antdiv;
		- \b RTW_ANTDIV_FIX_MAIN: Fix main ant;
		- \b RTW_ANTDIV_FIX_AUX: Fix aux ant;
		- \b RTW_ANTDIV_DISABLE: Antdiv disable. */
	u8 antdiv_mode;

	/*!	The maximum number of STAs connected to the softap should not exceed the num specified in notes of func wifi_set_user_config(). */
	u8 ap_sta_num;

	/*!	SoftAP packet forwarding control
		- 0: disable(default), 1: enable to prevent softap from forwarding packets to its associated STAs.
		When enabled(1):
		- Mitigates GTK abuse by preventing spoofed frames from reaching local clients.
		- Blocks broadcast reflection attacks. */
	u8 ap_bypass_forwarding;

	/*!	IPS(Inactive power save), If disconnected for more than 2 seconds, WIFI will be powered off. */
	u8 ips_enable;

	/*!	Power save status:
		- \b RTW_IPS_WIFI_OFF: The WIFI is powered off during the IPS;
		- \b RTW_IPS_WIFI_PG: The WIFI enters the PG state during the IPS, and therefore it exits the IPS faster.
		- \b RTW_IPS_WIFI_CG: The WIFI enters the CG state during the IPS, and therefore it exits the IPS fastest. */
	u8 ips_level;

	/*!	The driver does not enter the IPS due to 2s disconnection. Instead, API wifi_set_ips_internal() controls the IPS.\n
		0: API wifi_set_ips_internal() control ips enable/disable, 1: Control ips enter/leave. */
	u8 ips_ctrl_by_usr;

	/*!	LPS(Legacy power save). After connection, with low traffic, part of WIFI can be powered off and woken up upon packet interaction.\n
		There are two power save modes: legacy power save and uapsd mode. Can only enable one of them.\n
		0: Disable legacy power save, 1: Enable. */
	u8 lps_enable;

	/*!	In LPS, the sta wakes up every lps_listen_interval * 102.4ms to receive beacon.\n
		Default: 0, sta wakes up every TBTT to receive beacon. */
	u8 lps_listen_interval;

	/*! Enable or disable rx broadcast in tickless wowlan mode,
		1 means disable rx broadcast in tickless wowlan mode, 0 means enable(default) rx broadcast in tickless wowlan mode.*/
	u8 wowlan_rx_bcmc_dis;

	/*! set rx unicast packet timeout in LPS, unit:ms*/
	u8 lps_rx_unicast_pkt_timeout;

	/*!	U-APSD WMM power save mode. After connection, with low traffic, part of WIFI can be powered off and woken up upon packet interaction.\n
		There are two power save modes: legacy power save and uapsd mode. Can only enable one of them.
		0: Disable uapsd mode, 1: Enable. */
	u8 uapsd_enable;

	/*!	0: RTW_UAPSD_NO_LIMIT, 1: RTW_UAPSD_TWO_MSDU, 2: RTW_UAPSD_FOUR_MSDU, 3: RTW_UAPSD_SIX_MSDU. */
	u8 uapsd_max_sp_len;

	/*!	BIT0: AC_VO UAPSD, BIT1: AC_VI UAPSD, BIT2: AC_BK UAPSD, BIT3: AC_BE UAPSD. */
	u8 uapsd_ac_enable;

	/*!	0: Disable ampdu rx, 1: Enable ampdu rx. */
	u8 ampdu_rx_enable;

	/*!	0: Disable ampdu tx, 1: Enable ampdu tx. */
	u8 ampdu_tx_enable;

	/*!	The ap_compatibilty_enabled is used to configure the wlan settings, each bit controls one aspect.
		- <b>bit 0:</b> 0: follow 802.11 spec, do not issue deauth, 1(default): issue deauth in 1st REAUTH_TO to be compatible with ap;
		- <b>bit 1:</b> 0: do not check beacon info to connect with AP with multiple SSID, 1(default): check beacon info;
		- <b>bit 2:</b> 0: do not issue deauth at start of auth, 1(default): issue deauth at start of auth;
		- <b>bit 4:</b> 1: addressing compatibility problems with the AP's BA mechanism, such as the timing of the ADDBA Resp and issues with the reordering buffer timer settings;
		- <b>other bits:</b> reserved */
	u8 ap_compatibilty_enabled;

	/*!	0: API wifi_set_channel() does not trigger RFK;
		1: API wifi_set_channel() triggers RFK. */
	u8 set_channel_api_do_rfk;

	/*!	0: Do not limit the peak current of DPD;
		1: Limit the peak current of DPD. */
	u8 dpk_peak_limit;

	/*!	RF calibration is triggered during WIFI initialization and channel switch to calibrate TRX to optimal performance,\n
		but it takes a long time (around 100ms), so some applications can sacrifice performance so that WIFI initializes and switches faster.\n
		- \b Bit0: RTW_RFK_DIS_DPK;
		- <b>Other bits:</b> reserved.*/
	u16 rf_calibration_disable;

	/*!	AP periodically sends null pkt to check whether the STA is offline, not support right now.*/
	u8 ap_polling_sta;

	/*!	Refer to ameba_wifi_country_code_table_usrcfg.c, e.g. China: country_code[0] = 'C', country_code[1] = 'N'.\n
		Specical value: country_code[0]~[1] = 0x0000: follow efuse; country_code[0]='0', country_code[1]='0' : WORLDWIDE. */
	u8 country_code[2];

	/*!	Bandwidth 40MHz, some IC hardware does not support.*/
	u8 bw_40_enable;

	/*!	Support frequency band types, some IC hardware does not support 5 GHz.
		- @ref RTW_SUPPORT_BAND_2_4G : Only support 2.4 GHz band;
		- @ref RTW_SUPPORT_BAND_5G : Only support 5 GHz band
		- @ref RTW_SUPPORT_BAND_2_4G_5G_BOTH : Support both 2.4 GHz and 5 GHz bands;
		- @ref RTW_SUPPORT_BAND_MAX : Default types supported by IC hardware. */
	u8 freq_band_support;

	/*!	Refe to 802.11d spec, obtain the country code information from beacon, and set the pwr limit and channel plan.*/
	u8 rtw_802_11d_en;

	/*!	When booting the STA, it automatically reconnects to previously connected AP*/
	u8 fast_reconnect_en;

	/*!	When disconnection, STA automatically reconnects.*/
	u8 auto_reconnect_en;

	/*!	When disconnection, STA automatically reconnects, and auto_reconnect_count is the number of attempts.
		Specical value: 0xff means infinite retry count*/
	u8 auto_reconnect_count;

	/*!	auto_reconnect_interval is Automatic reconnection interval, unit s.*/
	u8 auto_reconnect_interval;

	/*!	no_beacon_disconnect_time is the disconnect time when no beacon occurs, unit 2s.*/
	u8 no_beacon_disconnect_time;

	/*!	skb_num_np is wifi driver's trx buffer number, each buffer occupies about 1.8K bytes of heap, a little difference between different chips.\n
		These buffer are used for all traffics except tx data in INIC mode, and all traffics in single core mode.\n
		For higher throughput or a large number of STAs connected to softap, skb_num_np can be increased.\n
		Minimum: 7 (3 for Ameba lite). Default: 10.*/
	s32 skb_num_np;

	/*!	These buffer are used for tx data packtes in INIC mode, not used in single core mode.\n
		For higher throughput or a large number of STAs connected to softap, skb_num_ap can be increased. */
	s32 skb_num_ap;

	/*!	Specify the trx buffer size of each skb.\n
		Cache size(32 for amebadplus&amebalite and 64 for amebasmart)alignment will be applied to the input size.\n
		Considering the length field of L-SIG is 12 bits, the max PSDU size is 4095 bytes, so skb_buf_size is suggested not exceed 4k.\n
		ps1:.If the trx buffer is specified through skb_buf_size, the actual rx_pkt_size <= skb_buf_size - WLAN_HW_INFO_LEN.\n
		ps2:.If the skb_buf_size is a larger value, it is necessary to consider whether the heap of cores is sufficient?(amebaxxx_layout.ld may need to be modified).\n
		*/
	u32 skb_buf_size;

	/*!	Every data tx is forced to start with cts2self. */
	u8 force_cts2self;

	/*!	Multi Channel Concurrent mode, STA and Softap can work on different channels via TDMA.
		@note Mcc performance has limitations, please contact Realtek before use to clarify your requirements. */
	u8 en_mcc;

	/*!	Used for configuring mcc port1 slot ratio by user: optional values:[12,80] */
	unsigned char mcc_force_p1_slot_ratio;

	/*!	Simplify transmit pathway for faster data frame handling. */
	u8 tx_shortcut_enable;

	/*!	Simplify receive pathway for faster data frame handling. */
	u8 rx_shortcut_enable;

	/*!	0: No probe request will be sent on passive channel;
		1: A unicast probe request will be sent when a null-SSID beacon is received on passive channel to obtain the ssid of the AP */
	u8 probe_hidden_ap_on_passive_ch;

	/*! For concurrent mode:
	    - \b 0: STA or SoftAP only at any time, The MAC address of TA or Softap is the MAC address of chip;
		- \b 1: STA and SoftAP may run at the same time, Softap's mac address depends on softap_addr_offset_idx. */
	u8 concurrent_enabled;

	/*!	It is valid only when concurrent_enabled =1. The range is 0~5.The lowest bit of mac[0] is 1, which represents the multicast address,
		therefore, the mac[0] of softap is incremented by 2, others is incremented by 1.
		- e.g. softap_addr_offset_idx = 0, chip's mac = 00:e0:4c:01:02:03, softap's mac = 02:e0:4c:01:02:03;
		- e.g. softap_addr_offset_idx = 1, chip's mac = 00:e0:4c:01:02:03, softap's mac = 00:e1:4c:01:02:03;
		- e.g. softap_addr_offset_idx = 5, chip's mac = 00:e0:4c:01:02:03, softap's mac = 00:e0:4c:01:02:04.*/
	u8 softap_addr_offset_idx;

	/*!	The number of ampdu that Recipient claims to Originator for RX, it can be any value less than 64.\n
		skb_num_np needs to be adjusted simultaneously.*/
	u8 rx_ampdu_num;

	/*! set cck rate mask for tx data frame. Set bit to 1 to mask corresponding cck rate (bit 0 ~ 3: CCK 1M, 2M, 5.5M, 11M) */
	u8 rate_mask_cck;

	/*!	set short GI capability for HT/VHT mode when tx data frame (not work for fix-rate mode).
		0: disable short gi, always use long GI; 1: enable short GI, GI mode will be decided by driver & AP */
	u8 sgi;

	/*!	Set HE GI & LTF capability bitmap for AX mode (not work for fix-rate mode).
		- e.g. set value RTW_HE_32_GI_4X_LTF to fix use 3.2us+2X-LTF.
		- e.g. set value (RTW_HE_16_GI_2X_LTF | RTW_HE_08_GI_2X_LTF) to support 1.6us+2X-LTF and 0.8us+2X-LTF.
		- @ref RTW_HE_32_GI_4X_LTF : support HE 3.2us GI + 4X-LTF
		- @ref RTW_HE_08_GI_4X_LTF : support HE 0.8us GI + 4X-LTF
		- @ref RTW_HE_16_GI_2X_LTF : support HE 1.6us GI + 2X-LTF
		- @ref RTW_HE_08_GI_2X_LTF : support HE 0.8us GI + 2X-LTF
		- @ref RTW_HE_16_GI_1X_LTF : support HE 1.6us GI + 1X-LTF
		- @ref RTW_HE_08_GI_1X_LTF : support HE 0.8us GI + 1X-LTF
		- @ref RTW_HE_GI_LTF_ALL : support all HE GI-LTF modes
	*/
	u8 he_gi_ltf_cap;

	/*!	The maximum number of aggregated MPDU in an tx AMPDU. 0: default 20, 1: equivalent to wifi_user_config.ampdu_tx_enable = 0, Otherwise: max aggregation number, up to 0x3F.*/
	u8 tx_ampdu_num;

	/*!	Linux Fullmac architecture, ignore in RTOS.*/
	u8 cfg80211;

	/*!	WPS. */
	u8 wps_retry_count;

	/*!	Unit: ms. */
	u32 wps_retry_interval;

	/*!	For wifi speaker configuration.\n
		BIT0: Main switch, BIT1: Enable tsf interrupt, BIT2: Enable audio tsf. */
	u8 wifi_speaker_feature;

	/*! STA mode will periodically send nulldata when system active or arp response when system tickless as keepalive packet to AP, unit: second. */
	u8 keepalive_interval;

	/*! Configure Wi-Fi minimum receivable signal strength, unit: dBm.
		- 0: Rsvd, will use internal dynamic mechanism of the RTK driver determines the received power threshold.
		- [-100, 0): Specify the minimum received power threshold, Wi-Fi can only receive the packets with rssi greater than this thresh. */
	s8 rx_cca_thresh;

	/*! 0: Disable R-mesh function, 1: Enable R-mesh function.*/
	u8 wtn_en;

	/*! R-mesh AP strong RSSI thresh, when AP rssi larger than this thresh, will try to switch to AP.*/
	s8 wtn_strong_rssi_thresh;

	/*! R-mesh father refresh timeout, when not receive beacon from father for this timeout, will switch to other node, unit: millisecond.*/
	u16 wtn_father_refresh_timeout;

	/*! R-mesh child refresh timeout, when not receive beacon from child for this timeout, will delete this child, unit: millisecond.*/
	u16 wtn_child_refresh_timeout;

	/*! 0: Disable R-mesh NAT feature, 1: Enable R-mesh NAT feature.*/
	u8 wtn_rnat_en;

	/*! 0: Auto select the role (RNAT or connect to an RNAT group), 1: Become RNAT node regardless of the rssi to AP.*/
	u8 wtn_fixed_rnat_node;

	/*! Max strong R-NAT (its own hop to AP above the start threshold) heard in join scan before this node stops being R-NAT and joins the best group, 0: no limit.*/
	u8 wtn_rnat_max_strong;

	/*! 0: This device can connect to R-Mesh group or R-NAT group, 1: this device will only connect to R-NAT group.*/
	u8 wtn_connect_only_to_rnat;

	/*! Max node number in the whole R-mesh network (one BSS), used to decide each node's beacon window.*/
	u16 wtn_max_node_in_bss;

	/*! Max descendant number this node can accept in R-mesh network, valid only when R-mesh is enabled and R-NAT is disabled. */
	u8 wtn_max_descendant_num;

	/*! 0: Disable R-Mesh TDMA feature, 1: Enable R-Mesh TDMA feature.*/
	u8 wtn_tdma_en;

	/*! 0: Disable R-Mesh RNAT inter-communication feature, 1: Enable R-Mesh RNAT inter-communication feature.*/
	u8 wtn_rnat_intercom_en;

	/*!	The maximum number of NAN peers can be tracked concurrently, should not exceed 15. Default: 6. */
	u8 nan_max_peer_num;

	/*! 0: Disable TPC feature, 1: Enable TPC feature. */
	u8 tpc_enable;

	/*! 0: Disable SoftAP DFS master (CAC/NOP/radar handling on DFS channels), 1: Enable. */
	u8 dfs_master_enable;
};

/** @} End of WIFI_Exported_Structure_Types group*/
/** @} End of WIFI_Exported_Types group*/
/** @} End of WIFI_API group */

struct _RT_CHANNEL_PLAN_MAP {
	unsigned char	ChannelPlan;
	unsigned char	Index2G;
	unsigned char	Index5G;
	unsigned char	PwrLmt;
};

/* Fasten in ROM CODE, revise cautiously. */
struct channel_set_bitmap {	//use one channel_set_bitmap for each channel group (see enum channel_group)
	u16		chan_bitmap;	//use each bit to indicate whether a channel is included in this channel set, 1 for included, 0 for not included
	u16		passive_bitmap;	//use each bit to indicate whether a channel needs passive scan, 1 for passive, 0 for active
};

struct channel_set_bitmap_with_size {
	struct channel_set_bitmap set;
	int size;
};

enum _RT_CHANNEL_DOMAIN_2G {
	RTW_RD_2G_NULL = 0,	/* Do not support 2G*/
	RTW_RD_2G_01 = 1,	/* Worldwide 13, Canada */
	RTW_RD_2G_02 = 2,	/* Europe, Japan */
	RTW_RD_2G_03 = 3,		/* Worldwide 11, US, Canada, Korea */
	RTW_RD_2G_04 = 4,		/* Japan */
	RTW_RD_2G_05 = 5,	/* France */
	RTW_RD_2G_06 = 6,	/* 2G Global, include channel 14 */
	RTW_RD_2G_07 = 7,	/* 2G Worldwide 13 */
	RTW_RD_2G_08 = 8,	/* 2G Global (Passive scan Ch14) Eu coarse-grained / Japan is included  */
	//===== Add new channel plan above this line===============//
	RT_CHANNEL_DOMAIN_2G_MAX,
};

enum _RT_CHANNEL_DOMAIN_5G {
	RTW_RD_5G_NULL = 0,		/*Do not support 5G*/
	RTW_RD_5G_01 = 1,		/*US, Canada, Australia, New Zealand, Mexico (w/o Weather radar), (w/o Ch120~Ch128)*/
	RTW_RD_5G_02 = 2,		/*Europe, Japan (W52, W53, W56)*/
	RTW_RD_5G_03 = 3,		/*Australia, New Zealand, US, Korea*/
	RTW_RD_5G_04 = 4,		/*Russia (w/o Ch136, Ch140)*/
	RTW_RD_5G_05 = 5,		/*Korea*/
	RTW_RD_5G_06 = 6,		/*FCC w/o DFS Channels, Jordan*/
	RTW_RD_5G_07 = 7,		/*Bolivia, Chile, El Salvador, Venezuela, China */
	RTW_RD_5G_08 = 8,		/*Venezuela, Indonesia (w/o Ch165)*/
	RTW_RD_5G_09 = 9,		/*China, Taiwan w/o DFS, Qatar*/
	RTW_RD_5G_10 = 10,		/*Japan (W52, W53), Israel, Bahrain, Egypt, India, China, Malaysia*/
	RTW_RD_5G_11 = 11,		/*Japan (W56)*/
	RTW_RD_5G_12 = 12,		/*Taiwan, (w/o Weather radar)(w/o Ch52, Ch120~Ch128)*/
	RTW_RD_5G_13 = 13,		/*Taiwan, Band2, Band4*/
	RTW_RD_5G_14 = 14,		/*Europe, Japan (W52), w/o DFS, Band1 only*/
	RTW_RD_5G_15 = 15,		/*Latin America, Indonesia*/
	RTW_RD_5G_16 = 16,		/*Lebanon*/
	RTW_RD_5G_17 = 17,		/*Russia*/
	RTW_RD_5G_18 = 18,		/*Taiwan (w/o Weather radar)(w/o Ch120~Ch128)*/
	RTW_RD_5G_19 = 19,		/*ETSI, FCC (w/o Weather radar)(w/o Ch120~Ch128)*/
	RTW_RD_5G_20 = 20,		/*Argentina(w/o Weather radar)(w/o Ch120~Ch128, Ch165)*/
	RTW_RD_5G_21 = 21,		/*Russia*/
	RTW_RD_5G_22 = 22,		/*US (include Ch144), Chile, Korea (2018 Dec 05 New standard, include ch144)*/
	RTW_RD_5G_23 = 23,		/*Malaysia*/
	RTW_RD_5G_24 = 24,		/*Japan, Europe*/
	RTW_RD_5G_25 = 25,		/*Europe, FCC*/
	RTW_RD_5G_26 = 26,		/*FCC*/
	RTW_RD_5G_27 = 27,		/*FCC w/o Weather radar(w/o Ch120~Ch128)*/
	RTW_RD_5G_28 = 28,		/*FCC w/o Band3 China*/
	RTW_RD_5G_29 = 29,		/*FCC w/o Band3*/
	RTW_RD_5G_30 = 30,		/*ETSI w/o DFS Band2&3*/
	RTW_RD_5G_31 = 31,		/*Europe*/
	RTW_RD_5G_32 = 32,		/*Europe*/
	RTW_RD_5G_33 = 33,		/*Canada (w/o Weather radar)(w/o Ch120~Ch128, include Ch144)*/
	RTW_RD_5G_34 = 34,		/*Australia, New Zealand (w/o Weather radar)(w/o Ch120~Ch128)*/
	RTW_RD_5G_35 = 35,		/**/
	RTW_RD_5G_36 = 36,		/*5G Worldwide (include Ch144) Band2&3 w/i DFS for AP mode.*/
	RTW_RD_5G_37 = 37,		/*5G Worldwide Band1&2*/
	RTW_RD_5G_38 = 38,		/*Chile (Band2,Band3)*/
	RTW_RD_5G_39 = 39,		/*Japan*/
	RTW_RD_5G_40 = 40,		/*Japan*/
	RTW_RD_5G_41 = 41,		/*Japan*/
	RTW_RD_5G_42 = 42,		/*Europe*/
	RTW_RD_5G_43 = 43,		/*Japan, FCC*/
	RTW_RD_5G_44 = 44,		/*FCC*/
	RTW_RD_5G_45 = 45,		/*FCC w/o Band3*/
	RTW_RD_5G_46 = 46,		/*Indonesia*/
	RTW_RD_5G_47 = 47,		/*Japan, Singapore*/
	RTW_RD_5G_48 = 48,		/*Japan*/
	RTW_RD_5G_49 = 49,		/**/
	RTW_RD_5G_50 = 50,		/*Russia*/
	RTW_RD_5G_51 = 51,		/*Tunisia*/
	RTW_RD_5G_52 = 52,		/*US (include Ch144)(2018 Dec 05 New standard, include ch144)Add FCC 5.9G Channel*/
	RTW_RD_5G_53 = 53,		/*Korea*/
	RTW_RD_5G_54 = 54,
	RTW_RD_5G_55 = 55,      /*5G Worldwide (include Ch144 and FCC 5.9G) Band2&3 w/i DFS for AP mode. */
	RTW_RD_5G_56 = 56,      /* Canada (w/o Weather radar) (w/o Ch120~Ch128, include Ch144) Add Canada 5.9G Channel*/
	RTW_RD_5G_57 = 57,      /*Europe*/
	RTW_RD_5G_58 = 58,      /*Russia*/
	RTW_RD_5G_59 = 59,      /*Bolivia*/
	RTW_RD_5G_60 = 60,      /*ETSI (include ch169/ch173)*/
	RTW_RD_5G_61 = 61,      /*Malaysia(include ch169/ch173)*/
	RTW_RD_5G_62 = 62,
	RTW_RD_5G_63 = 63,
	RTW_RD_5G_64 = 64,
	RTW_RD_5G_65 = 65,
	RTW_RD_5G_66 = 66,
	RTW_RD_5G_67 = 67,
	RTW_RD_5G_68 = 68,
	//===== Add new channel plan above this line===============//
	RT_CHANNEL_DOMAIN_5G_MAX
};

struct country {
	u8 char2[COUNTRY_CODE_LEN];
};

struct country_code_table_common_t {
	const struct country *country_table;
	u8 channel_plan;
	u8 pwr_lmt;
	int num;
};

//
// Channel Plan Type.
// Note:
//	We just add new channel plan when the new channel plan is different from any of the following
//	channel plan.
//	If you just wnat to customize the acitions(scan period or join actions) about one of the channel plan,
//	customize them in RT_CHANNEL_INFO in the RT_CHANNEL_LIST.
//
enum _RT_CHANNEL_DOMAIN {
	//===== new channel plan mapping, (2GDOMAIN_5GDOMAIN) =====//
	RT_CHANNEL_DOMAIN_WORLD_NULL = 0x20,
	RT_CHANNEL_DOMAIN_ETSI1_NULL = 0x21,
	RT_CHANNEL_DOMAIN_FCC1_NULL = 0x22,
	RT_CHANNEL_DOMAIN_MKK1_NULL = 0x23,
	RT_CHANNEL_DOMAIN_ETSI2_NULL = 0x24,
	RT_CHANNEL_DOMAIN_FCC1_FCC1 = 0x25,
	RT_CHANNEL_DOMAIN_WORLD_ETSI1 = 0x26,
	RT_CHANNEL_DOMAIN_MKK1_MKK1 = 0x27,
	RT_CHANNEL_DOMAIN_WORLD_KCC1 = 0x28,
	RT_CHANNEL_DOMAIN_WORLD_FCC2 = 0x29,
	RT_CHANNEL_DOMAIN_FCC2_NULL = 0x2A,
	RT_CHANNEL_DOMAIN_IC1_IC2 = 0x2B,
	RT_CHANNEL_DOMAIN_MKK2_NULL = 0x2C,
	RT_CHANNEL_DOMAIN_WORLD_CHILE1 = 0x2D,
	RT_CHANNEL_DOMAIN_WORLD1_WORLD1 = 0x2E,
	RT_CHANNEL_DOMAIN_WORLD_CHILE2 = 0x2F,
	RT_CHANNEL_DOMAIN_WORLD_FCC3 = 0x30,
	RT_CHANNEL_DOMAIN_WORLD_FCC4 = 0x31,
	RT_CHANNEL_DOMAIN_WORLD_FCC5 = 0x32,
	RT_CHANNEL_DOMAIN_WORLD_FCC6 = 0x33,
	RT_CHANNEL_DOMAIN_FCC1_FCC7 = 0x34,
	RT_CHANNEL_DOMAIN_WORLD_ETSI2 = 0x35,
	RT_CHANNEL_DOMAIN_WORLD_ETSI3 = 0x36,
	RT_CHANNEL_DOMAIN_MKK1_MKK2 = 0x37,
	RT_CHANNEL_DOMAIN_MKK1_MKK3 = 0x38,
	RT_CHANNEL_DOMAIN_FCC1_NCC1 = 0x39,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI1 = 0x3A,
	RT_CHANNEL_DOMAIN_ETSI1_ACMA1 = 0x3B,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI6 = 0x3C,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI12 = 0x3D,
	RT_CHANNEL_DOMAIN_KCC1_KCC2 = 0x3E,
	RT_CHANNEL_DOMAIN_FCC1_FCC11 = 0x3F,
	RT_CHANNEL_DOMAIN_FCC1_NCC2 = 0x40,
	RT_CHANNEL_DOMAIN_GLOBAL_NULL = 0x41,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI4 = 0x42,
	RT_CHANNEL_DOMAIN_FCC1_FCC2 = 0x43,
	RT_CHANNEL_DOMAIN_FCC1_NCC3 = 0x44,
	RT_CHANNEL_DOMAIN_WORLD_ACMA1 = 0x45,
	RT_CHANNEL_DOMAIN_FCC1_FCC8 = 0x46,
	RT_CHANNEL_DOMAIN_WORLD_ETSI6 = 0x47,
	RT_CHANNEL_DOMAIN_WORLD_ETSI7 = 0x48,
	RT_CHANNEL_DOMAIN_WORLD_ETSI8 = 0x49,
	RT_CHANNEL_DOMAIN_IC2_IC2 = 0x4A,
	RT_CHANNEL_DOMAIN_KCC1_KCC3 = 0x4B,
	RT_CHANNEL_DOMAIN_FCC1_FCC15 = 0x4C,
	RT_CHANNEL_DOMAIN_FCC2_MEX1 = 0x4D,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI22 = 0x4E,
	RT_CHANNEL_DOMAIN_NULL_MKK9 = 0x4F,
	RT_CHANNEL_DOMAIN_WORLD_ETSI9 = 0x50,
	RT_CHANNEL_DOMAIN_WORLD_ETSI10 = 0x51,
	RT_CHANNEL_DOMAIN_WORLD_ETSI11 = 0x52,
	RT_CHANNEL_DOMAIN_FCC1_NCC4 = 0x53,
	RT_CHANNEL_DOMAIN_WORLD_ETSI12 = 0x54,
	RT_CHANNEL_DOMAIN_FCC1_FCC9 = 0x55,
	RT_CHANNEL_DOMAIN_WORLD_ETSI13 = 0x56,
	RT_CHANNEL_DOMAIN_FCC1_FCC10 = 0x57,
	RT_CHANNEL_DOMAIN_MKK2_MKK4 = 0x58,
	RT_CHANNEL_DOMAIN_WORLD_ETSI14 = 0x59,
	RT_CHANNEL_DOMAIN_NULL_FCC19 = 0x5A,
	RT_CHANNEL_DOMAIN_NULL_FCC20 = 0x5B,
	RT_CHANNEL_DOMAIN_NULL_FCC21 = 0x5C,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI23	= 0x5D,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI2 = 0x5E,
	RT_CHANNEL_DOMAIN_MKK2_MKK10 = 0x5F,
	RT_CHANNEL_DOMAIN_FCC1_FCC5 = 0x60,
	RT_CHANNEL_DOMAIN_FCC2_FCC7 = 0x61,
	RT_CHANNEL_DOMAIN_FCC2_FCC1 = 0x62,
	RT_CHANNEL_DOMAIN_WORLD_ETSI15 = 0x63,
	RT_CHANNEL_DOMAIN_MKK2_MKK5 = 0x64,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI16 = 0x65,
	RT_CHANNEL_DOMAIN_FCC1_FCC14 = 0x66,
	RT_CHANNEL_DOMAIN_FCC1_FCC12 = 0x67,
	RT_CHANNEL_DOMAIN_FCC2_FCC14 = 0x68,
	RT_CHANNEL_DOMAIN_FCC2_FCC12 = 0x69,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI17 = 0x6A,
	RT_CHANNEL_DOMAIN_WORLD_FCC16 = 0x6B,
	RT_CHANNEL_DOMAIN_WORLD_FCC13 = 0x6C,
	RT_CHANNEL_DOMAIN_FCC2_FCC15 = 0x6D,
	RT_CHANNEL_DOMAIN_WORLD_FCC12 = 0x6E,
	RT_CHANNEL_DOMAIN_NULL_ETSI8 = 0x6F,
	RT_CHANNEL_DOMAIN_NULL_ETSI18 = 0x70,
	RT_CHANNEL_DOMAIN_NULL_ETSI17 = 0x71,
	RT_CHANNEL_DOMAIN_NULL_ETSI19 = 0x72,
	RT_CHANNEL_DOMAIN_WORLD_FCC7 = 0x73,
	RT_CHANNEL_DOMAIN_FCC2_FCC17 = 0x74,
	RT_CHANNEL_DOMAIN_WORLD_ETSI20 = 0x75,
	RT_CHANNEL_DOMAIN_FCC2_FCC11 = 0x76,
	RT_CHANNEL_DOMAIN_WORLD_ETSI21 = 0x77,
	RT_CHANNEL_DOMAIN_FCC1_FCC18 = 0x78,
	RT_CHANNEL_DOMAIN_MKK2_MKK1 = 0x79,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI25 = 0x7A,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI24 = 0x7B,
	RT_CHANNEL_DOMAIN_ETSI1_ETSI26 = 0x7C,
	RT_CHANNEL_DOMAIN_MKK1_MKK11 = 0x7D,
	RT_CHANNEL_DOMAIN_MKK2_MKK11 = 0x7E,
	RT_CHANNEL_DOMAIN_WORLDWIDE = 0x7F,
	RT_CHANNEL_DOMAIN_BR_BR = 0x80,
	RT_CHANNEL_DOMAIN_IC_IC = 0x81,

	/* ===== Add new channel plan above this line. ===== */
	RT_CHANNEL_DOMAIN_MAX
};

/* Fasten in ROM CODE, revise cautiously. */
enum channel_group {
	CHANNEL_GROUP_2G = 0,
	CHANNEL_GROUP_5G_LOW,
	CHANNEL_GROUP_5G_MID,
	CHANNEL_GROUP_5G_HIGH,
	CHANNEL_GROUP_NUM
};

extern const struct _RT_CHANNEL_PLAN_MAP RTW_ChannelPlanMap[RT_CHANNEL_DOMAIN_MAX];
extern const struct channel_set_bitmap_with_size RTW_ChannelPlanBitmap2G[RT_CHANNEL_DOMAIN_2G_MAX];
extern const struct channel_set_bitmap_with_size RTW_ChannelPlanBitmap5G[RT_CHANNEL_DOMAIN_5G_MAX][3];
extern const u8 rtw_channelplan_dfsflag_5g[RT_CHANNEL_DOMAIN_5G_MAX];
extern const u8 country_code_table_num;
extern const struct country_code_table_common_t country_code_table_common[];
extern const u8 country_code_table_common_num;

extern struct wifi_user_conf wifi_user_config __attribute__((aligned(64)));

void wifi_set_user_config(void);

#ifdef __cplusplus
}
#endif

#endif
