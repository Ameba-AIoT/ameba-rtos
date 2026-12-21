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
/* regd sent to device, returned by rtw_get_regd_info */
static struct rtw_regd_info regd_table;

#if defined(CONFIG_WHC_INTF_IPC)
s32 rtw_set_regd(struct rtw_regd_info *info)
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
		memcpy(&regd_table, info, sizeof(regd_table));
	}
	return ret;
}

/* device fills the buffer in place, efuse keeps its input if no reply */
void rtw_get_efuse_regd(struct rtw_efuse_regd *efuse)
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
s32 rtw_set_regd(struct rtw_regd_info *info)
{
	s32 ret = RTK_FAIL;

	whc_host_api_message_send(WHC_API_WIFI_SET_REGD, (u8 *)info, sizeof(struct rtw_regd_info), (u8 *)&ret, sizeof(ret));
	if (ret == RTK_SUCCESS) {
		memcpy(&regd_table, info, sizeof(regd_table));
	}
	return ret;
}

void rtw_get_efuse_regd(struct rtw_efuse_regd *efuse)
{
	whc_host_api_message_send(WHC_API_WIFI_GET_EFUSE_REGD, NULL, 0, (u8 *)efuse, sizeof(struct rtw_efuse_regd));
}
#endif

const struct rtw_regd_info *rtw_get_regd_info(void)
{
	return &regd_table;
}

#endif

/* wifi_set_countrycode and 11d of host, single core and wpaod */
s32 rtw_set_regd_info_from_country_code(u8 *cntcode)
{
	struct rtw_regd_info info = {0};

	if (!cntcode || !cntcode[0] || !cntcode[1]) {
		return -RTK_ERR_BADARG;
	}

	for (int i = 0; i < 2; i++) {
		info.country_code[i] = (cntcode[i] >= 'a' && cntcode[i] <= 'z') ? (cntcode[i] - 'a' + 'A') : cntcode[i];
	}
	if (!rtw_get_regd_info_from_cc_table(info.country_code, &info)) {
		RTK_LOGS(TAG_WLAN_INIC, RTK_LOG_ERROR, "country code invalid\n");
		return -RTK_ERR_BADARG;
	}
	return rtw_set_regd(&info);
}

/* call before every WIFI_ON, device applies it in wifi_on. Priority: user country > efuse country > WW */
void rtw_set_regd_info_from_config(void)
{
	struct rtw_efuse_regd efuse;
	u8 *cntcode = wifi_user_config.country_code;

	if (cntcode[0] == 0 || cntcode[1] == 0) {
		memset(&efuse, 0xff, sizeof(efuse));
		rtw_get_efuse_regd(&efuse);
		cntcode = efuse.country_code;
	}
	if (rtw_set_regd_info_from_country_code(cntcode) == -RTK_ERR_BADARG) {
		/* use WW */
		rtw_set_regd_info_from_country_code((u8 *)"00");
	}
}

bool rtw_get_regd_info_from_cc_table(u8 *country_code, struct rtw_regd_info *info)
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
