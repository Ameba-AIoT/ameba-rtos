// SPDX-License-Identifier: GPL-2.0-only
/*
* Realtek wireless local area network IC driver.
*   This is an interface between cfg80211 and firmware in other core. The
*   commnunication between driver and firmware is IPC（Inter Process
*   Communication）bus.
*
* Copyright (C) 2023, Realtek Corporation. All rights reserved.
*/

#include <whc_host_linux.h>

static struct wireless_dev *whc_host_add_virtual_intf(struct wiphy *wiphy, const char *name,
		unsigned char name_assign_type,
		enum nl80211_iftype type,
#if LINUX_VERSION_CODE < KERNEL_VERSION(4, 12, 0)
		u32 *flags,
#endif
		struct vif_params *params)
{
	int ret = 0;
	struct wireless_dev *wdev = NULL;

	dev_info(global_idev.pwhc_dev, "%s: name:%s, type:%d.", __func__, name, type);

	switch (type) {
#ifdef CONFIG_NAN
	case NL80211_IFTYPE_NAN:
		ret = rtw_nan_iface_alloc(wiphy, name, &wdev, params);
		break;
#endif
#ifdef CONFIG_P2P
	case NL80211_IFTYPE_P2P_CLIENT:
	case NL80211_IFTYPE_P2P_GO:
	case NL80211_IFTYPE_P2P_DEVICE:
		ret = whc_host_p2p_iface_alloc(wiphy, name, &wdev, type);

		break;
#endif

	default:
		ret = -ENODEV;
		dev_err(global_idev.pwhc_dev, "%s: Unsupported interface type.", __func__);
		break;
	}

	dev_info(global_idev.pwhc_dev, "%s: wdev:%p, ret:%d.", __func__, wdev, ret);

#if defined(CONFIG_NAN) || defined(CONFIG_P2P)
	return wdev ? wdev : ERR_PTR(ret);
#else
	return ERR_PTR(ret);
#endif
}

static int whc_host_del_virtual_intf(struct wiphy *wiphy, struct wireless_dev *wdev)
{
	int ret = 0;

#if defined (CONFIG_NAN)
	if (wdev->iftype == NL80211_IFTYPE_NAN) {
		dev_info(global_idev.pwhc_dev, "%s: free nan\n", __func__);
		if (wdev == global_idev.pwdev_global[2]) {
			rtw_nan_iface_free(wiphy);
		} else {
			dev_err(global_idev.pwhc_dev, "%s: unknown NAN wdev:%p.", __func__, wdev);
		}
	} else
#endif
#ifdef CONFIG_P2P
		if (wdev->iftype == NL80211_IFTYPE_P2P_DEVICE || wdev->iftype == NL80211_IFTYPE_P2P_CLIENT || wdev->iftype == NL80211_IFTYPE_P2P_GO) {
			whc_host_p2p_iface_free(wiphy, wdev);
		} else
#endif

		{
			ret = -EINVAL;
			goto exit;
		}

exit:
	return ret;
}

#if defined(CONFIG_RTW_MACADDR_ACL) && (CONFIG_RTW_MACADDR_ACL == 1)
static int whc_host_set_mac_acl(struct wiphy *wiphy, struct net_device *ndev, const struct cfg80211_acl_data *params)
{
	return 0;
}
#endif /* CONFIG_RTW_MACADDR_ACL && (LINUX_VERSION_CODE >= KERNEL_VERSION(3, 9, 0)) */

static int whc_host_add_station(struct wiphy *wiphy, struct net_device *ndev, const u8 *mac, struct station_parameters *params)
{
	return 0;
}

static int whc_host_del_station(struct wiphy *wiphy, struct net_device *ndev, struct station_del_parameters *params)
{
	int ret = 0;
	u8 wlan_idx = rtw_netdev_idx(ndev);
	u8 *mac_vir = NULL;
	dma_addr_t mac_phy;
	struct rtw_wpa_4way_status	rpt_4way = {0};

	if (!params->mac) {
		/*null means delete all sta, not implement right now*/
		return ret;
	}

#ifdef CONFIG_SUPPLICANT_SME
	dev_dbg(global_idev.pwhc_dev, "%s(): not to del sta when AP SME is offloaded\n", __func__);
	return 0;
#endif

	dev_dbg(global_idev.pwhc_dev, "[whc]:%s %x:%x:%x:%x:%x:%x", __func__,
			params->mac[0], params->mac[1], params->mac[2], params->mac[3], params->mac[4], params->mac[5]);
	mac_vir = rtw_malloc(6, &mac_phy);
	if (!mac_vir) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}
	memcpy(mac_vir, params->mac, 6);

	dev_dbg(global_idev.pwhc_dev, "[whc]: wlan_idx = %d, is_need_4way= %d, is_4way_ongoing =%d", wlan_idx, global_idev.is_need_4way[wlan_idx],
			global_idev.is_4way_ongoing[wlan_idx]);
	//notify NP coex, 4-way handshake end
	if (global_idev.is_need_4way[wlan_idx] && global_idev.is_4way_ongoing[wlan_idx] > 0) {
		global_idev.is_4way_ongoing[wlan_idx] --;
		if (0 == global_idev.is_4way_ongoing[wlan_idx]) {// no client ongoing 4-way process, then notify NP end. otherwise, not notify 4-way end.
			rpt_4way.is_start = false;//
			rpt_4way.is_success = true;//4-way process end
			rpt_4way.wlan_idx = wlan_idx;
			ret = whc_host_wpa_4way_status_indicate(&rpt_4way);
			dev_dbg(global_idev.pwhc_dev, "whc host indicate 4-way end\n");
		}
	}

	ret = whc_host_ap_del_client(wlan_idx, (u8 *) mac_phy);

	if (mac_vir) {
		rtw_mfree(6, mac_vir, mac_phy);
	}
	return ret;
}

static int whc_host_change_station(struct wiphy *wiphy, struct net_device *ndev, const u8 *mac, struct station_parameters *params)
{
	return 0;
}

static int whc_host_dump_station(struct wiphy *wiphy, struct net_device *ndev, int idx, u8 *mac, struct station_info *sinfo)
{
	return -ENOENT;
}

static int whc_host_change_bss(struct wiphy *wiphy, struct net_device *ndev, struct bss_parameters *params)
{
	return 0;
}

static int whc_host_set_txq_params(struct wiphy *wiphy, struct net_device *ndev, struct ieee80211_txq_params *params)
{
	int ret = 0;
	struct rtw_edca_param edca_param = {0};
	u8	shift_count = 0;
	u8 aifsn, aci = 0, ECWMin, ECWMax;
	u16 TXOP;

	switch (params->ac) {
	case NL80211_AC_VO:
		aci = 3;
		break;
	case NL80211_AC_VI:
		aci = 2;
		break;
	case NL80211_AC_BK:
		aci = 1;
		break;
	case NL80211_AC_BE:
		aci = 0;
		break;
	default:
		break;
	}

	while ((params->cwmin + 1) >> shift_count != 1) {
		shift_count++;
		if (shift_count == 15) {
			break;
		}
	}

	ECWMin = shift_count;

	shift_count = 0;
	while ((params->cwmax + 1) >> shift_count != 1) {
		shift_count++;
		if (shift_count == 15) {
			break;
		}
	}

	ECWMax = shift_count;

	TXOP = params->txop;
	aifsn = params->aifs;

	edca_param.aci = aci;
	edca_param.aifsn = aifsn;
	edca_param.cw_max = ECWMax;
	edca_param.cw_min = ECWMin;
	edca_param.txop_limit = TXOP;

	ret = whc_host_set_EDCA_params(&edca_param);

	return ret;
}

#ifdef CONFIG_SUPPLICANT_SME
static int whc_host_probe_client(struct wiphy *wiphy, struct net_device *ndev, const u8 *peer, u64 *cookie)
{
	return 0;
}
#endif // CONFIG_SUPPLICANT_SME

#if (LINUX_VERSION_CODE < KERNEL_VERSION(6, 7, 0))
static int whc_host_change_beacon(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_beacon_data *info)
#else
static int whc_host_change_beacon(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_ap_update *info)
#endif
{
#ifdef CONFIG_P2P
	struct element *target_ptr = NULL;
	struct cfg80211_beacon_data *beacon;

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 7, 0))
	beacon = &info->beacon;
#else
	beacon = info;
#endif

	target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_MICROSOFT, WLAN_OUI_TYPE_MICROSOFT_WPS, beacon->beacon_ies, beacon->beacon_ies_len);
	if (target_ptr) {
		whc_host_update_custom_ie((u8 *)target_ptr, (global_idev.p2p_global.beacon_wps_ie_idx + 1), (RTW_CUS_IE_BEACON | RTW_CUS_IE_PROBERSP));
	}

	target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_WFA, WLAN_OUI_TYPE_WFA_P2P, beacon->beacon_ies, beacon->beacon_ies_len);
	if (target_ptr) {
		whc_host_update_custom_ie((u8 *)target_ptr, (global_idev.p2p_global.beacon_p2p_ie_idx + 1), (RTW_CUS_IE_BEACON | RTW_CUS_IE_PROBERSP));
	}
#endif

	return 0;
}

static struct rtw_event_ch_switch whc_host_ch_switch_info[WHC_MAX_NET_PORT_NUM];	/* latest softap channel from device */
static bool whc_host_ch_switch_stopped;	/* true from whc_host_ch_switch_deinit until next whc_host_ch_switch_init */
static DEFINE_MUTEX(whc_host_ch_switch_mutex);
static void whc_host_ch_switch_hdl(struct rtw_event_ch_switch *ch_info)
{
	struct net_device *ndev = NULL;
	struct wireless_dev *wdev = NULL;
	struct ieee80211_channel *chan;
	struct cfg80211_chan_def chandef = {0};
	u8 wlan_idx, channel, bwmode, ch_offset;
	enum nl80211_channel_type type = NL80211_CHAN_HT20;

	wlan_idx = ch_info->iface;
	channel = ch_info->channel;
	bwmode = ch_info->bwmode;
	ch_offset = ch_info->ch_offset;
	ndev = global_idev.pndev[wlan_idx];
	wdev = ndev ? ndev->ieee80211_ptr : NULL;
	if (!wdev || channel == 0) {
		return;
	}

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s port %d switch to channel %d - bw %d - offset %d\n",
			__func__, ch_info->iface, ch_info->channel, bwmode, ch_offset);

	chan = ieee80211_get_channel(wdev->wiphy, rtw_ch2freq(channel));
	if (!chan) {
		return;
	}

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 7, 0))
	wiphy_lock((wdev)->wiphy);
#else
	mutex_lock(&(wdev)->mtx);
#endif

	switch (wdev->iftype) {
	case NL80211_IFTYPE_AP:
		/* bwmode 1: 40MHz; ch_offset 1: secondary above, 3: secondary below */
		if (bwmode == 1 && (ch_offset == 1 || ch_offset == 3)) {
			type = (ch_offset == 1) ? NL80211_CHAN_HT40PLUS : NL80211_CHAN_HT40MINUS;
		}

		cfg80211_chandef_create(&chandef, chan, type);
		if (!cfg80211_chandef_valid(&chandef)) {
			cfg80211_chandef_create(&chandef, chan, NL80211_CHAN_HT20);
		}

		/* nothing changed */
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 19, 2))
		if (cfg80211_chandef_identical(&chandef, &((wdev)->links[0].ap.chandef))) {
#else
		if (cfg80211_chandef_identical(&chandef, &((wdev)->chandef))) {
#endif
			dev_dbg(global_idev.pwhc_dev, "[whc]: %s cfg80211_chandef_identical return\n", __func__);
			goto out_unlock;
		}
		dev_dbg(global_idev.pwhc_dev, "%s: softap switch to channel %d\n", __func__, channel);
		break;
	/* add NL80211_IFTYPE_STATION here when device reports sta channel (e.g. CSA) */
	default:
		goto out_unlock;
	}

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 9, 0))
	cfg80211_ch_switch_notify(ndev, &chandef, 0);
#elif (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0))
	cfg80211_ch_switch_notify(ndev, &chandef, 0, 0);
#elif (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 19, 2))
	cfg80211_ch_switch_notify(ndev, &chandef, 0);
#else
	cfg80211_ch_switch_notify(ndev, &chandef);
#endif
out_unlock:
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 7, 0))
	wiphy_unlock((wdev)->wiphy);
#else
	mutex_unlock(&(wdev)->mtx);
#endif
}

static void whc_host_ch_switch_work_hdl(struct work_struct *work)
{
	struct rtw_event_ch_switch ch_info[WHC_MAX_NET_PORT_NUM];
	u8 i;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	mutex_lock(&whc_host_ch_switch_mutex);
	memcpy(ch_info, whc_host_ch_switch_info, sizeof(ch_info));
	memset(whc_host_ch_switch_info, 0, sizeof(whc_host_ch_switch_info));
	mutex_unlock(&whc_host_ch_switch_mutex);

	for (i = 0; i < WHC_MAX_NET_PORT_NUM; i++) {
		whc_host_ch_switch_hdl(&ch_info[i]);
	}
}

/* statically initialized, so schedule/cancel are safe regardless of init order */
static DECLARE_WORK(whc_host_ch_switch_work, whc_host_ch_switch_work_hdl);
void whc_host_ch_switch_indicate(struct rtw_event_ch_switch *ch_info)
{
	if (!ch_info || (ch_info->iface != WHC_AP_PORT && ch_info->iface != WHC_STA_PORT)) {
		return;
	}

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s port %d switch to channel %d",
			__func__, ch_info->iface, ch_info->channel);

	mutex_lock(&whc_host_ch_switch_mutex);
	if (!whc_host_ch_switch_stopped) {
		memcpy((u8 *)&whc_host_ch_switch_info[ch_info->iface], (u8 *)ch_info, sizeof(struct rtw_event_ch_switch));
		schedule_work(&whc_host_ch_switch_work);
	}
	mutex_unlock(&whc_host_ch_switch_mutex);
}

/* call on probe, before the event path is up */
void whc_host_ch_switch_init(void)
{
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	mutex_lock(&whc_host_ch_switch_mutex);
	whc_host_ch_switch_stopped = false;
	memset(whc_host_ch_switch_info, 0, sizeof(whc_host_ch_switch_info));
	mutex_unlock(&whc_host_ch_switch_mutex);
}

/* call before netdev is freed */
void whc_host_ch_switch_deinit(void)
{
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	mutex_lock(&whc_host_ch_switch_mutex);
	whc_host_ch_switch_stopped = true;
	mutex_unlock(&whc_host_ch_switch_mutex);

	/* no new schedule after the flag is set, so this cancel cannot be undone */
	cancel_work_sync(&whc_host_ch_switch_work);
}

static int whc_host_channel_switch_ops(struct wiphy *wiphy, struct net_device *dev, struct cfg80211_csa_settings *params)
{
	int ret;
	struct rtw_csa_parm *csa_param_vir;
	dma_addr_t csa_param_phy;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	dev_dbg(global_idev.pwhc_dev, "switch to channel: %d", ieee80211_frequency_to_channel(params->chandef.chan->center_freq));
	dev_dbg(global_idev.pwhc_dev, "switch to freq: %d", params->chandef.chan->center_freq);
	dev_dbg(global_idev.pwhc_dev, "channel switch count: %d", params->count);

	csa_param_vir = rtw_malloc(sizeof(struct rtw_csa_parm), &csa_param_phy);
	if (!csa_param_vir) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}

	csa_param_vir->new_chl = ieee80211_frequency_to_channel(params->chandef.chan->center_freq);
	csa_param_vir->chl_switch_cnt = params->count;
	/* 0: unicast csa action, 1: broadcast csa action, other values: disable transmit csa action */
	csa_param_vir->action_type = 1;
	/* If set broadcast csa, set broadcast CSA counts. */
	csa_param_vir->bc_action_cnt = 5;
	csa_param_vir->callback = NULL;

	ret = whc_host_channel_switch(csa_param_phy);

	if (csa_param_vir) {
		rtw_mfree(sizeof(struct rtw_csa_parm), csa_param_vir, csa_param_phy);
	}

	return ret;
}

void whc_host_sta_assoc_indicate(char *buf, int buf_len)
{
	struct station_info sinfo;
	u8 frame_styp, ie_offset = 0;
	struct rtw_wpa_4way_status	rpt_4way = {0};
	u8 wlan_idx = WHC_AP_PORT;

	memset(&sinfo, 0, sizeof(sinfo));
	frame_styp = le16_to_cpu(((struct rtw_ieee80211_hdr_3addr *)buf)->frame_ctl) & IEEE80211_FCTL_STYPE;
	if (frame_styp == IEEE80211_STYPE_ASSOC_REQ) {
		ie_offset = 4;
	} else { /* RTW_REASSOCREQ */
		ie_offset = 10;
	}
	sinfo.filled = 0;
	sinfo.assoc_req_ies = buf + WLAN_HDR_A3_LEN + 4;
	sinfo.assoc_req_ies_len = buf_len - WLAN_HDR_A3_LEN - 4;
	cfg80211_new_sta(global_idev.pndev[1], get_addr2_ptr(buf), &sinfo, GFP_ATOMIC);

	dev_dbg(global_idev.pwhc_dev, "[whc]: wlan_idx = %d, is_need_4wway= %d, is_4way_ongoing =%d", wlan_idx, global_idev.is_need_4way[wlan_idx],
			global_idev.is_4way_ongoing[wlan_idx]);
	//send message notify NP coex, 4-way handshake start
	if (global_idev.is_need_4way[wlan_idx]) {
		rpt_4way.is_start = true;
		rpt_4way.is_success = false;
		rpt_4way.wlan_idx = wlan_idx;
		whc_host_wpa_4way_status_indicate(&rpt_4way);
		global_idev.is_4way_ongoing[wlan_idx]++;
		dev_dbg(global_idev.pwhc_dev, "whc host indicate 4-way start, ongoing 4way client cnt=%d \n", global_idev.is_4way_ongoing[wlan_idx]);
	}
}

static int whc_host_start_ap_ops(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_ap_settings *settings)
{
	int ret = 0;
	u8 *buf = NULL, *ptr = NULL;
	size_t size = 0;
	struct rtw_softap_info *softAP_config = NULL;
	char fake_pwd[] = "12345678";
	u8 elem_num = 0;
	const struct element *elem, **pelem;
	u8 is_mp = 0;
#ifdef CONFIG_P2P
	struct element *target_ptr = NULL;
	u8 P2P_OUI[4] = {0x50, 0x6f, 0x9a, 0x09};
	u8 WPS_OUI[4] = {0x00, 0x50, 0xf2, 0x04};
#endif
	u8 wlan_idx = rtw_netdev_idx(ndev);
	dev_dbg(global_idev.pwhc_dev, "=>"FUNC_NDEV_FMT" - Start Softap\n", FUNC_NDEV_ARG(ndev));

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	if (wlan_idx == 0) {
		return -EPERM;
	}

	size = sizeof(struct rtw_softap_info) + (settings->privacy ? strlen(fake_pwd) + 1 : 0);
	ptr = buf = kmalloc(size, GFP_KERNEL);
	if (!buf) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}
	softAP_config = (struct rtw_softap_info *)ptr;
	ptr += sizeof(struct rtw_softap_info);

	memset(softAP_config, 0, sizeof(struct rtw_softap_info));

	memcpy(softAP_config->ssid.val, (u8 *)settings->ssid, settings->ssid_len);
	softAP_config->ssid.len = settings->ssid_len;
	softAP_config->channel = (u8) ieee80211_frequency_to_channel(settings->chandef.chan->center_freq);
	softAP_config->hidden_ssid = settings->hidden_ssid;

	dev_dbg(global_idev.pwhc_dev, "wpa_versions=%d\n", settings->crypto.wpa_versions);
	dev_dbg(global_idev.pwhc_dev, "n_ciphers_pairwise=%d\n", settings->crypto.n_ciphers_pairwise);
	dev_dbg(global_idev.pwhc_dev, "ciphers_pairwise=0x%x\n", settings->crypto.ciphers_pairwise[0]);
	dev_dbg(global_idev.pwhc_dev, "n_akm_suites=%d\n", settings->crypto.n_akm_suites);
	dev_dbg(global_idev.pwhc_dev, "akm_suites=0x%x\n", settings->crypto.akm_suites[0]);
	dev_dbg(global_idev.pwhc_dev, "cipher_group=0x%x\n", settings->crypto.cipher_group);
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(4, 5, 0)) && \
	(LINUX_VERSION_CODE < KERNEL_VERSION(6, 6, 0))
	dev_dbg(global_idev.pwhc_dev, "wep_tx_key=%d\n", settings->crypto.wep_tx_key);
#endif
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 3, 0)
	dev_dbg(global_idev.pwhc_dev, "sae_pwd_len=%d\n", settings->crypto.sae_pwd_len);
#endif
	dev_dbg(global_idev.pwhc_dev, "hidden_ssid=%d\n", settings->hidden_ssid);
	global_idev.is_need_4way[wlan_idx] = 0;
	global_idev.is_4way_ongoing[wlan_idx] = 0;

	if (settings->privacy) {
		if (settings->crypto.n_ciphers_pairwise > 1 || settings->crypto.n_akm_suites > 1) {
			dev_dbg(global_idev.pwhc_dev, "wpa mixed mode, not support right now!\n");
			return -EPERM;
		}
		if ((settings->crypto.wpa_versions == 2) && ((u8)settings->crypto.akm_suites[0] == 0x08)) {
			softAP_config->security_type = RTW_SECURITY_WPA3_AES_PSK;
			global_idev.is_need_4way[wlan_idx] = 1;
		} else if ((settings->crypto.wpa_versions == 2) && ((u8)settings->crypto.ciphers_pairwise[0] == 0x04)) {
			softAP_config->security_type = RTW_SECURITY_WPA2_AES_PSK;
			global_idev.is_need_4way[wlan_idx] = 1;
		} else if ((settings->crypto.wpa_versions == 2) && ((u8)settings->crypto.ciphers_pairwise[0] == 0x02)) {
			softAP_config->security_type = RTW_SECURITY_WPA2_TKIP_PSK;
			global_idev.is_need_4way[wlan_idx] = 1;
		} else if (settings->crypto.wpa_versions == 1) {
			dev_dbg(global_idev.pwhc_dev, "wpa_versions=1, not support right now!\n");
			return -EPERM;
		} else {
			softAP_config->security_type = RTW_SECURITY_WEP_PSK;
			dev_err(global_idev.pwhc_dev, "ERR: AP in WEP security mode is not supported!!");
			return -EPERM;
		}

		dev_dbg(global_idev.pwhc_dev, "wlan_idx:%d, is_need_4way=%d, \n", wlan_idx, global_idev.is_need_4way[wlan_idx]);

		/* If not fake, copy from upper layer, like WEP(unsupported). */
		/* fix CWE-170, null terminated string, so to add 1. */
		memcpy(ptr, fake_pwd, strlen(fake_pwd) + 1);
		softAP_config->password = (unsigned char *)ptr;
		softAP_config->password_len = strlen(fake_pwd);
		//dev_dbg(global_idev.pwhc_dev, "security_type=0x%x, password=%s, len=%d \n", softAP_config->security_type, softAP_config->password, softAP_config->password_len);
	} else {
		softAP_config->security_type = RTW_SECURITY_OPEN;
	}

#ifdef CONFIG_P2P
	if (settings->beacon.assocresp_ies && settings->beacon.assocresp_ies_len > 0) {
		target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_MICROSOFT, WLAN_OUI_TYPE_MICROSOFT_WPS, settings->beacon.assocresp_ies,
					 settings->beacon.assocresp_ies_len);
		if (target_ptr) {
			whc_host_set_gen_ie(1, (u8 *)target_ptr, ((u16)target_ptr->datalen + 2), P2PWPS_ASSOC_RSP_IE);
		}
	}
#endif

	if (global_idev.mlme_priv.b_in_scan) {
		ret = whc_host_scan_abort();
		if (ret < 0) {
			dev_err(global_idev.pwhc_dev, "[whc]: %s abort wifi scan failed!\n", __func__);
			kfree(buf);
			return -EBUSY;
		}
	}

	ret = whc_host_start_ap(softAP_config);

	netif_carrier_on(ndev);

	if (buf) {
		kfree(buf);
	}

	if (settings->beacon.beacon_ies_len) {
		whc_host_del_custom_ie(1);

		/* to get the number of EID_VENDOR_SPECIFIC from beacon_ies */
		elem_num = 0;
		for_each_element_id(elem, WLAN_EID_VENDOR_SPECIFIC,
							settings->beacon.beacon_ies,
							settings->beacon.beacon_ies_len) {
			elem_num++;
		}

		if (elem_num != 0) {
			/* allocate an array to store the pointor of struct element */
			pelem = kmalloc(sizeof(struct element *) * elem_num, GFP_KERNEL);
			if (!pelem) {
				dev_dbg(global_idev.pwhc_dev, "%s: malloc pelem failed.", __func__);
				return -ENOMEM;
			}

			elem_num = 0;
			for_each_element_id(elem, WLAN_EID_VENDOR_SPECIFIC,
								settings->beacon.beacon_ies,
								settings->beacon.beacon_ies_len) {
#ifdef CONFIG_P2P /*record ie_idx for later beacon update*/
				if (elem->datalen >= 4 && !memcmp(elem->data, P2P_OUI, 4)) {
					global_idev.p2p_global.beacon_p2p_ie_idx = elem_num;
				} else if (elem->datalen >= 4 && !memcmp(elem->data, WPS_OUI, 4)) {
					global_idev.p2p_global.beacon_wps_ie_idx = elem_num;
				}
#endif
				pelem[elem_num] = elem;
				elem_num++;
			}

			whc_host_add_custom_ie(pelem, elem_num, (RTW_CUS_IE_BEACON | RTW_CUS_IE_PROBERSP));

			kfree(pelem);
		}
	}

	return ret;
}

static int whc_host_stop_ap_ops(struct wiphy *wiphy, struct net_device *ndev
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 19, 2))
								, unsigned int link_id
#endif
							   )
{
	int ret = 0;
	u8 is_mp = 0;
	dev_dbg(global_idev.pwhc_dev, "=>"FUNC_NDEV_FMT" - Stop Softap\n", FUNC_NDEV_ARG(ndev));

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	if (rtw_netdev_idx(ndev) == 0) {
		return -EPERM;
	}

	ret = whc_host_stop_ap();

	netif_carrier_off(ndev);
	return ret;
}

static int whc_host_ap_scan(struct wiphy *wiphy, struct cfg80211_scan_request *request)
{
	int ret = 0;
	struct rtw_scan_param scan_param = {0};
	struct cfg80211_scan_info info;
	u8 is_mp = 0;

	dev_dbg(global_idev.pwhc_dev, "whc_host_scan enter\n");

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	memset(&scan_param, 0, sizeof(struct rtw_scan_param));

	/* Add fake callback to inform rots give scan indicate when scan done. */
	scan_param.scan_user_callback = (s32(*)(u32,  void *))0xffffffff;
	if (request->wdev->iftype == NL80211_IFTYPE_AP) {
		scan_param.scan_report_acs_user_callback = (s32(*)(struct rtw_acs_mntr_rpt *))0xffffffff;
	}
	scan_param.ssid = NULL;

	if (global_idev.mlme_priv.b_in_scan) {
		memset(&info, 0, sizeof(info));
		info.aborted = 0;
		cfg80211_scan_done(request, &info);
		dev_dbg(global_idev.pwhc_dev, "%s: scan is in progress..", __FUNCTION__);
	} else {
		global_idev.mlme_priv.b_in_scan = true;

		ret = whc_host_scan(&scan_param, 0, 0);
		if (ret < 0) {
			memset(&info, 0, sizeof(info));
			info.aborted = 0;
			cfg80211_scan_done(request, &info);
			dev_dbg(global_idev.pwhc_dev, "%s: scan request(%p) fail.", __FUNCTION__, request);

			global_idev.mlme_priv.b_in_scan = false;

#ifndef CONFIG_WHC_HCI_IPC
			/* wakeup xmit thread if there are pending packets */
			if (whc_host_xmit_pending_q_num() > 0) {
				whc_host_xmit_wakeup_thread();
			}
#endif
		} else {
			global_idev.mlme_priv.pscan_req_global = request;
			dev_dbg(global_idev.pwhc_dev, "%s: scan request(%p) start.", __FUNCTION__, request);
		}
	}

	return ret;
}

void whc_host_ops_ap_init(void)
{
	struct cfg80211_ops *ops = &global_idev.rtw_cfg80211_ops;

	ops->channel_switch = whc_host_channel_switch_ops;
	ops->add_virtual_intf = whc_host_add_virtual_intf;
	ops->del_virtual_intf = whc_host_del_virtual_intf;
	ops->start_ap = whc_host_start_ap_ops;
	ops->change_beacon = whc_host_change_beacon;
	ops->stop_ap = whc_host_stop_ap_ops;
#if defined(CONFIG_RTW_MACADDR_ACL) && (CONFIG_RTW_MACADDR_ACL == 1)
	ops->set_mac_acl = whc_host_set_mac_acl;
#endif
	ops->add_station = whc_host_add_station;
	ops->del_station = whc_host_del_station;
	ops->change_station = whc_host_change_station;
	ops->dump_station = whc_host_dump_station;
	ops->change_bss = whc_host_change_bss;
	ops->set_txq_params = whc_host_set_txq_params;
	ops->dump_survey = whc_host_dump_survey_params;
#ifdef CONFIG_SUPPLICANT_SME
	/*
	 * This is required by AP SAE, otherwise wpa_driver_nl80211_capa() would
	 * set use_monitor to 1 because poll_command_supported is false and
	 * hostap::nl80211_setup_ap would not call nl80211_mgmt_subscribe_ap()
	 * (which SAE AP shall use).
	 */
	ops->probe_client = whc_host_probe_client;
#endif	/* CONFIG_SUPPLICANT_SME */
}
