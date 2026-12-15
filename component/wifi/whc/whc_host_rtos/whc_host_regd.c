/**
  ******************************************************************************
  * @file    whc_host_regd.c
  * @author
  * @version
  * @date
  * @brief   regulatory domain lookup on host, result is sent to device by SET_REGD
  ******************************************************************************
  * @attention
  *
  * This module is a confidential and proprietary property of RealTek and
  * possession or use of this module requires written permission of RealTek.
  *
  * Copyright(c) 2024, Realtek Semiconductor Corporation. All rights reserved.
  ******************************************************************************
  */

#include "rtw_inic_common.h"
#include "whc_host_regd.h"

/* in ameba_wifi_country_code_table_usrcfg.c */
extern const struct rtw_country_code_table country_code_table[];

#if defined(CONFIG_WHC_HOST)
/* regd sent to device, returned by wifi_get_regd_info */
static struct rtw_country_code_table regd_table;

#if defined(CONFIG_WHC_INTF_IPC)
s32 wifi_set_regd(struct rtw_regd_info *info)
{
	s32 ret;
	u32 param_buf[1];
	struct rtw_regd_info *buf = (struct rtw_regd_info *)rtos_mem_zmalloc(sizeof(struct rtw_regd_info));

	if (buf == NULL) {
		return -RTK_ERR_NOMEM;
	}
	memcpy(buf, info, sizeof(struct rtw_regd_info));
	DCache_CleanInvalidate((u32)buf, sizeof(struct rtw_regd_info));
	param_buf[0] = (u32)buf;
	ret = whc_ipc_host_api_message_send(WHC_API_WIFI_SET_REGD, param_buf, 1);
	rtos_mem_free((u8 *)buf);
	if (ret == RTK_SUCCESS) {
		memcpy(regd_table.char2, info->country_code, sizeof(regd_table.char2));
		regd_table.channel_plan = info->channel_plan;
		regd_table.pwr_lmt = info->pwr_lmt;
	}
	return ret;
}

/* device fills the buffer in place, efuse keeps its input if no reply */
void wifi_get_efuse_regd(struct rtw_efuse_regd *efuse)
{
	u32 param_buf[1];
	struct rtw_efuse_regd *buf = (struct rtw_efuse_regd *)rtos_mem_zmalloc(sizeof(struct rtw_efuse_regd));

	if (buf == NULL) {
		return;
	}
	memcpy(buf, efuse, sizeof(struct rtw_efuse_regd));
	DCache_CleanInvalidate((u32)buf, sizeof(struct rtw_efuse_regd));
	param_buf[0] = (u32)buf;
	whc_ipc_host_api_message_send(WHC_API_WIFI_GET_EFUSE_REGD, param_buf, 1);
	DCache_Invalidate((u32)buf, sizeof(struct rtw_efuse_regd));
	memcpy(efuse, buf, sizeof(struct rtw_efuse_regd));
	rtos_mem_free((u8 *)buf);
}
#else
s32 wifi_set_regd(struct rtw_regd_info *info)
{
	s32 ret = RTK_FAIL;

	whc_host_api_message_send(WHC_API_WIFI_SET_REGD, (u8 *)info, sizeof(struct rtw_regd_info), (u8 *)&ret, sizeof(ret));
	if (ret == RTK_SUCCESS) {
		memcpy(regd_table.char2, info->country_code, sizeof(regd_table.char2));
		regd_table.channel_plan = info->channel_plan;
		regd_table.pwr_lmt = info->pwr_lmt;
	}
	return ret;
}

void wifi_get_efuse_regd(struct rtw_efuse_regd *efuse)
{
	whc_host_api_message_send(WHC_API_WIFI_GET_EFUSE_REGD, NULL, 0, (u8 *)efuse, sizeof(struct rtw_efuse_regd));
}
#endif

s32 wifi_get_regd_info(struct rtw_country_code_table *pinfo)
{
	if (pinfo == NULL) {
		return RTK_FAIL;
	}
	memcpy(pinfo, &regd_table, sizeof(regd_table));
	return RTK_SUCCESS;
}

#else
/* 11d of single core and wpaod, same name as the device api that sends the request to host */
void whc_dev_update_regd_req(u8 *country_code)
{
	wifi_set_regd_info_from_country_code(country_code, 1);
}

#endif

/* wifi_set_countrycode of host, single core and wpaod; 11d (refresh_txpwr_11d = 1) */
s32 wifi_set_regd_info_from_country_code(u8 *cntcode, u8 refresh_txpwr_11d)
{
	struct rtw_regd_info info = {0};

	if (!cntcode || !cntcode[0] || !cntcode[1]) {
		return -RTK_ERR_BADARG;
	}

	for (int i = 0; i < 2; i++) {
		info.country_code[i] = (cntcode[i] >= 'a' && cntcode[i] <= 'z') ? (cntcode[i] - 'a' + 'A') : cntcode[i];
	}
	if (!wifi_get_regd_info_from_cc_table(info.country_code, &info)) {
		RTK_LOGS(TAG_WLAN_INIC, RTK_LOG_ERROR, "country code invalid\n");
		return -RTK_ERR_BADARG;
	}
	info.refresh_txpwr_11d = refresh_txpwr_11d;
	return wifi_set_regd(&info);
}

/* call before every WIFI_ON, device applies it in wifi_on. Priority: user country > efuse country > efuse chplan */
void wifi_set_regd_info_from_config(void)
{
	struct rtw_efuse_regd efuse;
	struct rtw_regd_info info = {0};
	u8 *cntcode = wifi_user_config.country_code;

	if (cntcode[0] == 0 || cntcode[1] == 0) {
		memset(&efuse, 0xff, sizeof(efuse));
		wifi_get_efuse_regd(&efuse);
		if (efuse.country_code[0] == 0xff || efuse.country_code[1] == 0xff) {
			memset(info.country_code, 0xff, sizeof(info.country_code));
			info.channel_plan = efuse.channel_plan;
			info.by_chplan = 1;
			wifi_get_chset_from_chplan(&info);
			wifi_set_regd(&info);
			return;
		}
		cntcode = efuse.country_code;
	}
	if (wifi_set_regd_info_from_country_code(cntcode, 0) == -RTK_ERR_BADARG) {
		/* use WW */
		memcpy(info.country_code, "00", sizeof(info.country_code));
		info.channel_plan = 0x17;
		info.pwr_lmt = TXPWR_LMT_WW;
		wifi_get_chset_from_chplan(&info);
		wifi_set_regd(&info);
	}
}

/* fill dfs_band and channel bitmaps by channel_plan, pwr_lmt also for by_chplan */
void wifi_get_chset_from_chplan(struct rtw_regd_info *info)
{
	const struct _RT_CHANNEL_PLAN_MAP *map;
	const struct channel_set_bitmap_with_size *set5g;

	if (info->channel_plan >= RT_CHANNEL_DOMAIN_MAX) {
		/* efuse not programmed */
		info->channel_plan = RT_CHANNEL_DOMAIN_WORLDWIDE;
	}
	map = &RTW_ChannelPlanMap[info->channel_plan];
	if (info->by_chplan) {
		info->pwr_lmt = map->PwrLmt;
	}
	info->dfs_band = rtw_channelplan_dfsflag_5g[map->Index5G];
	info->chan_bitmap[CHANNEL_GROUP_2G] = RTW_ChannelPlanBitmap2G[map->Index2G].set.chan_bitmap;
	info->passive_bitmap[CHANNEL_GROUP_2G] = RTW_ChannelPlanBitmap2G[map->Index2G].set.passive_bitmap;
	set5g = RTW_ChannelPlanBitmap5G[map->Index5G];
	for (int i = 0; i < 3; i++) {
		info->chan_bitmap[CHANNEL_GROUP_5G_LOW + i] = set5g[i].set.chan_bitmap;
		info->passive_bitmap[CHANNEL_GROUP_5G_LOW + i] = set5g[i].set.passive_bitmap;
	}
}

bool wifi_get_regd_info_from_cc_table(u8 *country_code, struct rtw_regd_info *info)
{
	u8 i, j;

	if (!country_code || !info) {
		return false;
	}

	for (i = 0; i < country_code_table_num; i++) {
		if (country_code_table[i].char2[0] == country_code[0] && country_code_table[i].char2[1] == country_code[1]) {
			info->channel_plan = country_code_table[i].channel_plan;
			info->pwr_lmt = country_code_table[i].pwr_lmt;
			goto found;
		}
	}

	for (i = 0; i < country_code_table_common_num; i++) {
		for (j = 0; j < country_code_table_common[i].num; j++) {
			if (country_code_table_common[i].country_table[j].char2[0] == country_code[0] && country_code_table_common[i].country_table[j].char2[1] == country_code[1]) {
				info->channel_plan = country_code_table_common[i].channel_plan;
				info->pwr_lmt = country_code_table_common[i].pwr_lmt;
				goto found;
			}
		}
	}

	return false;

found:
	info->country_code[0] = country_code[0];
	info->country_code[1] = country_code[1];
	info->by_chplan = 0;
	wifi_get_chset_from_chplan(info);
	return true;
}
