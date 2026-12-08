/**
  ******************************************************************************
  * @file    whc_def.h
  * @author
  * @version
  * @date
  * @brief
  ******************************************************************************
  * @attention
  *
  * This module is a confidential and proprietary property of RealTek and
  * possession or use of this module requires written permission of RealTek.
  *
  * Copyright(c) 2024, Realtek Semiconductor Corporation. All rights reserved.
  ******************************************************************************
  */

#ifndef __WHC_DEF_H_
#define __WHC_DEF_H_

#define BASIC_API_BASE						0x0000
#define EXT_API_BASE						0x1000
#define INTER_API_BASE						0x2000
#define MISC_API_BASE						0x3000
#define NAN_API_BASE						0x4000
#define P2P_API_BASE						0x5000
#define PROXY_API_BASE						0x6000
#define WTN_API_BASE						0x8000
#define XMESH_API_BASE						0x9000

#ifndef WHC_BT_ID_BASE
#define WHC_BT_ID_BASE						0xa5a5a540
#endif

#define WHC_API_PROCESS_DONE				0

#define WHC_MP_MSG_BUF_SIZE					4096
/* WHC_MP_MSG_BUF_SIZE exceeds the ~1500B per-transfer limit of USB/SDIO/SPI
 * (roughly one TCP/IP packet size), so the buffer is split into WHC_MP_FRAG_NUM fragments. */
#define WHC_MP_FRAG_NUM						3
#define WHC_MP_FRAG_SIZE					((WHC_MP_MSG_BUF_SIZE + WHC_MP_FRAG_NUM - 1) / WHC_MP_FRAG_NUM) // (4096 + 3 - 1) / 3 = 1366

enum WHC_WIFI_C2H_API_ID {
	/* 0x0001~0x1000 reserved for basic API */
	WHC_API_SCAN_USER_CALLBACK					= BASIC_API_BASE + 1,
	WHC_API_SCAN_EACH_REPORT_USER_CALLBACK		= BASIC_API_BASE + 2,

	WHC_API_AP_CH_SWITCH						= BASIC_API_BASE + 5,
	WHC_API_WIFI_EVENT							= BASIC_API_BASE + 6,
	WHC_API_PROMISC_CALLBACK					= BASIC_API_BASE + 7,
	WHC_API_GET_LWIP_INFO						= BASIC_API_BASE + 8,
	WHC_API_SET_NETIF_INFO						= BASIC_API_BASE + 9,
	WHC_API_CFG80211_SCAN_REPORT				= BASIC_API_BASE + 10,
	WHC_API_IP_TABLE_CHK						= BASIC_API_BASE + 11,
	WHC_API_IP_ACS								= BASIC_API_BASE + 12,
	WHC_API_UPDATE_REGD_EVENT					= BASIC_API_BASE + 13,

	/* 0x2001~0x3000 reserved for inter API */
	WHC_API_DEV_SYNC_IP_INFO					= INTER_API_BASE + 1,

	/* 0x4001~0x5000 reserved for nan API */
	WHC_API_CFG80211_NAN_REPORT_MATCH_EVENT		= NAN_API_BASE + 1,
	WHC_API_CFG80211_NAN_DEL_FUNC					= NAN_API_BASE + 2,
	WHC_API_CFG80211_NAN_CFGVENDOR_EVENT			= NAN_API_BASE + 3,
	WHC_API_CFG80211_NAN_CFGVENDOR_CMD_REPLY		= NAN_API_BASE + 4,
	WHC_API_NAN_NDP_STATUS							= NAN_API_BASE + 5,

	/* 0x5001~0x6000 reserved for p2p API */

	/* 0x8001~0x9000 reserved for wifi tunnel API */
	WHC_API_WTN_SOCKET_INIT						= WTN_API_BASE + 1,
	WHC_API_WTN_SOCKET_SEND						= WTN_API_BASE + 2,
	WHC_API_WTN_RNAT_AP_INIT						= WTN_API_BASE + 3,
	WHC_API_WTN_OTA_CALLBACK					= WTN_API_BASE + 4,
	WHC_API_WTN_RNAT_ADV_CALLBACK				= WTN_API_BASE + 5,
	WHC_API_WTN_RNAT_JOIN_GROUP				= WTN_API_BASE + 6,
};

enum WHC_WIFI_H2C_API_ID {
	/* 0x0001~0x1000 reserved for basic API */
	WHC_API_WIFI_CONNECT						= BASIC_API_BASE + 1,
	WHC_API_WIFI_DISCONNECT					= BASIC_API_BASE + 2,
	WHC_API_WIFI_IS_CONNECTED_TO_AP			= BASIC_API_BASE + 3,
	WHC_API_WIFI_IS_RUNNING					= BASIC_API_BASE + 4,
	WHC_API_WIFI_SET_CHANNEL					= BASIC_API_BASE + 5,
	WHC_API_WIFI_GET_CHANNEL					= BASIC_API_BASE + 6,
	WHC_API_WIFI_SET_USR_CFG					= BASIC_API_BASE + 7,
	WHC_API_WIFI_SET_HOST_RTOS					= BASIC_API_BASE + 8,

	WHC_API_WIFI_ON							= BASIC_API_BASE + 9,
	WHC_API_WIFI_INIT_AP						= BASIC_API_BASE + 10,
	WHC_API_WIFI_DEINIT_AP						= BASIC_API_BASE + 11,
	WHC_API_WIFI_START_AP 						= BASIC_API_BASE + 12,
	WHC_API_WIFI_STOP_AP						= BASIC_API_BASE + 13,
	WHC_API_WIFI_SCAN_NETWROKS					= BASIC_API_BASE + 14,
	WHC_API_WIFI_GET_SCANNED_AP_INFO			= BASIC_API_BASE + 15,
	WHC_API_WIFI_SCAN_ABORT					= BASIC_API_BASE + 16,

	WHC_API_WIFI_SME_AUTH							= BASIC_API_BASE + 17,
	WHC_API_WIFI_SME_SET_ASSOCREQ_IE				= BASIC_API_BASE + 18,

	WHC_API_WIFI_WHCH_STATES_SYNC					= BASIC_API_BASE + 19,
	WHC_API_WIFI_HOST_READY							= BASIC_API_BASE + 20,

	/* 0x1001~0x2000 reserved for ext API */
	WHC_API_WIFI_SET_MAC_ADDR					= EXT_API_BASE + 1,
	WHC_API_WIFI_GET_MAC_ADDR					= EXT_API_BASE + 2,
	WHC_API_WIFI_DRIVE_IS_MP					= EXT_API_BASE + 3,
	WHC_API_WIFI_AP_GET_CONNECTED_CLIENTS	= EXT_API_BASE + 4,
	WHC_API_WIFI_GET_SETTING					= EXT_API_BASE + 5,
	WHC_API_WIFI_SET_IPS_EN					= EXT_API_BASE + 6,
	WHC_API_WIFI_SET_LPS_EN					= EXT_API_BASE + 7,
	WHC_API_WIFI_SET_LPS_LISTEN_INTERVAL		= EXT_API_BASE + 8,
	WHC_API_WIFI_SET_MFP_SUPPORT				= EXT_API_BASE + 9,
	WHC_API_WIFI_SET_GROUP_ID					= EXT_API_BASE + 10,
	WHC_API_WIFI_SET_PMK_CACHE_EN				= EXT_API_BASE + 11,
	WHC_API_WIFI_SAE_STATUS					= EXT_API_BASE + 12,
	WHC_API_WIFI_FT_STATUS						= EXT_API_BASE + 13,
	WHC_API_WIFI_GET_TRAFFIC_STATS				= EXT_API_BASE + 14,
	WHC_API_WIFI_GET_PHY_STATS				= EXT_API_BASE + 15,
	WHC_API_WIFI_SET_WIRELESS_MODE				= EXT_API_BASE + 16,
	WHC_API_WIFI_SET_WPS_PHASE					= EXT_API_BASE + 17,
	WHC_API_WIFI_SET_GEN_IE					= EXT_API_BASE + 18,
	WHC_API_WIFI_SET_EAP_PHASE					= EXT_API_BASE + 19,
	WHC_API_WIFI_GET_EAP_PHASE					= EXT_API_BASE + 20,
	WHC_API_WIFI_SET_EAP_METHOD				= EXT_API_BASE + 21,
	WHC_API_WIFI_SEND_EAPOL					= EXT_API_BASE + 22,
	WHC_API_WIFI_START_JOIN_CMD					= BASIC_API_BASE + 23,

	WHC_API_WIFI_CUS_IE						= EXT_API_BASE + 25,
	WHC_API_WIFI_SEND_MGNT						= EXT_API_BASE + 27,
	WHC_API_WIFI_SET_TXRATE_BY_TOS				= EXT_API_BASE + 28,
	WHC_API_WIFI_SET_EDCA_PARAM				= EXT_API_BASE + 29,
	WHC_API_WIFI_SET_TX_CCA_EN				= EXT_API_BASE + 30,
	WHC_API_WIFI_SET_CTS2SEFL_DUR_AND_SEND		= EXT_API_BASE + 31,
	WHC_API_WIFI_GET_ANTENNA_INFO				= EXT_API_BASE + 32,
	WHC_API_WIFI_GET_BAND_TYPE					= EXT_API_BASE + 33,
	WHC_API_WIFI_AP_DEL_CLIENT						= EXT_API_BASE + 34,
	WHC_API_WIFI_AP_CH_SWITCH					= EXT_API_BASE + 35,
	WHC_API_WIFI_CONFIG_CSI					= EXT_API_BASE + 36,
	WHC_API_WIFI_CONFIG_RADAR					= EXT_API_BASE + 37,
	WHC_API_WIFI_GET_CCMP_KEY					= EXT_API_BASE + 38,
	WHC_API_WIFI_SET_TX_POWER					= EXT_API_BASE + 39,
	WHC_API_WIFI_GET_TX_POWER					= EXT_API_BASE + 40,
	WHC_API_WIFI_SET_CONN_STEP_TRY_LIMIT		= EXT_API_BASE + 41,
	WHC_API_WIFI_AP_TOGGLE_VISIBLE				= EXT_API_BASE + 42,
	WHC_API_WIFI_WAKE_PLL_RDY_IN_PS				= EXT_API_BASE + 43,
	WHC_API_WIFI_GET_CHANNEL_LIST				= EXT_API_BASE + 44,
	WHC_API_WIFI_SET_BROADCAST_WHITE_LIST		= EXT_API_BASE + 45,
	WHC_API_WIFI_PS_EN_BY_BT_ON					= EXT_API_BASE + 46,
	WHC_API_WIFI_SET_WOWLAN_RX_BROADCAST        = EXT_API_BASE + 47,
	WHC_API_WIFI_SET_LPS_BCN_WINDOW_MANUAL_CONFIG	= EXT_API_BASE + 48,
	WHC_API_WIFI_SET_ANTENNA_INFO				= EXT_API_BASE + 49,
	WHC_API_WIFI_SET_WOWLAN_IPV6_WAKE               = EXT_API_BASE + 50,
	WHC_API_WIFI_EXTERNAL_AUTH_START			= EXT_API_BASE + 51,

	/* 0x2001~0x3000 reserved for inter API */
	WHC_API_WIFI_SET_WPA_MODE					= INTER_API_BASE + 2,
	WHC_API_WIFI_SET_PMF_MODE					= INTER_API_BASE + 3,
	WHC_API_WIFI_ADD_KEY						= INTER_API_BASE + 7,
	WHC_API_WPA_4WAY_REPORT					= INTER_API_BASE + 9,
	WHC_API_WPA_PMKSA_OPS						= INTER_API_BASE + 10,
	WHC_API_WIFI_SET_OWE_PARAM					= INTER_API_BASE + 11,
	WHC_API_WIFI_PROMISC_INIT					= INTER_API_BASE + 12,
	WHC_API_WIFI_DHCP_SUCCESS_IND					= INTER_API_BASE + 13,
	WHC_API_WIFI_RADAR_SEND_DATA					= INTER_API_BASE + 14,
	WHC_API_WIFI_DEV_DHCP                         = INTER_API_BASE + 15,

	/* 0x3001~0x4000 reserved for misc API */
	WHC_API_WIFI_IP_UPDATE						= MISC_API_BASE + 1,
	WHC_API_WIFI_IWPRIV_INFO					= MISC_API_BASE + 2,
	WHC_API_WIFI_MP_CMD						= MISC_API_BASE + 3,
	WHC_API_WIFI_GET_WIRELESS_MODE				= MISC_API_BASE + 4,
	WHC_API_WIFI_MSG_TO						= MISC_API_BASE + 5,
	WHC_API_WIFI_SPEAKER						= MISC_API_BASE + 6,
	WHC_API_WIFI_SET_CHPLAN					= MISC_API_BASE + 7,
	WHC_API_WIFI_SET_EDCCA_PARAM				= MISC_API_BASE + 8,
	WHC_API_WIFI_GET_EDCCA_MODE				= MISC_API_BASE + 9,
	WHC_API_WIFI_SET_REGD				= MISC_API_BASE + 10,
	WHC_API_WIFI_GET_COUNTRY_CODE				= MISC_API_BASE + 11,
	WHC_API_WIFI_SET_TX_ADVANCED_CFG			= MISC_API_BASE + 12,
	WHC_API_WIFI_TSF_SYNC_TO_TARGET				= MISC_API_BASE + 13,
	WHC_API_WIFI_SET_P1_TO_P0_TSF_OFFSET			= MISC_API_BASE + 14,
	WHC_API_WIFI_GET_DFS_MASTER					= MISC_API_BASE + 15,
	WHC_API_WIFI_GET_EFUSE_REGD					= MISC_API_BASE + 16,

	/* 0x4001~0x5000 reserved for nan API */
	WHC_API_NAN_INIT							= NAN_API_BASE + 1,
	WHC_API_NAN_DEINIT							= NAN_API_BASE + 2,
	WHC_API_NAN_START							= NAN_API_BASE + 3,
	WHC_API_NAN_STOP							= NAN_API_BASE + 4,
	WHC_API_NAN_ADD_FUNC						= NAN_API_BASE + 5,
	WHC_API_NAN_DEL_FUNC						= NAN_API_BASE + 6,
	WHC_API_NAN_CFGVENFOR						= NAN_API_BASE + 7,

	/* 0x5001~0x6000 reserved for p2p API */
	WHC_API_P2P_ROLE							= P2P_API_BASE + 1,
	WHC_API_P2P_REMAIN_ON_CH					= P2P_API_BASE + 2,

	/* 0x6001~0x7000 reserved for proxy API */
	WHC_API_WAR_OFFLOAD_CTRL					= PROXY_API_BASE + 1,
	WHC_API_WAR_SET_MDNS_PARA					= PROXY_API_BASE + 2,

	/* 0x8001~0x9000 reserved for wifi tunnel API */
	WHC_API_WTN_OTA_CALLBACK_REGISTER			= WTN_API_BASE + 2,
	WHC_API_WTN_GET_NODE_INFO					= WTN_API_BASE + 3,
	WHC_API_WTN_GET_CHILD_NUM					= WTN_API_BASE + 4,
	WHC_API_WTN_GET_CHILD_MAC_LIST				= WTN_API_BASE + 5,
	WHC_API_WTN_CHECK_OTA_VER					= WTN_API_BASE + 6,
	WHC_API_WTN_UPDATE_OTA_VER					= WTN_API_BASE + 7,
	WHC_API_WTN_FIX_FATHER						= WTN_API_BASE + 8,
	WHC_API_WTN_RNAT_GET_NEIGHBOR_INFO			= WTN_API_BASE + 9,
	WHC_API_WTN_RNAT_SET_GW						= WTN_API_BASE + 10,
	WHC_API_WTN_RNAT_SET_CLIENT_IP				= WTN_API_BASE + 11,
	WHC_API_WTN_RNAT_ADV_CB_REGISTER			= WTN_API_BASE + 12,

	/* 0x9001~0x9FFF reserved for xmesh API */
	WHC_API_XMESH_INIT							= XMESH_API_BASE + 1,
	WHC_API_XMESH_GET_RSSI_INFO_LIST			= XMESH_API_BASE + 2,
	WHC_API_XMESH_GET_TRX_STATISTIC				= XMESH_API_BASE + 3,
	WHC_API_XMESH_CLEAR_TRX_STATISTIC			= XMESH_API_BASE + 4,
	WHC_API_XMESH_STOP							= XMESH_API_BASE + 5,

};

enum WHC_LWIP_INFO_TYPE {
	WHC_WLAN_GET_IP = 0,
	WHC_WLAN_GET_GW = 1,
	WHC_WLAN_GET_GWMSK = 2,
	WHC_WLAN_GET_HW_ADDR = 3,
	WHC_WLAN_IS_VALID_IP = 4,
	WHC_WLAN_GET_IPV6_ENABLED = 5
};

enum WHC_WIFI_CTRL_TYPE {
	WHC_WIFI_EVT_XIMT_PKTS = 0xa5a5a500,
	WHC_WIFI_EVT_RECV_PKTS,
	WHC_WIFI_EVT_API_CALL,
	WHC_WIFI_EVT_API_RETURN,
	WHC_WIFI_EVT_CMD,
	WHC_WIFI_EVT_MAX,

	/* ETH event segment (0xa5a5a520~0xa5a5a52f), between WiFi and BT, no overlap.
	 * Must stay below WHC_BT_ID_BASE: some transports classify any event >= it as BT */
	WHC_ETH_ID_BASE = 0xa5a5a520,
	WHC_ETH_EVT_XMIT = WHC_ETH_ID_BASE,	/* host->dev: ethernet frame TX */
	WHC_ETH_EVT_RECV,			/* dev->host: ethernet frame RX */
	WHC_ETH_EVT_CTRL,			/* host->dev: control command */
	WHC_ETH_EVT_STATUS,			/* dev->host: status notify */
	WHC_ETH_EVT_MAX,

	WHC_BT_EVT_BASE = WHC_BT_ID_BASE,
	WHC_BT_EVT_MAX = WHC_BT_ID_BASE + 0x20
};

/* ETH data-path message header (shared by host and dev; layout differs from whc_msg_info) */
struct whc_eth_msg_info {
	uint32_t	event;		/* WHC_ETH_EVT_XMIT / WHC_ETH_EVT_RECV */
	uint32_t	data_len;	/* ethernet payload length in bytes */
	uint32_t	pad_len;	/* 4-byte alignment padding between header and payload */
};

enum WHC_ETH_CTRL_CMD {			/* host->dev control subtype */
	WHC_ETH_CTRL_INIT = 0,		/* init EMAC, reply carries MAC + link */
	WHC_ETH_CTRL_STOP = 1,		/* stop EMAC */
};

enum WHC_ETH_STATUS_TYPE {		/* dev->host status subtype */
	WHC_ETH_STATUS_INIT_DONE = 0,	/* reply to CTRL_INIT, carries MAC + link */
	WHC_ETH_STATUS_LINK_CHG = 1,	/* async link up/down notify */
};

struct whc_eth_ctrl_msg {
	uint32_t	event;		/* WHC_ETH_EVT_CTRL */
	uint8_t		cmd;		/* WHC_ETH_CTRL_* */
	uint8_t		rsvd[3];
};

struct whc_eth_status_msg {
	uint32_t	event;		/* WHC_ETH_EVT_STATUS */
	uint8_t		type;		/* WHC_ETH_STATUS_* */
	uint8_t		link_up;	/* 1=up 0=down */
	uint8_t		speed;		/* 0=10M 1=100M */
	uint8_t		duplex;		/* 0=half 1=full */
	uint8_t		mac[6];		/* valid on INIT_DONE */
	uint8_t		rsvd[2];
};

enum WHC_PROTO_OFFLOAD_CTRL {
	WAR_ARP_RSP_EN =			0x0000001,
	WAR_ICMPV6_NS_RSP_EN =		0x00000002,
	WAR_ICMPV4_ECHO_RSP_EN =	0x00000004,
	WAR_ICMPV6_ECHO_RSP_EN =	0x00000008,
	WAR_NETBIOS_RSP_EN =		0x00000010,
	WAR_LLMNR_V4_RSP_EN =		0x00000020,
	WAR_LLMNR_V6_RSP_EN =		0x00000040,
	WAR_SNMP_V4_RSP_EN =		0x00000080,
	WAR_SNMP_V6_RSP_EN =		0x00000100,
	WAR_SNMP_V4_WAKEUP_EN =		0x00000200,
	WAR_SNMP_V6_WAKEUP_EN =		0x00000400,
	WAR_SSDP_V4_WAKEUP_EN =		0x00000800,
	WAR_SSDP_V6_WAKEUP_EN =		0x00001000,
	WAR_WSD_V4_WAKEUP_EN =		0x00002000,
	WAR_WSD_V6_WAKEUP_EN =		0x00004000,
	WAR_SLP_V4_WAKEUP_EN =		0x00008000,
	WAR_SLP_V6_WAKEUP_EN =		0x00010000,
	WAR_MDNS_V4_RSP_EN =		0x00020000,
	WAR_MDNS_V6_RSP_EN =		0x00040000,
	WAR_DESIGNATED_MAC_EN =		0x00080000,
	WAR_LLTD_WAKEUP_EN =		0x00100000,
	WAR_ARP_WAKEUP_EN =			0x00200000,
	WAR_MAGIC_WAKEUP_EN =		0x00400000,
	WAR_MDNS_V4_WAKEUP_EN =		0x000800000,
	WAR_MDNS_V6_WAKEUP_EN =		0x001000000
};

enum WHC_TICKPS_CMD_SUBTYPE {
	WHC_CMD_TICKPS_R = 0,
	WHC_CMD_TICKPS_A = 1,
	WHC_CMD_TICKPS_TYPE_CG = 2,
	WHC_CMD_TICKPS_TYPE_PG = 3,
};

struct whc_msg_info {
	uint32_t	event;
	uint8_t		wlan_idx: 2;
	uint8_t		rsvd1 : 6;
	uint8_t		agg_num;
	uint16_t	agg_stride;	/* WHCH_RXAGG: fixed byte stride between aggregated RX units (0 when unused) */
	uint32_t	data_len;
	uint32_t	pad_len;
};

struct whc_api_info {
	uint32_t	event;
	uint32_t	api_id;
	uint32_t	data_len;
	uint32_t	rsvd;	/* API payload has no pad; kept at @12 to match whc_msg_info */
};

/* the header for customer to send or receive the data between host and device. */
struct whc_cust_hdr {
	uint32_t	event;
	uint32_t	len;
};

struct whc_cmd_path_hdr {
	uint32_t	event;
	uint32_t	len;
};

/*
 * Common view over every device->host header, used by the host SDIO RX
 * de-aggregation splitter to walk concatenated units: each unit's on-wire
 * length is derived from its header (event + the per-family length fields).
 *
 * The splitter sizes each segment by header type: whc_msg_info uses
 * data_len@8 + pad_len@12; whc_api_info uses data_len@8 only (@12 is an unused
 * placeholder, its payload has no pad); whc_cmd_path_hdr / whc_cust_hdr use
 * len@4. BT INIC is reserved: its header is not yet laid out for the splitter,
 * so BT segments are not de-aggregated for now.
 */
union whc_hdr {
	struct whc_msg_info		msg;	/* RECV_PKTS / FLOWCTRL */
	struct whc_api_info		api;	/* API_CALL / API_RETURN */
	struct whc_cmd_path_hdr	cmd;	/* CMD */
	struct whc_cust_hdr		cust;	/* custom path */
	/* TODO(bt): add BT INIC header once its len/pad_len are aligned to @8/@12 */
};

struct whc_proto_offload_param {
	uint8_t		offload_en;
	uint32_t	offload_ctrl;
};

struct whc_ps_cmd {
	uint8_t		type;	/* refer to WHC_TICKPS_CMD_SUBTYPE */
	uint8_t		rsvd[3];
};

/* WHC_API_WIFI_GET_EFUSE_REGD result, read from OTP */
struct whc_efuse_regd {
	uint8_t		country_code[2];	/* 0xff 0xff: not programmed */
	uint8_t		channel_plan;
	uint8_t		rsvd;
};

/* WHC_API_WIFI_SET_REGD payload: regd looked up by host, sent before WIFI_ON */
struct whc_regd_info {
	uint8_t		country_code[2];	/* 0xff 0xff: by channel plan */
	uint8_t		channel_plan;
	uint8_t		pwr_lmt;
	uint8_t		index_5g;			/* RTW_ChannelPlanMap[].Index5G, for dfsflag lookup on device */
	uint8_t		by_chplan;			/* 1: device does wifi_hal_pwr_lmt_regu_remapping */
	uint8_t		rsvd[2];
	uint16_t	chan_bitmap[4];		/* 2G / 5G_LOW / 5G_MID / 5G_HIGH */
	uint16_t	passive_bitmap[4];
};

#define WAR_MDNS_EN	(WAR_MDNS_V4_RSP_EN |WAR_MDNS_V6_RSP_EN | WAR_MDNS_V4_WAKEUP_EN | WAR_MDNS_V6_WAKEUP_EN)

/*-------------------------------------------------------------------------------
	for cmd path demo defs
--------------------------------------------------------------------------------*/
/* type */
#define WHC_WIFI_TEST						0xffa5a5a5
#define WHC_ATCMD_TEST						0xeea5a5a5
#define WHC_RMESH_TEST						0xdda5a5a5
#define WHC_LOG_EVENT						0xcca5a5a5

/* subtype */
#define WHC_WIFI_TEST_GET_MAC_ADDR			0x1
#define WHC_WIFI_TEST_GET_IP				0x2
#define WHC_WIFI_TEST_SET_READY				0x3
#define WHC_WIFI_TEST_SET_UNREADY			0x4
#define WHC_WIFI_TEST_SET_TICKPS_CMD		0x5
#define WHC_WIFI_TEST_CONNECT				0x6
#define WHC_WIFI_TEST_SCAN					0x7
#define WHC_WIFI_TEST_DHCP					0x8
#define WHC_WIFI_TEST_WIFION				0x9
#define WHC_WIFI_TEST_SCAN_RESULT			0xA
#define WHC_WIFI_TEST_MP					0xB
#define WHC_WIFI_TEST_DBG					0xC
#define WHC_WIFI_TEST_OTA					0x10
/* used in fullhan now */
#define WHC_WIFI_TEST_SOFTAP				0x11
#define WHC_WIFI_TEST_CONN_STATUS			0x12
#define WHC_WIFI_TEST_DISCONN				0x13
#define WHC_WIFI_TEST_WIFIOFF				0x14

#define WHC_WIFI_TEST_LOG_ENABLE			0x15
#define WHC_WIFI_TEST_LOG_DISABLE			0x16
#define WHC_WIFI_TEST_CLEAR_OTA				0x17

/* host→device: transparent shell command string (NUL-terminated) */
#define WHC_WIFI_TEST_SHELL_CMD				0x18
/* device→host: AT command response text from at_printf() */
#define WHC_WIFI_TEST_AT_RESP				0x19
#define WHC_WIFI_TEST_NETWORK_INFO_UPDATE	0x1A
/* device→host: ACK for LOG_ENABLE/DISABLE; payload = WHC_WIFI_TEST(4B) | LOG_ACK(1B) | op(1B) */
#define WHC_WIFI_TEST_LOG_ACK				0x1B

/* for rtos host only */
#define WHC_WIFI_TEST_SET_HOST_RTOS			0xFF

#define WHC_RMESH_TEST_SOCK_INIT			0x1
#define WHC_RMESH_TEST_SOCK_SEND			0x2

/*-------------------------------------------------------------------------------
	for wpa_cli defs
--------------------------------------------------------------------------------*/
// For Utility
#define WHC_WPA_OPS_UTIL			0xffa5a5a5
#define WHC_WPA_OPS_UTIL_GET_MAC_ADDR		0x1
#define WHC_WPA_OPS_UTIL_SET_NETWORK		0x2
#define WHC_WPA_OPS_UTIL_LIST_NETWORK		0x3
#define WHC_WPA_OPS_UTIL_SELECT_NETWORK		0x4
#define WHC_WPA_OPS_UTIL_GET_STATUS		0x5
#define WHC_WPA_OPS_UTIL_OFLD_RESULT		0x6
#define WHC_WPA_OPS_UTIL_SCAN_RAW_DATA		0x7
#define WHC_WPA_OPS_UTIL_SET_MAC_ADDR		0x8
#define WHC_WPA_OPS_UTIL_GET_PHY_STATS		0x9
#define WHC_WPA_OPS_UTIL_GET_TRAFFIC_STATS	0xa

// For Custom API
#define WHC_WPA_OPS_CUSTOM_API			0xff112255
#define WHC_WPA_OPS_CUSTOM_API_SCAN		0x1
#define WHC_WPA_OPS_CUSTOM_API_INIT_WPAS_STD	0x2
#define WHC_WPA_OPS_CUSTOM_API_WIFION		0x3

// For CB
#define WHC_WPA_OPS_SOC_CB			0xff112233
#define WHC_WPA_OPS_SOC_CB_SCAN_RESULT		0x1

// For Event
#define WHC_WPA_OPS_EVENT			0xff000000
#define WHC_WPA_OPS_EVENT_SCANING		0x1
#define WHC_WPA_OPS_EVENT_SCAN_COMPLETE		0x2
#define WHC_WPA_OPS_EVENT_JOIN_STATUS		0x3

// For WPAS_STD (wpa_supplicant standard events)
#define WHC_WPA_STD_EVENT			0xffaabbcc
#define WHC_WPA_STD_EVENT_SCAN_RESULTS		0x01
#define WHC_WPA_STD_EVENT_WIFI_DRV		0x02
#define WHC_WPA_STD_EVENT_WPAS_STATE		0x03
#define WHC_WPA_STD_EVENT_WPAS_HEARTBEAT	0x04
#define WHC_WPA_STD_EVENT_EAP			0x05
#define WHC_WPA_STD_EVENT_WPS			0x06

// For WHCH TXAGG
#define WHCH_TXAGG_NUM			4
#define WHCH_TXAGG_UNIT_ALIGN	8
#define WHCH_TXAGG_ALIGN(x)		(((x) + (WHCH_TXAGG_UNIT_ALIGN - 1)) & ~(WHCH_TXAGG_UNIT_ALIGN - 1))

// For WHCH RXAGG
#define WHCH_RXAGG_NUM			4

#endif
