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

static struct wps_str wps_info;

static int whc_host_ops_get_station(struct wiphy *wiphy, struct net_device *ndev, const u8 *mac, struct station_info *sinfo)
{
	int ret = 0;
	unsigned char tx_rate;
	union rtw_phy_stats phy_stats = {0};
	union rtw_traffic_stats *traffic_stats_vir = NULL;
	dma_addr_t stats_traffic;

	if (!mac) {
		dev_err(global_idev.pwhc_dev, "[whc]: %s !mac", __func__);
		return -ENOENT;
	}

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s,MAC => %02x:%02x:%02x:%02x:%02x:%02x\r\n",
			__func__, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

	traffic_stats_vir = rtw_malloc(sizeof(union rtw_traffic_stats), &stats_traffic);
	if (!traffic_stats_vir) {
		return -ENOMEM;
	}

	ret = whc_host_get_phy_stats(rtw_netdev_idx(ndev), mac, &phy_stats);
	if (ret != 0) {
		ret = -ENOENT;
		goto exit;
	}

	if (rtw_netdev_idx(ndev) == WHC_AP_PORT) {
		sinfo->filled |= BIT(NL80211_STA_INFO_SIGNAL);
		sinfo->signal = phy_stats.ap.data_rssi;
		/*TODO: tx_rate need driver support*/

	} else if (rtw_netdev_idx(ndev) == WHC_STA_PORT) {
		sinfo->filled |= BIT(NL80211_STA_INFO_SIGNAL);
		sinfo->signal = phy_stats.sta.rssi;

		ret = whc_host_get_traffic_stats(STA_WLAN_INDEX, stats_traffic);
		if (ret != 0) {
			ret = -ENOENT;
			goto exit;
		}

		sinfo->filled |= BIT(NL80211_STA_INFO_TX_BITRATE);
		tx_rate = traffic_stats_vir->sta.cur_tx_data_rate;
		if (tx_rate <= RTW_RATE_54M) {
			sinfo->txrate.legacy = (tx_rate / 2) * 10; // bitrate in 100kbit/s
		} else if ((tx_rate >= RTW_RATE_MCS0) && (tx_rate <= RTW_RATE_MCS7)) {
			sinfo->txrate.flags |= RATE_INFO_FLAGS_MCS;
			sinfo->txrate.mcs = tx_rate - RTW_RATE_MCS0;
		} else if ((tx_rate >= RTW_RATE_VHT1SS_MCS0) && (tx_rate <= RTW_RATE_VHT1SS_MCS8)) {
			sinfo->txrate.flags |= RATE_INFO_FLAGS_VHT_MCS;
			sinfo->txrate.mcs = tx_rate - RTW_RATE_VHT1SS_MCS0;
			sinfo->txrate.nss = 1;
		} else if ((tx_rate >= RTW_RATE_HE1SS_MCS0) && (tx_rate <= RTW_RATE_HE1SS_MCS9)) {
			sinfo->txrate.flags |= RATE_INFO_FLAGS_HE_MCS;
			sinfo->txrate.mcs = tx_rate - RTW_RATE_HE1SS_MCS0;
			sinfo->txrate.nss = 1;
		} else {
			sinfo->txrate.legacy = 540;
		}
	}

exit:
	rtw_mfree(sizeof(union rtw_traffic_stats), traffic_stats_vir, stats_traffic);

	return ret;
}

static int whc_host_ops_change_iface(struct wiphy *wiphy, struct net_device *ndev, enum nl80211_iftype type, struct vif_params *params)
{
	u32 widx = rtw_netdev_idx(ndev);

	dev_info(global_idev.pwhc_dev, "%s: change from type %d to type %d.", __func__, ndev_to_wdev(ndev)->iftype, type);

	/* The port0 workes as sation only in whc firmware and port1 workes
	 * as AP mode only. So to add this conditon to stop to change the mode
	 * of interface. */
	if ((widx == 0) && ((type == NL80211_IFTYPE_AP) || (type == NL80211_IFTYPE_AP_VLAN))) {
		dev_err(global_idev.pwhc_dev, "Port0 no AP mode!\n");
		return -EPERM;
	} else if ((widx == 1) && (type == NL80211_IFTYPE_STATION)) {
		dev_err(global_idev.pwhc_dev, "Port1 no STA mode!\n");
		return -EPERM;
	} else if ((widx == 1) && (type == NL80211_IFTYPE_MONITOR)) {
		dev_err(global_idev.pwhc_dev, "Port1 no monitor mode!\n");
		return -EPERM;
	}
#ifdef CONFIG_NAN
	if (ndev->ieee80211_ptr->iftype == NL80211_IFTYPE_NAN) {
		return 0;
	}
#endif
#ifdef CONFIG_P2P
	if (type == NL80211_IFTYPE_P2P_GO) {
		/*change from GC to GO*/
		if (ndev_to_wdev(ndev)->iftype == NL80211_IFTYPE_P2P_CLIENT) {
			struct net_device *go_ndev = global_idev.pndev[0];
			struct wireless_dev *go_wdev = global_idev.pwdev_global[0];

			/* swap slot 0 and 1 of ndev and wdev:
			 * before: pndev[0]=GC, pndev[1]=STA.
			 * after:  pndev[0]=STA, pndev[1]=GO. */
			global_idev.pndev[0] = global_idev.pndev[1];
			global_idev.pwdev_global[0] = global_idev.pwdev_global[1];
			rtw_netdev_idx(global_idev.pndev[0]) = 0;

			global_idev.pndev[1] = go_ndev;
			global_idev.pwdev_global[1] = go_wdev;
			rtw_netdev_idx(global_idev.pndev[1]) = 1;

			/* Restore MAC addresses (pd_wlan_idx==1 so gc_intf_revert runs). */
			whc_host_p2p_gc_intf_revert(0);
		}
		global_idev.p2p_global.p2p_role = P2P_ROLE_GO;
		whc_host_set_p2p_role(P2P_ROLE_GO);
	} else if (type == NL80211_IFTYPE_P2P_CLIENT) {
		/*change from GO to GC*/
		if (ndev_to_wdev(ndev)->iftype == NL80211_IFTYPE_P2P_GO) {
			struct net_device *gc_ndev = global_idev.pndev[1];
			struct wireless_dev *gc_wdev = global_idev.pwdev_global[1];

			/* swap slot 0 and 1 of ndev and wdev:
			 * before: pndev[0]=STA, pndev[1]=GO.
			 * after:  pndev[0]=GC, pndev[1]=STA. */
			global_idev.pndev[1] = global_idev.pndev[0];
			global_idev.pwdev_global[1] = global_idev.pwdev_global[0];
			rtw_netdev_idx(global_idev.pndev[1]) = 1;

			global_idev.pndev[0] = gc_ndev;
			global_idev.pwdev_global[0] = gc_wdev;
			rtw_netdev_idx(global_idev.pndev[0]) = 0;

			global_idev.p2p_global.pd_wlan_idx = 1;
			whc_host_p2p_driver_macaddr_switch();
		}
		global_idev.p2p_global.p2p_role = P2P_ROLE_CLIENT;
		whc_host_set_p2p_role(P2P_ROLE_CLIENT);
	}
#endif

	if (type == NL80211_IFTYPE_MONITOR) {
		ndev->type = ARPHRD_IEEE80211_RADIOTAP;
	} else {
		ndev->type = ARPHRD_ETHER;
	}

	ndev->ieee80211_ptr->iftype = type;
	return 0;
}

static int whc_host_scan_ops(struct wiphy *wiphy, struct cfg80211_scan_request *request)
{
	int i;
	int ret = 0;
	struct cfg80211_ssid *ssids = request->ssids;
	struct wireless_dev *wdev;
	struct element *target_ptr = NULL;
	u32 wlan_idx = 0;
	struct net_device *pnetdev = NULL;
	u8 *buf = NULL, *ptr = NULL;
	size_t size = sizeof(struct rtw_scan_param);
	struct rtw_scan_param *scan_param = NULL;
	struct cfg80211_scan_info info;

	u32 ssid_len = 0;
	u32 channel_num = 0;
	u8 is_mp = 0;

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	for (i = 0; i < request->n_ssids && ssids && i < RTW_SSID_SCAN_AMOUNT; i++) {
		if (ssids[i].ssid_len) {
			size += ssids[i].ssid_len + 1;/*'\0'*/
		}
	}
	size += request->n_channels < RTW_CHANNEL_SCAN_AMOUNT ?  request->n_channels : RTW_CHANNEL_SCAN_AMOUNT;
	ptr = buf = kmalloc(size, GFP_KERNEL);
	if (!buf) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}

	scan_param = (struct rtw_scan_param *)ptr;
	ptr += sizeof(struct rtw_scan_param);

	wdev = request->wdev;
	pnetdev = wdev_to_ndev(wdev);
#ifdef CONFIG_P2P
	if (wdev == global_idev.p2p_global.pd_pwdev) {
		wlan_idx = global_idev.p2p_global.pd_wlan_idx;
	} else
#endif
		if (pnetdev) {
			wlan_idx = rtw_netdev_idx(pnetdev);
		} else {
			ret = -EINVAL;
			goto exit;
		}

	dev_dbg(global_idev.pwhc_dev, "whc_host_scan enter\n");

	memset(scan_param, 0, sizeof(struct rtw_scan_param));

	/* Add fake callback to inform rots give scan indicate when scan done. */
	scan_param->scan_user_callback = (s32(*)(u32,  void *))0xffffffff;
	if (request->wdev->iftype == NL80211_IFTYPE_AP) {
		scan_param->scan_report_acs_user_callback = (s32(*)(struct rtw_acs_mntr_rpt *))0xffffffff;
	}

	scan_param->ssid = NULL;
#ifdef CONFIG_P2P
	scan_param->scan_user_data = (void *)(uintptr_t)whc_host_p2p_get_wdex_idx(wdev); /*for later cfg80211 indicate*/
	if ((wdev == global_idev.p2p_global.pd_pwdev) && (wlan_idx == 1)) {
		scan_param->options |= RTW_SCAN_WITH_PORT1;
	}
#endif
	for (i = 0; i < request->n_ssids && ssids && i < RTW_SSID_SCAN_AMOUNT; i++) {
		if (ssids[i].ssid_len) {
			memcpy((char *)ptr, ssids[0].ssid, ssids[0].ssid_len);
			ssid_len = ssids[0].ssid_len + 1;
			/* Only hidden ssid scan has ssid param. */
			scan_param->ssid = ptr;
			scan_param->ssid[ssids[0].ssid_len] = '\0';
			ptr += ssid_len;

#ifdef CONFIG_P2P
			if (memcmp(ssids[i].ssid, "DIRECT-", 7) == 0) {
				target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_WFA, WLAN_OUI_TYPE_WFA_P2P, request->ie, request->ie_len);
				if (target_ptr) {
					if (global_idev.p2p_global.p2p_role == P2P_ROLE_DISABLE) { /* enable P2P role first */
						global_idev.p2p_global.p2p_role = P2P_ROLE_DEVICE;
						whc_host_set_p2p_role(P2P_ROLE_DEVICE);
					}
					whc_host_set_gen_ie(wlan_idx, (u8 *)target_ptr, ((u16)target_ptr->datalen + 2), P2PWPS_PROBE_REQ_IE);
				}
			}
#endif
			/* Multi ssid need other operation here. Only support one here. */
			break;
		}
	}

	/* no ssid entry, set the scan type as passive */
	if (request->n_ssids == 0) {
		scan_param->options = RTW_SCAN_PASSIVE;
	}

	for (i = 0; i < request->n_channels && i < RTW_CHANNEL_SCAN_AMOUNT; i++) {
		if (request->channels[i]->flags & IEEE80211_CHAN_DISABLED) {
			continue;
		}
		*(ptr + channel_num) = request->channels[i]->hw_value;
		channel_num++;
	}
	scan_param->channel_list_num = channel_num;
	if (request->n_channels) {
		/* If channel list exists. */
		scan_param->channel_list = (unsigned char *)ptr;
	}

	target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_MICROSOFT, WLAN_OUI_TYPE_MICROSOFT_WPS, request->ie, request->ie_len);
	if (target_ptr) {
		wps_info.wps_probe_ielen = (u16)target_ptr->datalen + 2;
		memcpy(wps_info.wps_probe_ie, target_ptr, wps_info.wps_probe_ielen);
		whc_host_set_gen_ie(wlan_idx, wps_info.wps_probe_ie, wps_info.wps_probe_ielen, P2PWPS_PROBE_REQ_IE);
	}

	if (global_idev.mlme_priv.b_in_scan) {
		memset(&info, 0, sizeof(info));
		info.aborted = 0;
		cfg80211_scan_done(request, &info);
		dev_dbg(global_idev.pwhc_dev, "%s: scan is in progress..", __FUNCTION__);
	} else {
		global_idev.mlme_priv.b_in_scan = true;

		ret = whc_host_scan(scan_param, ssid_len, 0);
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

	if (buf) {
		kfree(buf);
	}

exit:
	return ret;
}

static void whc_host_abort_scan(struct wiphy *wiphy, struct wireless_dev *wdev)
{
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
}

#if (KERNEL_VERSION(6, 18, 0) <= LINUX_VERSION_CODE)
static int whc_host_set_wiphy_params(struct wiphy *wiphy, int radio_idx, u32 changed)
#else
static int whc_host_set_wiphy_params(struct wiphy *wiphy, u32 changed)
#endif
{
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	return 0;
}

static int whc_host_join_ibss(struct wiphy *wiphy, struct net_device *ndev,
							  struct cfg80211_ibss_params *params)
{
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	return 0;
}

static int whc_host_leave_ibss(struct wiphy *wiphy, struct net_device *ndev)
{
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	return 0;
}

static int whc_host_connect_ops(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_connect_params *sme)
{
	int ret = 0;
	u8 *buf = NULL, *ptr = NULL;
	size_t size = 0;
	struct rtw_network_info *connect_param = NULL;
	u32 wlan_idx = 0;
	/* coherent alloc: revise vir addr will be mapped to phy addr. Send phy addr to rtos by ipc. */
	u8 pwd[] = "12345678";
	int rsnx_ielen = 0, rsn_ielen = 0;
	u8 pmf_mode = 0, spp_opt = 0;
	u8 *prsnx, *prsn;
	struct element *target_ptr;
	struct rtw_owe_param_t owe_info;
	struct cfg80211_external_auth_params *auth_ext_para = &global_idev.mlme_priv.auth_ext_para;
	u8 is_mp = 0;
	bool was_roaming = false;

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	if (rtw_netdev_idx(ndev) == 1) {
		return -EPERM;
	}

	if (sme->bssid == NULL) {
		dev_err(global_idev.pwhc_dev, "=> bssid is NULL!\n");
		ret = -EINVAL;
		goto exit;
	}

	if (ndev) {
		wlan_idx = rtw_netdev_idx(ndev);
	} else {
		ret = -EINVAL;
		goto exit;
	}

	dev_dbg(global_idev.pwhc_dev, "=>"FUNC_NDEV_FMT" - Start to Connection\n", FUNC_NDEV_ARG(ndev));
	dev_dbg(global_idev.pwhc_dev,
			"ssid=%s, ssid_len=%ld, freq=%d, bssid=[0x%x:0x%x:0x%x:0x%x:0x%x:0x%x], privacy=%d, key=%p, key_len=%d, key_idx=%d, auth_type=%d\n",
			sme->ssid, sme->ssid_len, sme->channel->center_freq,
			sme->bssid[0], sme->bssid[1], sme->bssid[2], sme->bssid[3], sme->bssid[4], sme->bssid[5],
			sme->privacy, sme->key, sme->key_len, sme->key_idx, sme->auth_type);
	dev_dbg(global_idev.pwhc_dev, "wpa_versions=0x%x, ciphers_pairwise=0x%x, cipher_group=0x%x, akm_suites=0x%x\n",
			sme->crypto.wpa_versions, sme->crypto.ciphers_pairwise[0], sme->crypto.cipher_group, sme->crypto.akm_suites[0]);

	/* clear bssid of last connection */
	memset(global_idev.bssid, 0, ETH_ALEN);

	size = sizeof(struct rtw_network_info) + (sme->key_len ? sme->key_len : sizeof(pwd));
	ptr = buf = kmalloc(size, GFP_KERNEL);
	if (!buf) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}
	connect_param = (struct rtw_network_info *)ptr;
	ptr += sizeof(struct rtw_network_info);

	memset(connect_param, 0, sizeof(struct rtw_network_info));
	connect_param->security_type = 0;
	global_idev.is_need_4way[wlan_idx] = 0;
	global_idev.is_4way_ongoing[wlan_idx] = 0;

	if (sme->crypto.wpa_versions & NL80211_WPA_VERSION_3) {
		connect_param->security_type |= WPA3_SECURITY;
	}
	if (sme->crypto.wpa_versions & NL80211_WPA_VERSION_2) {
		connect_param->security_type |= WPA2_SECURITY;
		whc_host_set_wpa_mode(RTW_WPA2_ONLY_MODE);
	}
	if (sme->crypto.wpa_versions & NL80211_WPA_VERSION_1) {
		connect_param->security_type |= WPA_SECURITY;
		whc_host_set_wpa_mode(RTW_WPA_ONLY_MODE);
	}

	if (sme->auth_type == NL80211_AUTHTYPE_SHARED_KEY) {
		connect_param->security_type |= SHARED_ENABLED;
	}

	if ((sme->crypto.ciphers_pairwise[0] == WLAN_CIPHER_SUITE_WEP40)
		|| (sme->crypto.ciphers_pairwise[0] == WLAN_CIPHER_SUITE_WEP104)) {
		connect_param->security_type |= WEP_ENABLED;
	} else if ((sme->crypto.ciphers_pairwise[0] == WLAN_CIPHER_SUITE_CCMP)
			   || (sme->crypto.ciphers_pairwise[0] == WLAN_CIPHER_SUITE_CCMP_256)) {
		connect_param->security_type |= AES_ENABLED;
	} else if (sme->crypto.ciphers_pairwise[0] == WLAN_CIPHER_SUITE_TKIP) {
		connect_param->security_type |= TKIP_ENABLED;
	} else if (sme->crypto.ciphers_pairwise[0] == WLAN_CIPHER_SUITE_AES_CMAC) {
		connect_param->security_type |= AES_CMAC_ENABLED;
	}

#ifdef CONFIG_WHCH
	if (connect_param->security_type & WEP_ENABLED) {
		if (whc_host_set_wep_key(wlan_idx, sme->key_idx, sme->key, sme->key_len) == -EINVAL) {
			dev_err(global_idev.pwhc_dev, "%s: set wep key fail!", __func__);
			cfg80211_connect_result(ndev, NULL, NULL, 0, NULL, 0, WLAN_STATUS_UNSPECIFIED_FAILURE, GFP_ATOMIC);
			ret = -EINVAL;
			goto exit;
		}
	}
#endif

	if (sme->want_1x || (sme->auth_type == NL80211_AUTHTYPE_NETWORK_EAP) ||
		(sme->crypto.akm_suites[0] == WIFI_AKM_SUITE_IEEE8021X) ||
		(sme->crypto.akm_suites[0] == WIFI_AKM_SUITE_FT_IEEE8021X) ||
		(sme->crypto.akm_suites[0] == WIFI_AKM_SUITE_IEEE8021X_SHA256) ||
		(sme->crypto.akm_suites[0] == WIFI_AKM_SUITE_IEEE8021X_SUITE_B)) {
		connect_param->security_type |= ENTERPRISE_ENABLED;
	}

	/* Do not change open and WEP password from upper layer. */
	if (connect_param->security_type && !(connect_param->security_type & WEP_ENABLED)) {
		sme->key_len = 8;
		sme->key = pwd;
		global_idev.is_need_4way[wlan_idx] = 1;
	}

	memcpy(connect_param->ssid.val, (u8 *)sme->ssid, sme->ssid_len);
	connect_param->ssid.len = sme->ssid_len;

	memset(connect_param->prev_bssid.octet, 0, ETH_ALEN);
	if (sme->prev_bssid) {
		dev_dbg(global_idev.pwhc_dev,
				"Former AP [0x%x:0x%x:0x%x:0x%x:0x%x:0x%x], Re-Association Request to [0x%x:0x%x:0x%x:0x%x:0x%x:0x%x].\n",
				sme->prev_bssid[0], sme->prev_bssid[1], sme->prev_bssid[2], sme->prev_bssid[3], sme->prev_bssid[4], sme->prev_bssid[5],
				sme->bssid[0], sme->bssid[1], sme->bssid[2], sme->bssid[3], sme->bssid[4], sme->bssid[5]);
		memcpy(connect_param->prev_bssid.octet, sme->prev_bssid, ETH_ALEN);
#ifdef CONFIG_IEEE80211R
		whc_host_ft_set_bssid(sme->bssid);
#endif
		/* Stop upper-layer-data-queue because of re-association. */
		netif_carrier_off(global_idev.pndev[WHC_STA_PORT]);
		global_idev.b_in_roaming = true;
	} else {
		global_idev.b_in_roaming = false;
	}

	if (sme->crypto.akm_suites[0] ==  WIFI_AKM_SUITE_OWE) {
		connect_param->security_type = 0;
		/* OWE don't need the key from host, RSWLANDIOT-11824 */
		connect_param->password = NULL;
		connect_param->password_len = 0;
		target_ptr = (struct element *)cfg80211_find_ext_elem(WLAN_EID_EXT_OWE_DH_PARAM, sme->ie, sme->ie_len);
		if (target_ptr) {
			memcpy(&owe_info, target_ptr->data + 1, target_ptr->datalen - 1);
			owe_info.pub_key_len = target_ptr->datalen - 3;
			if (owe_info.pub_key_len == RTW_OWE_KEY_LEN) {
				whc_host_set_owe_param(&owe_info);
			} else {
				/* disconent when ask for group 20, 21 */
				cfg80211_connect_result(ndev, NULL, NULL, 0, NULL, 0, WLAN_STATUS_UNSPECIFIED_FAILURE, GFP_ATOMIC);
				return -EINVAL;
			}
		}
	} else {
		/* no OWE, set the key from sme->key, RSWLANDIOT-11824 */
		if (sme->key_len) {
			memcpy(ptr, (u8 *)sme->key, sme->key_len);
			connect_param->password = (unsigned char *)ptr;
		} else {
			connect_param->password = NULL;
		}
		connect_param->password_len = sme->key_len;
		connect_param->key_id = sme->key_idx;
	}

	if (sme->crypto.akm_suites[0] ==  WIFI_AKM_SUITE_SAE ||
		sme->crypto.akm_suites[0] ==  WIFI_AKM_SUITE_FT_SAE) {
		/*SAE need request wpa_suppilcant to auth*/
		memcpy(auth_ext_para->ssid.ssid, (u8 *)sme->ssid, sme->ssid_len);
		auth_ext_para->ssid.ssid_len = sme->ssid_len;
		whc_host_set_wpa_mode(RTW_WPA3_ONLY_MODE);
	}

	/* set channel to let low level do scan on specific channel */
	connect_param->channel = rtw_freq2ch(sme->channel->center_freq);
	connect_param->pscan_option = 0x2;

	/* do connect by bssid */
	memset(connect_param->bssid.octet, 0, ETH_ALEN);
	if (sme->bssid) {
		memcpy(connect_param->bssid.octet, sme->bssid, ETH_ALEN);
	}

	/* read rsn*/
	prsn = rtw_get_ie((u8 *)sme->ie, WLAN_EID_RSN, &rsn_ielen, sme->ie_len);
	if (prsn && (rsn_ielen > 0)) {
		spp_opt = rtw_get_pmf_option(prsn, rsn_ielen);
		/*no RSN Capability in RSN*/
		if (spp_opt == 0xff) {
			spp_opt = sme->mfp;
		}
	}

	/* convert nl80211_mfp to pmf_mode */
	if (spp_opt & MFPR_BIT) {
		pmf_mode = 2;
	} else if (spp_opt & MFPC_BIT) {
		pmf_mode = 1;
	} else {
		pmf_mode = 0;
	}

	ret = whc_host_set_pmf_mode(pmf_mode);
	if (ret < 0) {
		/* set pmf failed */
		dev_err(global_idev.pwhc_dev, "%s: set mfp mode failed (%d).", __func__, ret);
	}

	/* set rsnxe*/
	prsnx = rtw_get_ie((u8 *)sme->ie, WLAN_EID_RSNX, &rsnx_ielen, sme->ie_len);
	if (prsnx && (rsnx_ielen > 0)) {
		if ((rsnx_ielen + 2) <= RSNXE_MAX_LEN) {
			memcpy(connect_param->wpa_supp.rsnxe_ie, prsnx, rsnx_ielen + 2);
		} else {
			printk("%s:no more buf to save RSNX Cap!rsnx_ielen=%d\n", __func__, rsnx_ielen + 2);
		}
	}

	/* set wps phase */
	target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_MICROSOFT, WLAN_OUI_TYPE_MICROSOFT_WPS, sme->ie, sme->ie_len);
	if (target_ptr) {
		u8 wps_ie[258];
		u16 wps_ielen = 0;
		wps_info.wps_phase = 1;
		wps_ielen = (u16)target_ptr->datalen + 2;
		memcpy(wps_ie, target_ptr, wps_ielen);
		whc_host_set_gen_ie(wlan_idx, wps_info.wps_probe_ie, wps_info.wps_probe_ielen, P2PWPS_PROBE_REQ_IE);
		whc_host_set_gen_ie(wlan_idx, wps_ie, wps_ielen, P2PWPS_ASSOC_REQ_IE);
	} else if (wps_info.wps_phase) {
		memset(&wps_info, 0, sizeof(struct wps_str));
		connect_param->is_wps_trigger = 1;
	}
	whc_host_set_wps_phase(wlan_idx, wps_info.wps_phase);

#ifdef CONFIG_P2P
	target_ptr = (struct element *)cfg80211_find_vendor_ie(WLAN_OUI_WFA, WLAN_OUI_TYPE_WFA_P2P, sme->ie, sme->ie_len);
	if (target_ptr) {
		whc_host_set_gen_ie(wlan_idx, (u8 *)target_ptr, ((u16)target_ptr->datalen + 2), P2PWPS_ASSOC_REQ_IE);
	}
#endif
	global_idev.mlme_priv.b_in_linking = true;
	was_roaming = global_idev.b_in_roaming;
	ret = whc_host_connect(connect_param, 0);
	if (ret < 0) {
		/* KM4 connect failed */
		if (was_roaming) {
			/* WHY(RSWLANDIOT-16503): whc_host_connect() already calls whc_host_connect_indicate(FAIL) when
			 * the join fails, which reports the disconnect and clears b_in_roaming; only the -EBUSY
			 * pre-check early return still needs cfg80211_disconnected() here. */
			if (global_idev.b_in_roaming) {
				cfg80211_disconnected(ndev, 0, NULL, 0, 1, GFP_ATOMIC);
			}
		} else {
			cfg80211_connect_result(ndev, NULL, NULL, 0, NULL, 0, WLAN_STATUS_UNSPECIFIED_FAILURE, GFP_ATOMIC);
		}
		global_idev.b_in_roaming = false;
	}

exit:
	if (buf) {
		kfree(buf);
	}
	return ret;
}

static int whc_host_disconnect_ops(struct wiphy *wiphy, struct net_device *ndev, u16 reason_code)
{
	int ret = 0;
	u8 is_mp = 0;
	u8 wlan_idx = rtw_netdev_idx(ndev);
	struct rtw_wpa_4way_status	rpt_4way = {0};
	dev_dbg(global_idev.pwhc_dev, "[whc] --- %s ---", __func__);

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	if (wlan_idx == 1) {
		return -EPERM;
	}

	if (wps_info.wps_phase) {
		/* KM4 disable wps */
		whc_host_set_wps_phase(wlan_idx, 0);
	}

	dev_dbg(global_idev.pwhc_dev, "[whc]: wlan_idx = %d, is_need_4way= %d, is_4way_ongoing =%d", wlan_idx, global_idev.is_need_4way[wlan_idx],
			global_idev.is_4way_ongoing[wlan_idx]);
	//notify NP coex, 4-way handshake end
	if (global_idev.is_need_4way[wlan_idx] && global_idev.is_4way_ongoing[wlan_idx]) {
		rpt_4way.is_start = false;
		rpt_4way.is_success = true;//4-way process end
		rpt_4way.wlan_idx = wlan_idx;
		ret = whc_host_wpa_4way_status_indicate(&rpt_4way);
		global_idev.is_4way_ongoing[wlan_idx] = 0;
		dev_dbg(global_idev.pwhc_dev, "WHC host indicate 4-way end \n");
	}

	/* If the device already reported a disconnect event (e.g. AP-initiated deauth) before cfg80211 called this function,
	RTW_JOINSTATUS_FAIL/RTW_JOINSTATUS_DISCONNECT EVT would not be reported by device, and wait_for_completion_interruptible()
	will block. */
	if (global_idev.mlme_priv.rtw_join_status == RTW_JOINSTATUS_FAIL ||
		global_idev.mlme_priv.rtw_join_status == RTW_JOINSTATUS_DISCONNECT) {
		return 0;
	}

	/* KM4 will report RTW_EVENT_DISCONNECT event to linux, after disconnect done, and b_in_disconnect can prevent a deadlock caused by an early event. */
	global_idev.mlme_priv.b_in_disconnect = true;
#ifdef CONFIG_IEEE80211R
	whc_host_ft_set_unassociated();
#endif

	ret = whc_host_event_disconnect(reason_code);

	wait_for_completion_interruptible(&global_idev.mlme_priv.disconnect_done_sema);

#ifdef CONFIG_IEEE80211R
	if ((rtw_netdev_idx(ndev) == WHC_STA_PORT) && (ret == 0) && !netif_dormant(ndev)) {
		netif_dormant_on(ndev);
	}
#endif
	netif_carrier_off(ndev);

	return ret;
}

#if (KERNEL_VERSION(6, 18, 0) <= LINUX_VERSION_CODE)
static int whc_host_set_txpower(struct wiphy *wiphy, struct wireless_dev *wdev, int radio_idx, enum nl80211_tx_power_setting type, int mbm)
#else
static int whc_host_set_txpower(struct wiphy *wiphy, struct wireless_dev *wdev, enum nl80211_tx_power_setting type, int mbm)
#endif
{
	dev_dbg(global_idev.pwhc_dev, "%s set %d %d", __func__, type, mbm);

	/* Operation not permitted */
	return -EPERM;
}

#if (KERNEL_VERSION(6, 18, 0) <= LINUX_VERSION_CODE)
static int whc_host_get_txpower_ops(struct wiphy *wiphy, struct wireless_dev *wdev, int radio_idx, unsigned int link_id, int *dbm)
#elif (KERNEL_VERSION(6, 14, 0) <= LINUX_VERSION_CODE)
static int whc_host_get_txpower_ops(struct wiphy *wiphy, struct wireless_dev *wdev, unsigned int link_id, int *dbm)
#else
static int whc_host_get_txpower_ops(struct wiphy *wiphy, struct wireless_dev *wdev, int *dbm)
#endif
{
	int ret = 0;
	u8 is_mp = 0;
	s8 txpwr = 0;
	u8 cur_tx_rate = RTW_RATE_UNKNOWN;
	struct net_device *ndev;
	struct rtw_wifi_setting *setting_vir;
	union rtw_traffic_stats *traffic_stats_vir;
	dma_addr_t setting_phy, stats_traffic;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	if (!wdev) {
		return -ENODEV;
	}

	ndev = wdev_to_ndev(wdev);
	if (!ndev) {
		return -ENODEV;
	}

	if (rtw_netdev_idx(ndev) != WHC_STA_PORT) {
		return -EPERM;
	}

	if (global_idev.mlme_priv.rtw_join_status == RTW_JOINSTATUS_SUCCESS) {
		traffic_stats_vir = rtw_malloc(sizeof(union rtw_traffic_stats), &stats_traffic);
		if (!traffic_stats_vir) {
			return -ENOMEM;
		}
		ret = whc_host_get_traffic_stats(STA_WLAN_INDEX, stats_traffic);
		if (!ret) {
			cur_tx_rate = traffic_stats_vir->sta.cur_tx_data_rate;
		}
		rtw_mfree(sizeof(union rtw_traffic_stats), traffic_stats_vir, stats_traffic);
	} else {
		setting_vir = rtw_malloc(sizeof(struct rtw_wifi_setting), &setting_phy);
		if (!setting_vir) {
			return -ENOMEM;
		}
		ret = whc_host_get_setting(STA_WLAN_INDEX, setting_phy);
		if (!ret) {
			if (setting_vir->channel >= 1 && setting_vir->channel <= 14) {
				cur_tx_rate = RTW_RATE_1M;
			} else if (setting_vir->channel >= 36 && setting_vir->channel <= 177) {
				cur_tx_rate = RTW_RATE_6M;
			}
		}
		rtw_mfree(sizeof(struct rtw_wifi_setting), setting_vir, setting_phy);
	}
	if (ret || cur_tx_rate == 0 || cur_tx_rate == RTW_RATE_UNKNOWN) {
		return -ENOENT;
	}

	ret = whc_host_get_txpower(cur_tx_rate, &txpwr);
	if (ret != 0) {
		return -ENOENT;
	}

	*dbm = (int)txpwr / 4;
	return 0;
}

static int whc_host_set_power_mgmt(struct wiphy *wiphy, struct net_device *ndev, bool enabled, int timeout)
{
	u8 is_mp = 0;
	dev_dbg(global_idev.pwhc_dev, "%s: enable = %d, timeout = %d", __func__, enabled, timeout);

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	/* A timeout value of -1 allows the driver to adjust the dynamic ps timeout value. Power save 2s timeout. */
	whc_host_set_lps_enable(enabled);
	return 0;
}

#if (KERNEL_VERSION(6, 14, 0) <= LINUX_VERSION_CODE)
static int whc_host_set_monitor_channel(struct wiphy *wiphy, struct net_device *dev, struct cfg80211_chan_def *chandef)
#else
static int whc_host_set_monitor_channel(struct wiphy *wiphy, struct cfg80211_chan_def *chandef)
#endif
{
	int ret = 0;
	int ch = 0;
	u8 is_mp = 0;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s, channel %d", __func__, chandef->center_freq1);

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	ch = rtw_freq2ch(chandef->center_freq1);
	ret = whc_host_set_channel(0, ch);
	if (ret < 0) {
		dev_err(global_idev.pwhc_dev, "[whc] set channel failed(%d).", ret);
		return ret;
	}

	return ret;
}

static int whc_host_get_channel_ops(struct wiphy *wiphy,
									struct wireless_dev *wdev,
#if (KERNEL_VERSION(5, 19, 2) <= LINUX_VERSION_CODE)
									unsigned int link_id,
#endif
									struct cfg80211_chan_def *chandef)
{
	u32 wlan_idx = 0;
	struct net_device *pnetdev = NULL;
	struct ieee80211_channel *chan = NULL;
	struct rtw_wifi_setting *setting_vir = NULL;
	dma_addr_t setting_phy;
	int freq = 0;
	int ret = 0;
	u8 is_mp = 0;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	pnetdev = wdev_to_ndev(wdev);
	if (!pnetdev || !netif_running(pnetdev)) {
		return -EPERM;
	}

#ifdef CONFIG_P2P
	if (wdev == global_idev.p2p_global.pd_pwdev) {/*P2P Device intf not have ndev, wlanidx need fetch from other way*/
		wlan_idx = global_idev.p2p_global.pd_wlan_idx;
	} else
#endif
		if (pnetdev) {
			wlan_idx = rtw_netdev_idx(pnetdev);
		} else {
			dev_err(global_idev.pwhc_dev, "[whc]: %s, cannot find wlan idx.", __func__);
			return -EINVAL;
		}

	setting_vir = rtw_malloc(sizeof(struct rtw_wifi_setting), &setting_phy);
	if (!setting_vir) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}

	ret = whc_host_get_setting(wlan_idx, setting_phy);

	if (ret < 0) {
		dev_dbg(global_idev.pwhc_dev, "[whc]: %s, get channel failed(%d).", __func__, ret);
		goto exit;
	}

	freq = rtw_ch2freq(setting_vir->channel);
	chan = ieee80211_get_channel(wiphy, freq);
	if (!chan) {
		dev_err(global_idev.pwhc_dev, "[whc]: %s, ieee80211_get_channel failed.", __func__);
		ret = -EINVAL;
		goto exit;
	}

	memset(chandef, 0, sizeof(struct cfg80211_chan_def));
	chandef->width = NL80211_CHAN_WIDTH_20;
	chandef->center_freq1 = freq;
	chandef->chan = chan;

exit:
	rtw_mfree(sizeof(struct rtw_wifi_setting), setting_vir, setting_phy);
	return ret;
}

static int whc_host_external_auth_status(struct wiphy *wiphy, struct net_device *dev, struct cfg80211_external_auth_params *params)
{
	u8 is_mp = 0;

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

	if (rtw_netdev_idx(dev) == 0) {
		dev_dbg(global_idev.pwhc_dev, "[STA]: %s: auth_status=%d\n", __func__, params->status);
		/* interface change later. */
		if (params->status == WLAN_STATUS_SUCCESS) {
			whc_host_sae_status_indicate(rtw_netdev_idx(dev), params->status, NULL);
		}
	} else {
		dev_dbg(global_idev.pwhc_dev, "[SoftAP]: %s: auth_status=%d\n", __func__, params->status);
		/* SoftAP is supposed to go into this interface instead of private one. */
		whc_host_sae_status_indicate(rtw_netdev_idx(dev), params->status, params->bssid);
	}

	return 0;
}

#ifdef CONFIG_SUPPLICANT_SME
static int whc_sme_host_auth(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_auth_request *req)
{
	struct sme_priv_t *sme_priv = &global_idev.sme_priv;
	struct rtw_sme_auth_info *data = NULL;
	dma_addr_t data_phy;
	const u8 *auth_data;
	size_t auth_data_len;
	size_t data_len;
	int ie_len = 0;
	u8 *pie = NULL;

	dev_dbg(global_idev.pwhc_dev, "%s(): auth_type=%d\n", __FUNCTION__, req->auth_type);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 10, 0)
	auth_data = req->auth_data;
	auth_data_len = req->auth_data_len;
#else
	auth_data = req->sae_data;
	auth_data_len = req->sae_data_len;
#endif

	data_len = sizeof(*data) + auth_data_len + req->ie_len;
	data = (struct rtw_sme_auth_info *)rtw_malloc(data_len, &data_phy);
	if (data == NULL) {
		return 0;
	}

	switch (req->auth_type) {
	case NL80211_AUTHTYPE_OPEN_SYSTEM:
		data->auth_alg = WLAN_AUTH_OPEN;
		break;
	case NL80211_AUTHTYPE_SHARED_KEY:
		data->auth_alg = WLAN_AUTH_SHARED_KEY;
		break;
	case NL80211_AUTHTYPE_SAE:
		data->auth_alg = WLAN_AUTH_SAE;
		break;
	case NL80211_AUTHTYPE_FT:
		data->auth_alg = WLAN_AUTH_FT;
		break;
	default:
		/*
		 * TODO: handle the following:
		 *    NL80211_AUTHTYPE_NETWORK_EAP
		 */
		ret = -EFAULT;
		goto exit;
	}

	data->tx_chan = (u8)ieee80211_frequency_to_channel(req->bss->channel->center_freq);
	memcpy(data->bssid, req->bss->bssid, ETH_ALEN);

	if (req->key && req->key_len) {
		data->key_len = req->key_len;
		data->key_index = req->key_idx;
		memcpy(data->key, req->key, req->key_len);
	}

	/* backup auth_type for assoc */
	sme_priv->auth_type = req->auth_type;

	if (req->key && req->key_len) {
		/* backup wep key for assoc */
		sme_priv->wep_key_idx = req->key_idx;
		sme_priv->wep_key_len = req->key_len;
		memcpy(sme_priv->wep_key, req->key, req->key_len);
	} else {
		/* clear wep key */
		sme_priv->wep_key_idx = 0;
		sme_priv->wep_key_len = 0;
		memset(sme_priv->wep_key, 0, 13);
	}

	if (auth_data_len >= 4) {
		if (req->auth_type == NL80211_AUTHTYPE_SAE) {
			u16 *pos = (u16 *)auth_data;

			data->sae_trans = le16_to_cpu(pos[0]);
			data->sae_status = le16_to_cpu(pos[1]);
		}

		/* auth_data contains the authentication frame body (non-IE and IE data), excluding the
			Authentication algorithm number, i.e., starting at the Authentication transaction
			sequence number field.*/
		memcpy(data->data, auth_data + 4, auth_data_len - 4);
		data->data_len += auth_data_len - 4;
	}

	if (req->ie && req->ie_len) {
		memcpy(&data->data[data->data_len], req->ie, req->ie_len);
		data->data_len += req->ie_len;
	}

	/* get rssi, capability */
	data->rssi = req->bss->signal;
	data->capability = req->bss->capability;

	/* get ht_info */
	if (req->bss->beacon_ies && req->bss->beacon_ies->len) {
		pie = rtw_get_ie(req->bss->beacon_ies->data, WLAN_EID_HT_OPERATION, &ie_len, req->bss->beacon_ies->len);
	}

	if ((pie == NULL || ie_len == 0) && req->bss->proberesp_ies && req->bss->proberesp_ies->len) {
		pie = rtw_get_ie(req->bss->proberesp_ies->data, WLAN_EID_HT_OPERATION, &ie_len, req->bss->proberesp_ies->len);
	}

	if (pie && ie_len) {
		memcpy(data->ht_info, pie + 2, *(pie + 1));
	}

	whc_host_sme_auth(data_phy);

exit:
	rtw_mfree(data_len, (void *)data, data_phy);

	return 0;
}

static int whc_sme_host_assoc(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_assoc_request *req)
{
	struct sme_priv_t *sme_priv = &global_idev.sme_priv;
	struct cfg80211_connect_params *conn_param;
	u32 rsn_len = 0, wpa_len = 0;
	int ssid_len = 0;
	const u8 *ssid = NULL, *rsn = NULL, *wpa = NULL;
	u8 wpa_rsn_exist = 0;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0))
	struct cfg80211_assoc_failure *passocfail_data;
#endif


	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	conn_param = (struct cfg80211_connect_params *)kzalloc(sizeof(*conn_param), GFP_KERNEL);
	if (conn_param == NULL) {
		return -EFAULT;
	}

	/* prepare for translate */
	if (req->bss->proberesp_ies && req->bss->proberesp_ies->len) {
		ssid = rtw_get_ie(req->bss->proberesp_ies->data, WLAN_EID_SSID, &ssid_len, req->bss->proberesp_ies->len);
	}
	if ((ssid == NULL || ssid_len == 0) && req->bss->beacon_ies && req->bss->beacon_ies->len) {
		ssid = rtw_get_ie(req->bss->beacon_ies->data, WLAN_EID_SSID, &ssid_len, req->bss->beacon_ies->len);
	}

	if (ssid == NULL) {
		dev_dbg(global_idev.pwhc_dev, "%s: no ssid found\n", __func__);
		kfree(conn_param);
		return -EFAULT;
	} else {
		/* skip element_id and size */
		ssid += 2;
	}

	dev_dbg(global_idev.pwhc_dev, "%s: parsed ssid=%s, ssid_len=%d, wpa versions=%d\n", __func__,
			ssid, ssid_len, req->crypto.wpa_versions);

	/* translate */
	conn_param->channel = req->bss->channel;
	conn_param->bssid = req->bss->bssid;
	conn_param->ssid = ssid;
	conn_param->ssid_len = ssid_len;
	conn_param->auth_type = sme_priv->auth_type;	/* used by whc_host_connect_ops() */
	conn_param->ie = req->ie;
	conn_param->ie_len = req->ie_len;
	conn_param->privacy = 0;						/* don't care */
	conn_param->mfp = NL80211_MFP_NO;				/* don't care */
	conn_param->crypto = req->crypto;
	conn_param->key = sme_priv->wep_key;			/* WEP key for shared key authentication */
	conn_param->key_len = sme_priv->wep_key_len;	/* length of WEP key for shared key authentication */
	conn_param->key_idx = sme_priv->wep_key_idx;	/* index of WEP key for shared key authentication */
	conn_param->flags = 0;							/* don't care */
	conn_param->bg_scan_period = 0;					/* don't care */
	conn_param->ht_capa = req->ht_capa;
	conn_param->ht_capa_mask = req->ht_capa_mask;
	conn_param->vht_capa = req->vht_capa;
	conn_param->vht_capa_mask = req->vht_capa_mask;
	conn_param->prev_bssid = req->prev_bssid;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 6, 0)
	conn_param->pbss = 0;		/* don't care */
#endif

	if (conn_param->crypto.n_ciphers_pairwise == 0 &&
		conn_param->crypto.wpa_versions != 0) {
		dev_dbg(global_idev.pwhc_dev, "%s(): target is open, but trying to connect with wpa,"
				"set wpa_versions to 0\n", __FUNCTION__);
		conn_param->crypto.wpa_versions = 0;
	}

	if (sme_priv->cfg80211_assoc_bss) {
		/* there's an ongoing assoc req, finish it */
		dev_dbg(global_idev.pwhc_dev, "%s(): free existing assoc\n", __FUNCTION__);

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 0, 0))
		passocfail_data = (struct cfg80211_assoc_failure *)kzalloc(sizeof(struct cfg80211_assoc_failure), GFP_KERNEL);
		passocfail_data->bss[0] = sme_priv->cfg80211_assoc_bss;
		passocfail_data->timeout = 1;

		cfg80211_assoc_failure(ndev, passocfail_data);
		kfree(passocfail_data);
#else
		cfg80211_assoc_timeout(ndev, sme_priv->cfg80211_assoc_bss);
#endif
		sme_priv->cfg80211_assoc_bss = NULL;
	}
	sme_priv->cfg80211_assoc_bss = req->bss;

	/* check if rsn/wpa IE exist */
	if (req->bss->beacon_ies && req->bss->beacon_ies->len) {
		rsn = rtw_get_wpa2_ie((u8 *)(req->bss->beacon_ies->data), &rsn_len, req->bss->beacon_ies->len);
		wpa = rtw_get_wpa_ie((u8 *)(req->bss->beacon_ies->data), &wpa_len, req->bss->beacon_ies->len);
	}
	if (req->bss->proberesp_ies && req->bss->proberesp_ies->len) {
		if (rsn == NULL || rsn_len == 0) {
			rsn = rtw_get_wpa2_ie((u8 *)(req->bss->proberesp_ies->data), &rsn_len, req->bss->proberesp_ies->len);
		}
		if (wpa == NULL || wpa_len == 0) {
			wpa = rtw_get_wpa_ie((u8 *)(req->bss->proberesp_ies->data), &wpa_len, req->bss->proberesp_ies->len);
		}
	}

	if (rsn && rsn_len) {
		wpa_rsn_exist = ENCRYP_PROTOCOL_WPA2;
	}

	if (wpa && wpa_len) {
		if (wpa_rsn_exist == ENCRYP_PROTOCOL_WPA2) {
			wpa_rsn_exist = ENCRYP_PROTOCOL_WPA_WPA2;
		} else {
			wpa_rsn_exist = ENCRYP_PROTOCOL_WPA;
		}
	}

	whc_host_sme_set_assocreq_ie((u8 *)(req->ie), req->ie_len, wpa_rsn_exist);

	/*
	 * Here we are going all the way down to
	 * rtw_select_and_join_from_scanned_queue(). Note that rtw_joinbss_cmd()
	 * can't be called directly here because there are I/O operations there and
	 * doing I/O in the context of this function can cause BUG: scheduling while
	 * atomic.
	 */
	if (whc_host_connect_ops(wiphy, ndev, conn_param) < 0) {
		dev_dbg(global_idev.pwhc_dev, "%s(): assoc failed\n", __FUNCTION__);
		kfree(conn_param);
		return -1;
	}

	if (conn_param) {
		kfree(conn_param);
	}

	return 0;
}

static int whc_sme_host_deauth(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_deauth_request *req)
{
	struct sme_priv_t *sme_priv = &global_idev.sme_priv;

	if ((global_idev.mlme_priv.rtw_join_status <= RTW_JOINSTATUS_UNKNOWN) ||
		(global_idev.mlme_priv.rtw_join_status > RTW_JOINSTATUS_SUCCESS)) {
		return 0;
	}

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	sme_priv->deauth_from_wpas = 1;

	sme_priv->deauth_ies = (u8 *)req->ie;
	sme_priv->deauth_ie_len = req->ie_len;

	whc_host_disconnect_ops(wiphy, ndev, req->reason_code);

	sme_priv->deauth_ies = NULL;
	sme_priv->deauth_ie_len = 0;

	sme_priv->deauth_from_wpas = 0;

	return 0;
}

static int whc_sme_host_disassoc(struct wiphy *wiphy, struct net_device *ndev, struct cfg80211_disassoc_request *req)
{
	struct sme_priv_t *sme_priv = &global_idev.sme_priv;

	if ((global_idev.mlme_priv.rtw_join_status <= RTW_JOINSTATUS_UNKNOWN) ||
		(global_idev.mlme_priv.rtw_join_status > RTW_JOINSTATUS_SUCCESS)) {
		return 0;
	}

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	sme_priv->deauth_ies = (u8 *)req->ie;
	sme_priv->deauth_ie_len = req->ie_len;

	whc_host_disconnect_ops(wiphy, ndev, req->reason_code);

	sme_priv->deauth_ies = NULL;
	sme_priv->deauth_ie_len = 0;

	return 0;
}
#endif	/* CONFIG_SUPPLICANT_SME */

static s32 whc_host_remain_on_channel(struct wiphy *wiphy, struct wireless_dev *wdev, struct ieee80211_channel *channel, unsigned int duration,
									  u64 *cookie)
{
#ifdef CONFIG_P2P
	int ret = 0;
	u32 wlan_idx = 0;
	struct net_device *pnetdev = NULL;
	u8 *buf = NULL, *ptr = NULL;
	size_t size = sizeof(struct rtw_scan_param);
	struct rtw_scan_param *scan_param = NULL;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	size += channel ?  1 : 0;
	ptr = buf = kmalloc(size, GFP_KERNEL);
	if (!buf) {
		dev_dbg(global_idev.pwhc_dev, "%s: malloc failed.", __func__);
		return -ENOMEM;
	}

	pnetdev = wdev_to_ndev(wdev);
	if (wdev == global_idev.p2p_global.pd_pwdev) {
		wlan_idx = global_idev.p2p_global.pd_wlan_idx;
	} else if (pnetdev) {
		wlan_idx = rtw_netdev_idx(pnetdev);
	} else {
		ret = -EINVAL;
		goto exit;
	}

	whc_host_scan_abort();

	scan_param = (struct rtw_scan_param *)ptr;
	ptr += sizeof(struct rtw_scan_param);
	memset(scan_param, 0, sizeof(struct rtw_scan_param));
	/* Add fake callback to inform rots give scan indicate when scan done. */
	scan_param->scan_user_callback = (s32(*)(u32,  void *))0xffffffff;
	scan_param->ssid = NULL;
	scan_param->options = RTW_SCAN_PASSIVE;
	scan_param->chan_scan_time.passive_scan_time = duration;
	scan_param->scan_user_data = (void *)(uintptr_t)whc_host_p2p_get_wdex_idx(wdev); /*for later cfg80211 indicate*/
	if (wlan_idx == 1) {
		scan_param->options |= RTW_SCAN_WITH_PORT1;
	}

	if (channel) {
		*ptr = channel->hw_value;
		scan_param->channel_list_num = 1;
		scan_param->channel_list = (unsigned char *)ptr;
	}

	global_idev.p2p_global.roch_onging = 1;
	global_idev.p2p_global.roch_duration = duration;
	memcpy(&global_idev.p2p_global.roch, channel, sizeof(struct ieee80211_channel));
	global_idev.p2p_global.roch_cookie++;
	*cookie = global_idev.p2p_global.roch_cookie;

	if (global_idev.p2p_global.p2p_role == P2P_ROLE_DISABLE) { /* enable P2P role first */
		global_idev.p2p_global.p2p_role = P2P_ROLE_DEVICE;
		whc_host_set_p2p_role(P2P_ROLE_DEVICE);
	}

	whc_host_set_p2p_remain_on_ch(wlan_idx, 1);
	ret = whc_host_scan(scan_param, 0, 0);
	if (ret < 0) {
		return -EBUSY;
	}

	if (buf) {
		kfree(buf);
	}

exit:
	return ret;
#else
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	return 0;
#endif

}

static s32 whc_host_cancel_remain_on_channel(struct wiphy *wiphy, struct wireless_dev *wdev, u64 cookie)
{
#ifdef CONFIG_P2P
	if (global_idev.p2p_global.roch_onging) {
		whc_host_scan_abort();
	}
	return 0;
#else
	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);
	return 0;
#endif
}

static int whc_host_mgmt_tx(struct wiphy *wiphy, struct wireless_dev *wdev, struct cfg80211_mgmt_tx_params *params, u64 *cookie)
{
	struct net_device *ndev = wdev_to_ndev(wdev);
	u8 wlan_idx = 0;
	struct ieee80211_channel *chan = params->chan;
	const u8 *buf = params->buf;
	size_t len = params->len;
	int ret = 0;
	bool ack = true;
	u8 tx_ch = 0;
	u8 frame_styp;
	static u32 mgmt_tx_cookie = 0;
	u8 need_wait_ack = 0;
	u8 is_mp = 0;

	dev_dbg(global_idev.pwhc_dev, "[whc]: %s", __func__);

	whc_host_dev_driver_is_mp(&is_mp);
	if (is_mp == 1) {
		return -EPERM;
	}

#ifdef CONFIG_P2P
	if (wdev == global_idev.p2p_global.pd_pwdev) {/*P2P Device intf not have ndev, wlanidx need fetch from other way*/
		wlan_idx = global_idev.p2p_global.pd_wlan_idx;
	} else
#endif
		if (ndev) {
			wlan_idx = rtw_netdev_idx(ndev);
		}

	if (chan != NULL) {
		tx_ch = (u8)ieee80211_frequency_to_channel(chan->center_freq);
	}

	/* cookie generation */
	*cookie = mgmt_tx_cookie++;

	/* indicate ack before issue frame to avoid racing with rsp frame */
	cfg80211_mgmt_tx_status(wdev, *cookie, buf, len, ack, GFP_KERNEL);
	frame_styp = le16_to_cpu(((struct rtw_ieee80211_hdr_3addr *)buf)->frame_ctl) & IEEE80211_FCTL_STYPE;

	if (frame_styp == IEEE80211_STYPE_AUTH) {
		struct ieee80211_mgmt *auth = (struct ieee80211_mgmt *)buf;
		u16 auth_alg = le16_to_cpu(auth->u.auth.auth_alg);

		dev_dbg(global_idev.pwhc_dev, "wpa_s tx auth\n");
		//dev_dbg(global_idev.pwhc_dev, "tx_ch=%d, no_cck=%u, da="MAC_FMT"\n", tx_ch, no_cck, MAC_ARG(GetAddr1Ptr(buf)));
		if (auth_alg == WLAN_AUTH_SAE && le16_to_cpu(auth->u.auth.auth_transaction) == 1) {
			whc_host_external_auth_start(wlan_idx);
		}
		goto dump;
	} else if (frame_styp == IEEE80211_STYPE_ACTION) {
		dev_dbg(global_idev.pwhc_dev, "issue action.\n");
		goto dump;
	}
#ifdef CONFIG_P2P
	else if (frame_styp == IEEE80211_STYPE_PROBE_RESP) {
		goto dump;
	}
#endif
	else {
		/* deauth etc */
		dev_dbg(global_idev.pwhc_dev, "mgmt tx frame_type:0x%x\n", frame_styp);
	}
dump:
#ifdef CONFIG_P2P
	if (params->dont_wait_for_ack == 0) {
		need_wait_ack = 1;
	}
#endif

	//print_hex_dump_bytes("auth frame: ", DUMP_PREFIX_NONE, buf, len);

	/*ignore tx_ch/ no_cck/ wait_ack temporary*/
	whc_host_tx_mgnt(wlan_idx, buf, len, need_wait_ack);

	return ret;
}

#if (LINUX_VERSION_CODE < KERNEL_VERSION(5, 8, 0))
void whc_host_mgmt_frame_register(struct wiphy *wiphy, struct wireless_dev *wdev, u16 frame_type, bool reg)
{
	//dev_dbg(global_idev.pwhc_dev, "[whc]: %s reg = %d", __func__, reg);
#ifdef CONFIG_P2P
	int p2p_idx = -1;
	if (wdev->iftype == NL80211_IFTYPE_P2P_DEVICE) {
		p2p_idx = 0;
	} else if (wdev->iftype == NL80211_IFTYPE_P2P_CLIENT) {
		p2p_idx = 1;
	} else if (wdev->iftype == NL80211_IFTYPE_P2P_GO) {
		p2p_idx = 2;
	}

	if ((p2p_idx >= 0) && (frame_type == IEEE80211_STYPE_PROBE_REQ || frame_type == IEEE80211_STYPE_ACTION)) {
		if (reg > 0) {
			global_idev.p2p_global.mgmt_register[p2p_idx] |= BIT(frame_type >> 4);
		} else {
			global_idev.p2p_global.mgmt_register[p2p_idx] &= ~(BIT(frame_type >> 4));
		}
	}
#endif
}
#else
static void whc_host_update_mgmt_frame_register(struct wiphy *wiphy, struct wireless_dev *wdev, struct mgmt_frame_regs *upd)
{
#ifdef CONFIG_P2P
	u16 frame_type_mask = 0;
	int p2p_idx = -1;

	if (wdev->iftype == NL80211_IFTYPE_P2P_DEVICE) {
		p2p_idx = 0;
	} else if (wdev->iftype == NL80211_IFTYPE_P2P_CLIENT) {
		p2p_idx = 1;
	} else if (wdev->iftype == NL80211_IFTYPE_P2P_GO) {
		p2p_idx = 2;
	}

	frame_type_mask = (u16)(upd->interface_stypes & (BIT(IEEE80211_STYPE_PROBE_REQ >> 4) | BIT(IEEE80211_STYPE_ACTION >> 4)));
	if ((p2p_idx >= 0) && (global_idev.p2p_global.mgmt_register[p2p_idx] != frame_type_mask)) {
		global_idev.p2p_global.mgmt_register[p2p_idx] = frame_type_mask;
	}
#endif
}
#endif

void whc_host_ops_sta_init(void)
{
	struct cfg80211_ops *ops = &global_idev.rtw_cfg80211_ops;

	ops->change_virtual_intf = whc_host_ops_change_iface;
	ops->get_station = whc_host_ops_get_station;
	ops->scan = whc_host_scan_ops;
	ops->abort_scan = whc_host_abort_scan;
	ops->set_wiphy_params = whc_host_set_wiphy_params;
	ops->connect = whc_host_connect_ops;
	ops->disconnect = whc_host_disconnect_ops;
	ops->join_ibss = whc_host_join_ibss;
	ops->leave_ibss = whc_host_leave_ibss;
	ops->set_tx_power = whc_host_set_txpower;
	ops->get_tx_power = whc_host_get_txpower_ops;
	ops->set_power_mgmt = whc_host_set_power_mgmt;
	ops->set_monitor_channel = whc_host_set_monitor_channel;
	ops->get_channel = whc_host_get_channel_ops;
	ops->remain_on_channel = whc_host_remain_on_channel;
	ops->cancel_remain_on_channel = whc_host_cancel_remain_on_channel;
	ops->mgmt_tx = whc_host_mgmt_tx;
#if (LINUX_VERSION_CODE < KERNEL_VERSION(5, 8, 0))
	ops->mgmt_frame_register = whc_host_mgmt_frame_register;
#else
	ops->update_mgmt_frame_registrations = whc_host_update_mgmt_frame_register;
#endif
	ops->external_auth = whc_host_external_auth_status;
#ifdef CONFIG_SUPPLICANT_SME
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(2, 6, 32))
	ops->auth = whc_sme_host_auth;
	ops->deauth = whc_sme_host_deauth;
	ops->assoc = whc_sme_host_assoc;
	ops->disassoc = whc_sme_host_disassoc;
#endif
#endif	/* CONFIG_SUPPLICANT_SME */
#ifdef CONFIG_IEEE80211R
	ops->update_ft_ies = whc_host_update_ft_ies;
#endif
}
