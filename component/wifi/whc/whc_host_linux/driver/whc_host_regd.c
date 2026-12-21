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

/* in ameba_wifi_country_code_table_usrcfg.c */
extern const struct rtw_country_code_table country_code_table[];

/* regd sent to device, saved by whc_host_set_regd */
static struct rtw_regd_info regd_table;

/* Build cfg80211 regd from the channel bitmaps of info: adjacent channels with the same flags in one channel group
 * are merged into one rule, passive channel is NO_IR, channel in dfs_band is DFS. Caller frees it. */
static struct ieee80211_regdomain *whc_host_gen_ieee80211_regd(struct rtw_regd_info *info)
{
	static const u8 base_ch[CHANNEL_GROUP_NUM] = {0, 36, 100, 149};
	struct ieee80211_regdomain *regd;
	struct ieee80211_reg_rule *rule;
	u32 n_rules = 0, flags, freq, start = 0, dfs;
	int i, bit;
	u8 ch;

	for (i = 0; i < CHANNEL_GROUP_NUM; i++) {
		n_rules += hweight16(info->chan_bitmap[i]);
	}
	if (!n_rules) {
		dev_err(global_idev.pwhc_dev, "%s: no channel\n", __func__);
		return NULL;
	}
	regd = kzalloc(sizeof(*regd) + n_rules * sizeof(struct ieee80211_reg_rule), GFP_KERNEL);
	if (!regd) {
		return NULL;
	}

	memcpy(regd->alpha2, info->country_code, 2);

	for (i = 0; i < CHANNEL_GROUP_NUM; i++) {
		rule = NULL;
		for (bit = 0; bit < 16; bit++) {
			if (!(info->chan_bitmap[i] & BIT(bit))) {
				rule = NULL;
				continue;
			}
			if (i == CHANNEL_GROUP_2G) {
				ch = bit;
				freq = (ch == 14) ? 2484 : (2407 + 5 * ch);
			} else {
				ch = base_ch[i] + (bit << 2);
				freq = 5000 + 5 * ch;
			}
			dfs = (ch >= 52 && ch <= 64) ? DFS_5G_BAND2 : (ch >= 100 && ch <= 144) ? DFS_5G_BAND3 : (ch >= 149 && ch <= 177) ? DFS_5G_BAND4 : 0;
			flags = (info->passive_bitmap[i] & BIT(bit)) ? NL80211_RRF_NO_IR : 0;
			flags |= (info->dfs_band & dfs) ? NL80211_RRF_DFS : 0;

			if (!rule || rule->flags != flags) {
				rule = &regd->reg_rules[regd->n_reg_rules++];
				start = freq - 10;
				rule->freq_range.start_freq_khz = MHZ_TO_KHZ(start);
				rule->power_rule.max_eirp = DBM_TO_MBM((i == CHANNEL_GROUP_2G) ? 20 : 30);
				rule->flags = flags;
			}
			rule->freq_range.end_freq_khz = MHZ_TO_KHZ(freq + 10);
			rule->freq_range.max_bandwidth_khz = MHZ_TO_KHZ((freq + 10 - start >= 40) ? 40 : 20);
		}
	}

	return regd;
}

/* Declare DFS_OFFLOAD only when the device really runs DFS master for the current country (the device
 * decides: enable + supported country). Otherwise cfg80211/hostapd keep refusing to beacon on DFS channels. */
static void whc_host_regd_set_dfs_offload(struct wiphy *wiphy)
{
	u8 dfs_master = 0;

	whc_host_get_dfs_master(&dfs_master);
	if (dfs_master) {
		wiphy_ext_feature_set(wiphy, NL80211_EXT_FEATURE_DFS_OFFLOAD);
	} else {
		wiphy->ext_features[NL80211_EXT_FEATURE_DFS_OFFLOAD / 8] &= ~BIT(NL80211_EXT_FEATURE_DFS_OFFLOAD % 8);
	}
}

void whc_host_save_regd_info(struct rtw_regd_info *info)
{
	memcpy(&regd_table, info, sizeof(regd_table));
}

bool whc_host_get_regd_info_from_cc_table(u8 *country_code, struct rtw_regd_info *info)
{
	const struct channel_set_bitmap_with_size *set5g;
	u8 i, j, index_2g, index_5g;

	if (!country_code || !info) {
		return false;
	}

	for (i = 0; i < country_code_table_num; i++) {
		if (country_code_table[i].char2[0] == country_code[0] && country_code_table[i].char2[1] == country_code[1]) {
			index_2g = country_code_table[i].index_2g;
			index_5g = country_code_table[i].index_5g;
			info->pwr_lmt = country_code_table[i].pwr_lmt;
			goto found;
		}
	}

	for (i = 0; i < country_code_table_common_num; i++) {
		for (j = 0; j < country_code_table_common[i].num; j++) {
			if (country_code_table_common[i].country_table[j].char2[0] == country_code[0] && country_code_table_common[i].country_table[j].char2[1] == country_code[1]) {
				index_2g = country_code_table_common[i].index_2g;
				index_5g = country_code_table_common[i].index_5g;
				info->pwr_lmt = country_code_table_common[i].pwr_lmt;
				goto found;
			}
		}
	}

	return false;

found:
	info->country_code[0] = country_code[0];
	info->country_code[1] = country_code[1];
	/* fill dfs_band and channel bitmaps by 2G/5G channel set index */
	info->dfs_band = rtw_chan_set_dfsflag_5g[index_5g];
	info->chan_bitmap[CHANNEL_GROUP_2G] = RTW_ChanSetBitmap2G[index_2g].set.chan_bitmap;
	info->passive_bitmap[CHANNEL_GROUP_2G] = RTW_ChanSetBitmap2G[index_2g].set.passive_bitmap;
	set5g = RTW_ChanSetBitmap5G[index_5g];
	for (i = 0; i < 3; i++) {
		info->chan_bitmap[CHANNEL_GROUP_5G_LOW + i] = set5g[i].set.chan_bitmap;
		info->passive_bitmap[CHANNEL_GROUP_5G_LOW + i] = set5g[i].set.passive_bitmap;
	}
	return true;
}

/* country table is on host: look up and send the result to device */
int whc_host_set_regd_info_from_country_code(char *cc)
{
	struct rtw_regd_info info = {0};

	if (!cc || !cc[0] || !cc[1]) {
		return -EINVAL;
	}

	info.country_code[0] = toupper(cc[0]);
	info.country_code[1] = toupper(cc[1]);
	if (!whc_host_get_regd_info_from_cc_table(info.country_code, &info)) {
		dev_err(global_idev.pwhc_dev, "%s: country %c%c invalid\n", __func__, cc[0], cc[1]);
		return -EINVAL;
	}

	return whc_host_set_regd(&info);
}

/* call before every wifi on, device applies it in wifi_on. Priority: user country > efuse country > WW */
void whc_host_set_regd_info_from_config(void)
{
	struct rtw_efuse_regd efuse;
	u8 *cc = global_idev.wifi_user_config.country_code;

	if (!cc[0] || !cc[1]) {
		memset(&efuse, 0xff, sizeof(efuse));
		whc_host_get_efuse_regd(&efuse);
		cc = efuse.country_code;
	}

	if (whc_host_set_country_code((char *)cc) == -EINVAL) {
		/* use WW */
		whc_host_set_country_code("00");
	}
}

/* reg_notifier and 11d */
static void whc_host_set_regd_info_and_sync_wiphy(struct wiphy *wiphy, u8 *country)
{
	int ret = 0;
	struct ieee80211_regdomain *regd = NULL;

	if (whc_host_set_regd_info_from_country_code((char *)country) != 0) {
		dev_err(global_idev.pwhc_dev, "%s set country %c%c failed\n", __func__, country[0], country[1]);
		return;
	}

	/* regd_table is saved by whc_host_set_regd */
	regd = whc_host_gen_ieee80211_regd(&regd_table);
	if (!regd) {
		return;
	}
	whc_host_regd_set_dfs_offload(wiphy);

	/* async version, no RTNL needed: 11d runs it in IPC atomic_work, which is flushed under RTNL by whc_host_promisc_stop */
	ret = regulatory_set_wiphy_regd(wiphy, regd);
	if (ret != 0) {
		dev_err(global_idev.pwhc_dev, "%s regulatory_set_wiphy_regd return %d\n", __func__, ret);
	}
	kfree(regd);
}

/* 11d country from AP, requested by device, country is by value in param_buf[0] */
void whc_host_update_regd_info_from_11d_country(u32 *param_buf)
{
	whc_host_set_regd_info_and_sync_wiphy(global_idev.pwiphy_global, (u8 *)param_buf);
}

void whc_host_regd_notifier(struct wiphy *wiphy, struct regulatory_request *request)
{
	switch (request->initiator) {
	case NL80211_REGDOM_SET_BY_USER:
	case NL80211_REGDOM_SET_BY_DRIVER:
	case NL80211_REGDOM_SET_BY_CORE:
	case NL80211_REGDOM_SET_BY_COUNTRY_IE:
		whc_host_set_regd_info_and_sync_wiphy(wiphy, request->alpha2);
		break;
	default:
		/* do nothing */
		break;
	}

	return;
}

int whc_host_regd_register(void)
{
	struct wiphy *wiphy = global_idev.pwiphy_global;
	struct ieee80211_regdomain *regd = NULL;
	int ret = 0;

	/* regd_table is sent by whc_host_set_regd_info_from_config before wifi on */
	regd = whc_host_gen_ieee80211_regd(&regd_table);
	if (!regd) {
		return -EINVAL;
	}
	dev_info(global_idev.pwhc_dev, "country: %c%c\n", regd->alpha2[0], regd->alpha2[1]);

	wiphy->regulatory_flags |= REGULATORY_WIPHY_SELF_MANAGED;
	wiphy->regulatory_flags &= ~REGULATORY_CUSTOM_REG;
	wiphy->regulatory_flags &= ~REGULATORY_STRICT_REG;
	wiphy->regulatory_flags &= ~REGULATORY_COUNTRY_IE_FOLLOW_POWER;
	wiphy->regulatory_flags &= ~REGULATORY_COUNTRY_IE_IGNORE;

	/* device does CAC/radar detection: without DFS_OFFLOAD cfg80211 refuses to beacon on DFS channels,
	 * and hostapd would run CAC itself */
	whc_host_regd_set_dfs_offload(wiphy);

	rtnl_lock();
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 12, 0))
	ret = regulatory_set_wiphy_regd_sync(wiphy, regd);
#else
	ret = regulatory_set_wiphy_regd_sync_rtnl(wiphy, regd);
#endif
	rtnl_unlock();

	if (ret != 0) {
		dev_err(global_idev.pwhc_dev, "%s regulatory_set_wiphy_regd_sync_rtnl return %d\n", __func__, ret);
	}
	kfree(regd);

	/* reg_notifier calls whc_host_set_regd_info_and_sync_wiphy, which needs wifi on, so it is set here */
	wiphy->reg_notifier = whc_host_regd_notifier;

	return 0;
}
