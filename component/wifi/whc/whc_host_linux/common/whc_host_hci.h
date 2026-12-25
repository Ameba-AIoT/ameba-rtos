#ifndef __WHC_LINUX_BASE_TYPE__
#define __WHC_LINUX_BASE_TYPE__

#ifdef CONFIG_NAN
#define WHC_MAX_NET_PORT_NUM		(3)
#else
#define WHC_MAX_NET_PORT_NUM		(2)
#endif
#define WHC_STA_PORT			(0)
#define WHC_AP_PORT			(1)

#define WHC_MSG_QUEUE_DEPTH		(50)
#define WHC_MSG_QUEUE_WARNING_DEPTH	(4)

#define RTW_IP_ADDR_LEN 4
#define RTW_IPv6_ADDR_LEN 16

/* Layer 2 structs. */

/* Layer 1 structs. */
struct event_priv_t {
	struct work_struct			api_work; /* event_priv task to haddle event_priv msg */
	struct mutex				send_mutex; /* mutex to protect send host event_priv message */

	struct sk_buff_head			rx_api_queue; /* API_CALL msgs waiting for api_work */
	struct sk_buff				*rx_api_ret_msg;

	struct completion			api_ret_sema; /* sema to wait for API calling done */

	spinlock_t				api_ret_lock; /* pairs b_waiting_for_ret with rx_api_ret_msg */

	u8					b_waiting_for_ret: 1;
};

struct recv_priv_t {
	struct task_struct			*rx_thread;
	struct semaphore			rx_sema;
	u8					initialized: 1;
};

struct xmit_priv_t {
	struct list_head		queue_head; /* msg queue */
	spinlock_t				lock; /* queue lock */

	atomic_t				msg_num;

	struct task_struct 		*tx_thread;
	struct semaphore 		tx_sema;

	u8 				initialized: 1;
	u8				flowctrl_en: 1;
};

/* Scan and Join related parameters. */
struct mlme_priv_t {
	/* scan parameters. */
	struct cfg80211_scan_request	*pscan_req_global;

	/* join parameters. */
	struct internal_block_param	*join_block_param;
	struct internal_block_param	*scan_block_param;
	struct completion	scan_abort_done_sema;
	unsigned int		rtw_join_status;
	u8				assoc_req_ie[ASSOC_IE_MAX_LEN];
	u8				assoc_rsp_ie[ASSOC_IE_MAX_LEN];
	size_t				assoc_req_ie_len;
	size_t				assoc_rsp_ie_len;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 17, 0)
	struct cfg80211_external_auth_params auth_ext_para;
#endif

	/* disconnect parameters */
	struct completion	disconnect_done_sema;
	u8					b_in_scan_abort;
	u8					b_in_scan: 1;
	u8					b_in_disconnect: 1;
};

#ifdef CONFIG_SUPPLICANT_SME
struct sme_priv_t {
	enum nl80211_auth_type	auth_type;
	u8						wep_key[13];
	u8 						wep_key_len, wep_key_idx;

	struct cfg80211_bss 	*cfg80211_assoc_bss;

	u8						*deauth_ies;
	u32						deauth_ie_len;
	bool					deauth_from_wpas;
};
#endif

#ifdef CONFIG_P2P
struct p2p_priv_t {
	struct wireless_dev 	*pd_pwdev; /*wdev of P2P Device intf*/
	u8						pd_wlan_idx;
	enum rtw_p2p_role			p2p_role;
	u16 					mgmt_register[3]; /* 0 for P2P_DEV, 1 for P2P_GO, 2 for P2P_GC */
	u8						beacon_p2p_ie_idx;
	u8						beacon_wps_ie_idx;
	u8						roch_onging;
	unsigned int			roch_duration;
	u64						roch_cookie;
	struct ieee80211_channel roch;
};

struct netdev_work {
	struct work_struct work;
	int op;  // 0: NETDEV_REGISTER, 1: NETDEV_UNREGISTER
};
#endif

struct hci_ops_t {
	void (*send_data)(u8 *buf, u32 len, struct sk_buff *pskb);
	void (*recv_data_process)(void *intf_priv);
};

struct whc_device {
	/* device register to upper layer. */
	struct device				*pwhc_dev;
	struct wiphy				*pwiphy_global;
	struct net_device			*pndev[WHC_MAX_NET_PORT_NUM];
	struct wireless_dev		*pwdev_global[WHC_MAX_NET_PORT_NUM];

	/* ops for upper layer. */
	struct cfg80211_ops		rtw_cfg80211_ops;
	struct ethtool_ops			rtw_ethtool_ops;

	/* Interface related parameters. */
	void					*intf_priv;
	struct hci_ops_t		*intf_ops;

	struct event_priv_t			event_priv;
	struct recv_priv_t			recv_priv;
	struct xmit_priv_t			xmit_priv;

	/* whc status management. */
	struct mlme_priv_t			mlme_priv;
	struct net_device_stats	stats[WHC_MAX_NET_PORT_NUM];
	u8						ip_addr[RTW_IP_ADDR_LEN];
	u8						ipv6_addr[RTW_IPv6_ADDR_LEN];
	u8						wowlan_state; /* 0: resume, 1: suspend */
	u8						is_need_4way[WHC_MAX_NET_PORT_NUM]; /* 0: no need, 1: need */
	u8						is_4way_ongoing[WHC_MAX_NET_PORT_NUM]; /* 0: 4-way is not ongoing, 1: 4-way is going */
	u8 						bssid[ETH_ALEN];
	bool b_in_roaming;

	/* wifi user config */
	struct  wifi_user_conf	wifi_user_config;

#ifdef CONFIG_P2P
	struct p2p_priv_t		p2p_global;
#endif

#ifdef CONFIG_SUPPLICANT_SME
	struct sme_priv_t		sme_priv;
#endif
	u8 host_init_done: 1;
};

extern struct whc_device global_idev;

#define MAX_NUM_WLAN_PORT		(2)

#endif /* __INIC_LINUX_BASE_TYPE__ */
