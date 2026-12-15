/**
  ******************************************************************************
  * @file    wifi_intf_drv_to_app_internal.h
  * @author
  * @version
  * @date
  * @brief   The API of this file is for internal use and does not guarantee stability.
  *          If customers using RTOS need to use it, please contact realtek to provide an official API.
  ******************************************************************************
  * @attention
  *
  * This module is a confidential and proprietary property of RealTek and
  * possession or use of this module requires written permission of RealTek.
  *
  * Copyright(c) 2024, Realtek Semiconductor Corporation. All rights reserved.
  ******************************************************************************
  */

#ifndef __WIFI_CONF_INTERNAL_H
#define __WIFI_CONF_INTERNAL_H

#include "wifi_api_types.h"
#ifndef CONFIG_WHC_HOST_LINUX
#include "lwip_netconf.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define RTW_SEND_AND_WAIT_ACK 				2
#define RTW_SEND_BY_HIGH_RATE				4 // IEEE80211_OFDM_RATE_54MB
#define RTW_NAV_BY_USER						8

#define MAX_WPA_IE_LEN (257)
#define MAX_WPS_IE_LEN (512)
#define MAX_P2P_IE_LEN (256)
#define MAX_WFD_IE_LEN (128)
#define MAX_FT_IE_LEN (256)

#define RTW_OWE_KEY_LEN		32 /*32(Temporarily support group 19 with 256 bit public key)*/

/**
 * @brief The enumeration lists the type of pmksa operations.
 */
enum {
	PMKSA_SET = 0,
	PMKSA_DEL = 1,
	PMKSA_FLUSH = 2,
};

/**
  * @brief  only internal used events.
  */
enum  {
	/* only internal used */
	RTW_EVENT_INTERNAL_BASE				= 100,
	RTW_EVENT_RX_MGNT					= 101,
	RTW_EVENT_RX_MGNT_AP				= 102,
	RTW_EVENT_EXTERNAL_AUTH_REQ			= 103,

	RTW_EVENT_WPA_STA_4WAY_START		= 104,
	RTW_EVENT_WPA_AP_4WAY_START			= 105,
	RTW_EVENT_WPA_STA_4WAY_RECV			= 106,
	RTW_EVENT_WPA_AP_4WAY_RECV			= 107,
	RTW_EVENT_WPA_SET_PSK_INFO			= 108,

	RTW_EVENT_OWE_START_CALC			= 109,
	RTW_EVENT_OWE_PEER_KEY_RECV			= 110,

	RTW_EVENT_KVR_CAP_UPDATE			= 111,
	RTW_EVENT_NB_RESP_RECV				= 112,
	RTW_EVENT_BTM_REQ_RECV				= 113,
	RTW_EVENT_BTM_DEBUG_CMD				= 114,
	RTW_EVENT_FT_AUTH_START				= 115,
	RTW_EVENT_FT_RX_MGNT				= 116,

	RTW_EVENT_DEAUTH_INFO_FLASH			= 117,

	RTW_EVENT_SME_AUTH_TIMEOUT			= 118,
	RTW_EVENT_SME_ASSOC_TIMEOUT			= 119,
	RTW_EVENT_SME_RX_MLME_MGNT			= 120,
	RTW_EVENT_SME_TX_MLME_MGNT			= 121,
	RTW_EVENT_SME_RX_ASSOC_RESP			= 122,
	RTW_EVENT_SME_RX_UNPROT_MLME_MGMT	= 123,

	RTW_EVENT_WPA_P2P_CHANNEL_RDY		= 124, /**< STA mode: inform host channel switch ready */
	RTW_EVENT_WTN_ZRPP_GET_AP_INFO		= 125,

	RTW_EVENT_ADDBA_NEGO				= 126,

	RTW_EVENT_DFS_CAC_DONE				= 127, /**< DFS master: CAC passed, host brings AP netif link up */

	RTW_EVENT_RADAR_PROC_RPT			= 128, /**< Radar report ready */

	RTW_EVENT_OPERATION_CH_SWITCH		= 129, /**< STA/SOFTAP operating channel may change in driver; notify host, which is unaware */

	RTW_EVENT_INTERNAL_MAX,
};

/**
  * The enumeration lists the p2p role type.
  */
enum rtw_p2p_role {
	P2P_ROLE_DISABLE = 0,
	P2P_ROLE_DEVICE = 1,
	P2P_ROLE_CLIENT = 2,
	P2P_ROLE_GO = 3
};

enum gen_ie_type {
	P2PWPS_PROBE_REQ_IE = 0,
	P2PWPS_PROBE_RSP_IE,
	P2PWPS_BEACON_IE,
	P2PWPS_ASSOC_REQ_IE,
	P2PWPS_ASSOC_RSP_IE
};

/**********************************************************************************************
 *                                     wpa_lite structures
 *********************************************************************************************/
/**
 * @brief  The structure is pmksa ops.
 */
struct rtw_pmksa_ops_t {
	u8 ops_id;
	u8 wlan_idx;
	u8 pmkid[16];
	u8 mac_addr[6];
	u8 pmk[32]; /**< Pmksa is maintained in NP when use wpa_lite.*/
};

/**
 * @brief  The structure is crypt info.
 */
struct rtw_crypt_info {
	u8 pairwise;            /**<  Indicate pairwise(1) key or group key(0). */
	u8 mac_addr[6];
	u8 wlan_idx;
	u16 key_len;
	u8 key[32];
	u8 key_idx;
	u8 driver_cipher;
	u8 transition_disable_exist;
	u8 transition_disable_bitmap;
	u8 device_id : 5;       /**<  tx_raw: Flag for no linked peer, and will be converted to camid when force_cam_entry = 1. */
	u8 force_cam_entry : 1; /**<  tx_raw must set force_cam_entry = 1. Upper layer direct set specified cam entry, not dependent on 4 way or stainfo. */
	u8 rpt_mode : 1;
#ifdef CONFIG_80211BE_MLO
	u8 link_valid : 1;      /**<  MLO group key (GTK / IGTK) of one link, link_id is valid. */
	u8 link_id : 4;         /**<  MLO link id of the group key. */
#endif
};

/**
 * @brief  The structure is status of wpa_4way.
 */
struct rtw_wpa_4way_status {
	u8 mac_addr[6];             /**< Mac addr of 4-way interactive peer device. */
	u8 wlan_idx;              /**< Index of wlan interface. */
	u8 is_start : 1;          /**< Start(1) or stop(0) of 4way/2way exchange. */
	u8 is_grpkey_update : 1;  /**< Indicate first key change(0) or update grp_key change(1). */
	u8 is_success : 1;        /**< Result of 4way/2way exchange: 0-fail; 1-success. */
};

/**
* @brief  The structure is used to store configuration of SAE protocol
* which is used in secure auth process.
*/
struct wpa_sae_param_t {
	unsigned char 		peer_mac[6];
	unsigned char 		self_mac[6];
	u8					h2e;  /**< A flag indicating the use of Hash-to-Element (H2E) optimization in SAE. */
	u8					sae_reauth_limit;
	u8					rsn_auth_key_mgmt[4];
#ifdef CONFIG_80211BE_MLO
	u8					mlo;
#endif
};

/**
 * @brief  The structure is used to describe the DH(Diffie-Hellman) params of
 *         OWE(Opportunistic Wireless Encryption).
 * @note  Temporarily support group 19 with 256 bit public key, i.e., group = 19, pub_key_len = 32.
 */
struct rtw_owe_param_t {
	u16 group;                   /**< Specify the DH group number used for public key generation. */
	u8 pub_key[RTW_OWE_KEY_LEN]; /**< The public key for OWE. */
	u8 pub_key_len;              /**< The length of the public key.*/
	u8 peer_mac[6];              /**< The MAC address of the peer device.*/
};

struct rtw_kvr_param_t {
#if defined(CONFIG_IEEE80211V) || defined(CONFIG_IEEE80211K) || defined(CONFIG_IEEE80211R)
	u8 nb_active;
	u8 btm_active;
	unsigned char 		peer_mac[6];
	unsigned char 		self_mac[6];
#ifdef CONFIG_IEEE80211R
	u8 ft_active;
	u16 mdid;
	u8 ft_cap;
	u8 privacy;
	u32 grp_privacy;
	u8 ie[5 + MAX_WPA_IE_LEN + MAX_FT_IE_LEN + RSNXE_MAX_LEN]; /**<  1.NP->AP: rsnie + rsnxe_ie; 2.AP->NP: mdie+rsnie+ftie*/
	u32 ielen;
#endif
#endif
};

/**
 * @brief  The structure is ethernet hdr format.
 */
struct wlan_ethhdr_t {
	unsigned char		daddr[ETH_ALEN];
	unsigned char		saddr[ETH_ALEN];
	unsigned short		type;
};

struct rtw_event_deauth_info_flash {
	struct deauth_info *deauth_data;
	u32 deauth_date_len;
	u8 flash_operation;  /* FLASH_READ or FLASH_WRITE */
};

struct rtw_event_sme_auth_timeout {
	u8 bssid[6];
};

/* Structs for events which need report both info and frame at the same time */
struct rtw_event_sme_rx_assoc_resp {
	u8 uapsd_ac_enable;
	u32 frame_len;
	u8 frame[];
};

struct rtw_event_rx_mgnt {
	u8 channel;
	u8 frame_type;
	u32 frame_len;
	u8 frame[];
};

struct rtw_event_nb_resp_recv {
	u8 from_btm;
	u32 frame_len;
	u8 frame[];
};

/* Structs for events which only need report frame */
struct rtw_event_report_frame {
	u32 frame_len;
	u8 frame[];
};

struct rtw_event_ch_switch {
	u8 iface;
	u8 channel;		/* primary channel */
	u8 bwmode;		/* 0: 20MHz, 1: 40MHz */
	u8 ch_offset;	/* secondary channel offset, 0: none, 1: upper, 3: lower */
};

struct rtw_event_radar_proc_rpt_info {
	u8 rpt_type : 3;
	u8 rpt_seg_start : 1;
	u8 rpt_seg_end : 1;
	u8 bw_idx : 2;
	u8 chirp_width : 2;
	u8 channel;
	u8 frame_num;
	u8 frame_interval;             /**< unit ms */
	u8 fft_num_sub;
	s16 fft_strt_idx;
	u16 chirp_num;
	u8 doppler_t2f_step[3];
	s16 doppler_t2f_strt_idx[3];
	s16 doppler_t2f_end_idx[3];
	u16 doppler_sample_num;
	float aagc_gain;
	float dagc_gain_normal_mode[4];
	s16 isolation;                /**< Antenna isolation in dBm (carried from NP via IPC) */
	s16 range_leakage_dBx10;     /**< Range leakage power encoded as 5-bit exp + 11-bit mantissa */
	u32 radar_data_length;
	u8 radar_data[];
};

struct rtw_task_size {
	/* common task size */
#if defined(CONFIG_WHC_NONE) || defined(CONFIG_WHC_DEV)
	u16 little_task;
	u16 single_task;
#if defined (CONFIG_FW_DRIVER_COEXIST) && CONFIG_FW_DRIVER_COEXIST
	u16 resume_task;
#endif
#endif
	/* IPC mode task size */
#if defined(CONFIG_WHC_INTF_IPC)
#if defined(CONFIG_WHC_HOST)
	u16 ipc_unblk_api_task;
	u16 ipc_blk_api_task;
	u16 ipc_msg_q_task;
#elif defined(CONFIG_WHC_DEV)
	u16 ipc_dev_api_task;
#endif
	/* Card mode task size */
#else
#if defined(CONFIG_WHC_HOST)
	u16 whc_hst_api_task;
#elif defined(CONFIG_WHC_DEV)
	u16 whc_dev_api_task;
#endif
#endif
};

#ifndef CONFIG_WHC_HOST_LINUX
/**
 * @brief  The structure is join block param.
 */
struct internal_block_param {
	void				*sema;
};

/**
 * @brief  The structure is used to describe net device.
 */
struct net_device {
	void			*priv;		/**<  Pointer to private data. */
	unsigned char		dev_addr[6];	/**<  Set during bootup. */
	u8 iface_type;
};

/**
 * @brief  The structure is used to describe wlan info.
 */
struct _Rltk_wlan_t {
	struct net_device	dev;		/**<  Binding wlan driver netdev. */
	void			*skb;		/**<  Pending Rx packet. */
	unsigned int		tx_busy;
	unsigned int		rx_busy;
	unsigned char		enable;
	rtos_sema_t			netif_rx_sema;	/**<  Prevent race condition on .skb in rltk_netif_rx(). */
};
extern struct _Rltk_wlan_t rltk_wlan_info[WLAN_NET_IF_NUM];

#define netdev_priv(dev)		dev->priv
#define rtw_is_netdev_enable(idx)	(rltk_wlan_info[idx].enable)
#define rtw_get_netdev(idx)		(&(rltk_wlan_info[idx].dev))
#endif

/**
  * @brief  Old version raw data description, only used for driver internal send mgnt frames.
  */
struct _raw_data_desc_t {
	unsigned char		wlan_idx;      /**< Index of wlan interface which will transmit. */
	unsigned char		*buf;          /**< Poninter of buf where raw data is stored.*/
	unsigned short		buf_len;      /**< The length of raw data.*/
	unsigned short		flags;        /**< Send options.*/
};

#ifdef CONFIG_WHCH
struct rtw_stats_info_by_port {
	u32	rx_bytes_in2s;				/*!< total bytes received         */
	u32 rx_byte_uni_in2s;			/*halbb just print for debug*/
	u32 rx_packets;					/*!< total packets received       */
};

struct rtw_stats_info_by_sta {
	u8 macid;
	u8 port;	/* iface port this sta belongs to: WHC_STA/AP/NAN_PORT */
	u8 mac_addr[6];
	u16 stainfo_rx_data_pkts_in2s;
	u32 stainfo_rx_byte_uni_in2s;
};

struct rtw_stats_info {
	u32 NumRxOkInPeriod;
	u32 NumRxUnicastOkInPeriod;
	u8 sta_num;
	struct rtw_stats_info_by_port	port_stats_info[2];	/* consider sta & softap */
	struct rtw_stats_info_by_sta	sta_stats_info[16];	// MACID_HW_MAX_NUM
};

struct rtw_event_addba_nego {
	u8 iface_type;
	u8 operation;	/* BIT0: setup(on addba_req), BIT1: del(on addba_del) */
	u8 macid;
	u8 mac_addr[ETH_ALEN];
	u16 tid;
};
#endif

#ifdef CONFIG_NAN
#define MAX_MATCHING_FILTERS           (8)
#define MAX_MATCHING_FILTER_LEN        (32)
/**
 * @brief Describes a NAN function Rx / Tx filter.
 */
struct rtw_nan_func_filter {
	u8 filter[MAX_MATCHING_FILTER_LEN]; /**  the content of the filter. */
	u8 len; /** the length of the filter. */
};

/**
 * @brief Describes a NAN function corresponding to struct cfg80211_nan_func.
 */
struct rtw_nan_func_t {
	u8 type;
	u8 service_id[6];
	u8 publish_type;
	bool close_range;
	bool publish_bcast;
	bool subscribe_active;
	u8 followup_id;
	u8 followup_reqid;
	struct rtw_mac followup_dest;
	u32 ttl;
	const u8 *serv_spec_info;
	u8 serv_spec_info_len;
	bool srf_include;
	const u8 *srf_bf;
	u8 srf_bf_len;
	u8 srf_bf_idx;
	struct rtw_mac *srf_macs;
	int srf_num_macs;
	struct rtw_nan_func_filter *rx_filters;
	struct rtw_nan_func_filter *tx_filters;
	u8 num_tx_filters;
	u8 num_rx_filters;
	u8 instance_id;
	u64 cookie;
};

/**
 * @brief The enumeration lists the NAN cmd type.
 */
enum nan_cmd_type {
	/* NAN cmd type */
	NAN_CMD_TYPE_NONE 		= 0,
	NAN_CMD_TYPE_NATIVE_IW 	= 1,
	NAN_CMD_TYPE_NANDOW 	= 2
};

#endif

/**
  * @brief  the parameters for edcca test, only used for driver internal to set the edcca.
  */
struct rtw_edcca_param_t {
	unsigned int edcca_mode; /**< 0: normal; 1: ETSI; 2 Janpan; 9: Disable */
	int edcca_th; /**< EDCCA threshold, unit is dBm, the scope is [-128, 127], and the minimum step is 1.*/
};

/**
 * @brief  Country code and channel plan read from efuse.
 */
struct rtw_efuse_regd {
	u8 country_code[2]; /**< Country code, 0xff 0xff if not programmed. */
	u8 channel_plan;    /**< Channel plan code. */
	u8 rsvd;            /**< Reserved. */
};

/**
 * @brief  Regulatory domain to apply.
 */
struct rtw_regd_info {
	u8 country_code[2];     /**< Country code, 0xff 0xff if set by channel plan. */
	u8 channel_plan;        /**< Channel plan code. */
	u8 pwr_lmt;             /**< Tx power limit index. */
	u8 dfs_band;            /**< DFS_5G_BAND2/3/4 bits of the 5G channel plan. */
	u8 by_chplan : 1;         /**< 1: set by channel plan. */
	u8 refresh_txpwr_11d : 1; /**< 1: refresh tx power if pwr_lmt changed (11d). */
	u8 rsvd[2];             /**< Reserved. */
	u16 chan_bitmap[4];     /**< Channel bitmap of 2G / 5G_LOW / 5G_MID / 5G_HIGH. */
	u16 passive_bitmap[4];  /**< Passive scan channel bitmap, same layout as chan_bitmap. */
};

/**
 * @brief  Set the current Media Access Control (MAC) address
 *	(or Ethernet hardware address) of the 802.11 device.
 * @param[in]  idx: Set STA or SoftAP mac address.
 * @param[in]  mac: Pointer to the mac address.
 * @param[in]  efuse: Set mac address to efuse or set to RAM.
 * @return  RTK_SUCCESS or RTK_FAIL
 * @note  Set to Efuse(efuse = 1): effective after reboot.
 * Set to RAM(efuse = 0): reboot will lose effectiveness. (RECOMMENDED)
 */
int wifi_set_mac_address(int idx, unsigned char *mac, u8 efuse);

/**
 * @brief  for wifi certification of ETSI mode
 * @param[in]  edcca_mode: 0: normal; 1: ETSI; 2 Janpan; 9: Disable
 * @param[in]  edcca_th: EDCCA threshold, unit is dBm, the scope is
 *	[-60, -80], and the minimum step is 1.
 * @return  null.
 */
void wifi_set_edcca_param(struct rtw_edcca_param_t *param);

/**
 * @brief  Set global variable wifi_wpa_mode.
 * @param[in]  wpa_mode:
 	(RTW_WPA_AUTO_MODE,RTW_WPA_ONLY_MODE, RTW_WPA2_ONLY_MODE,
	RTW_WPA3_ONLY_MODE,RTW_WPA_WPA2_MIXED_MODE, RTW_WPA2_WPA3_MIXED_MODE).
 * @return  0:success  -1:fail.
 */
int wifi_set_wpa_mode(u8 wpa_mode);

/**
 * @brief  Dynamically modify the working mode of pmf.
 * @param[in]  pmf_mode:
 	0: none
 	1: optional
 	2: required
 * @return  0:success  -1:fail.
 */
int wifi_set_pmf_mode(u8 pmf_mode);

/**
 * @brief  wpa notify wifi driver status of 4-way/2-way handshake.
 * wifi driver will do disconnect and autoreconnect when fail & inform coex
 * @param[in] rtw_wap_4way_status
 * @return  null.
 */
void wifi_wpa_4way_status_indicate(struct rtw_wpa_4way_status *rpt_4way);

/**
 * @brief  notify wifi driver the ip address is successfully obtained
 * @param[in] None
 * @return  null.
 */
void wifi_dhcp_success_indicate(void);

/**
 * @brief  for wpa to set key to driver
 * @param[in]  rtw_crypt_info
 * @return  0:success  -1:fail.
 */
int wifi_wpa_add_key(struct rtw_crypt_info *crypt);

/**
 * @brief  for wpa to set/del/flush pmksa
 * @param[in]  pmksa_ops
 * @return  null.
 */
void wifi_wpa_pmksa_ops(struct rtw_pmksa_ops_t *pmksa_ops);

/**
 * @brief  for owe to set DH params
 * @param[in]  owe_param
 * @return  null.
 */
void wifi_set_owe_param(struct rtw_owe_param_t *owe_param);

/**
 * @brief  Set Management Frame Protection Support.
 * @param[in] value:
 * 	0) NO_MGMT_FRAME_PROTECTION: not support
 * 	1) MGMT_FRAME_PROTECTION_OPTIONAL: capable
 * 	2) MGMT_FRAME_PROTECTION_REQUIRED: required
 * @return  RTK_SUCCESS if setting Management Frame Protection Support successful.
 * @return  RTK_FAIL otherwise.
 */
int wifi_set_mfp_support(unsigned char value);


/**
 * @brief  Set group id of SAE.
 * @param[in] value:group id which want to be set
 * @return  RTK_SUCCESS if setting is successful.
 * @return  RTK_FAIL otherwise.
 */
int wifi_set_group_id(unsigned char value);

/**
 * @brief  Enqueue join cmd.
 * @param[in]  None
 * @return  RTK_SUCCESS if enqueue join cmd successful.
 * @return  RTK_FAIL otherwise.
 */
int wifi_start_join_cmd(void);

/**
 * @brief  for wpa supplicant indicate sae status.
 * @param[in] wlan_idx:STA_WLAN_IDX or SOFTAP_WLAN_IDX.
 * @param[in] status:sae_status which will be indicated.
 * @param[in] mac_addr:pointer of sae peer's mac_addr .
 * @return  RTK_SUCCESS if setting is successful.
 * @return  RTK_FAIL otherwise.
 */
int wifi_sae_status_indicate(u8 wlan_idx, u16 status, u8 *mac_addr);

/**
 * @brief  notify NP that external auth (SAE) is starting.
 * @param[in] wlan_idx: STA_WLAN_INDEX.
 * @return  RTK_SUCCESS if setting is successful.
 * @return  RTK_FAIL otherwise.
 */
int wifi_external_auth_start(u8 wlan_idx);

/**
 * @brief  send raw frame
 * @param[in]  raw_data_desc: the pointer of struct _raw_data_desc_t,
 * 	which describe related information, include the pointer of raw frame and so on.
 * @return  RTK_FAIL or RTW SUCCESS
 */
int wifi_send_mgnt(struct _raw_data_desc_t *raw_data_desc);

/**
 * @brief  for wpa supplicant indicate ft status.
 * @param[in] status:ft_status which will be indicated.
 * @return  null.
 */
int wifi_ft_status_indicate(struct rtw_kvr_param_t *kvr_param, u16 status);

/**
 * @brief  enable or disable pmk cache.
 * @param[in] value:1 for enable, 0 for disable
 * @return  RTK_SUCCESS if setting is successful.
 * @return  RTK_FAIL otherwise.
 */
int wifi_set_pmk_cache_enable(unsigned char value);

/**
 * @brief  Set the wps phase
 * 	wps: Wi-Fi Protected Setup
 * @param[in]  is_trigger_wps: to trigger wps function or not
 * 	is_trigger_wps value should only be 0 or 1
 * @return  RTK_SUCCESS or RTK_FAIL
 */
int wifi_set_wps_phase(u8 wlan_idx, unsigned char is_trigger_wps);

/**
 * @brief  Set the eap phase to wifi driver
 * @param[in]  is_trigger_eap: to trigger 802.1X EAP function or not
 * @return    RTK_SUCCESS or RTK_FAIL
 */
int wifi_set_eap_phase(unsigned char is_trigger_eap);

/**
 * @brief  get the current eap phase from wifi driver
 * @param[in]  eap_phase: Pointer to store the eap phase
 * 1: indicate 802.1X EAP is triggered
 * 0: indicate 802.1X EAP is not triggered
 * @return    RTK_SUCCESS or RTK_FAIL
 */
int wifi_get_eap_phase(u8 *eap_phase);

/**
 * @brief  Set the current eap authentication method to wifi driver
 * @param[in]  eap_method: the current 802.1x EAP authentication method
 * @return    RTK_SUCCESS or RTK_FAIL
 */
int wifi_set_eap_method(unsigned char eap_method);

/**
 * @brief  send 802.1X EAP frame
 * @param[in]  wlan_idx: the wlan interface index,
 * 	wlan_idx should be STA_WLAN_INDEX or SOFTAP_WLAN_INDEX
 * @param[in]  buf: the pointer to buf which store the EAP frame
 * @param[in]  buf_len: the length of buf
 * @param[in]  flags: reserved, set to 0
 * @return  RTK_FAIL or RTW SUCCESS
 */
int wifi_if_send_eapol(unsigned char wlan_idx, char *buf, u16 buf_len, u16 flags);

/**
  * @brief  for bt to trigger wl pll ready
  * @param[in]  need [1-wake wl pll ready; 0-off wl pll]
  * @return  RTK_SUCCESS or RTK_FAIL.
  */
int wifi_wake_pll_rdy_in_ps_state(u8 need);

/**
  * @brief  for bt on to disable/enable ips/lps function
  * @param[in] enable [DISABLE-disable and leave ips/lps; ENABLE-Release the control of BT ON over IPS/LPS]
  */
void wifi_ps_en_by_bt_state(u8 enable);

/**
 * @brief  Enable Wi-Fi interface-2.
 * @return
 *    - @ref RTK_SUCCESS : Success, wifi open RTW_MODE_AP .
 *    - @ref RTK_FAIL : Otherwise.
 */
int _wifi_on_ap(void);
/**
 * @brief  Disable Wi-Fi interface-2.
 * @return
 *    - @ref RTK_SUCCESS : Close ap mode.
 *    - @ref RTK_FAIL : Otherwise.
 */
int _wifi_off_ap(void);

/**
 * @brief  Set WPS IE in Probe Request/Probe Response/Beacon/
 * 	Association Request/Association Response.
 * @param[in]  wlan_idx: The wlan interface index, can be STA_WLAN_INDEX or SOFTAP_WLAN_INDEX.
 * @param[in]  buf: The pointer to buf which store the WPS IE.
 * @param[in]  buf_len: The length of buf.
 * @param[in]  flags:
 *                  - \b P2PWPS_PROBE_REQ_IE: Set WPS ie in Probe Request.
 *                  - \b P2PWPS_PROBE_RSP_IE: Set WPS ie in Probe Response.
 *                  - \b P2PWPS_BEACON_IE: Set WPS ie in Beacon.
 *                  - \b P2PWPS_ASSOC_REQ_IE: Set WPS ie in Association Request.
 *                  - \b P2PWPS_ASSOC_RSP_IE: Set WPS ie in Association Response.
 * @return  @ref RTK_FAIL or @ref RTK_SUCCESS.
 */
int wifi_set_gen_ie(unsigned char wlan_idx, char *buf, u16 buf_len, u16 flags);

void wifi_event_init(void);
void wifi_indication(u32 event, u8 *evt_info, s32 evt_len);
void wifi_indication_ext(u32 event, u8 *info_buf, s32 info_len, u8 *frame_buf, s32 frame_len);
int wifi_event_handle(u32 event_cmd, u8 *evt_info);
void wifi_set_task_size(void);
s32 wifi_radar_send_data(u16 frame_num, u8 frame_type, u8 *data);
s32 wifi_dev_dhcp(u8 idx, u32 *ipinfo);
extern struct rtw_task_size g_rtw_task_size;

#ifdef __cplusplus
}
#endif

#endif
