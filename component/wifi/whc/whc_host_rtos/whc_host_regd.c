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
bool wifi_get_country_code_info(u8 *country_code, u8 *channel_plan, u8 *power_limit);

static s32 whc_host_regd_set_country(u8 *cntcode)
{
	struct whc_regd_info info = {0};

	for (int i = 0; i < 2; i++) {
		info.country_code[i] = (cntcode[i] >= 'a' && cntcode[i] <= 'z') ? (cntcode[i] - 'a' + 'A') : cntcode[i];
	}
	if (!wifi_get_country_code_info(info.country_code, &info.channel_plan, &info.pwr_lmt)) {
		return -RTK_ERR_BADARG;
	}
	return wifi_set_regd(&info);
}

/* call before every WIFI_ON, device applies it in wifi_on. Priority: user country > efuse country > efuse chplan */
void whc_host_regd_init(void)
{
	struct whc_efuse_regd efuse;
	struct whc_regd_info info = {0};
	u8 *cntcode = wifi_user_config.country_code;

	if (cntcode[0] == 0 || cntcode[1] == 0) {
		memset(&efuse, 0xff, sizeof(efuse));
		wifi_get_efuse_regd(&efuse);
		if (efuse.country_code[0] == 0xff || efuse.country_code[1] == 0xff) {
			/* device checks the chplan, WW if invalid */
			memset(info.country_code, 0xff, sizeof(info.country_code));
			info.channel_plan = efuse.channel_plan;
			info.by_chplan = 1;
			wifi_set_regd(&info);
			return;
		}
		cntcode = efuse.country_code;
	}
	if (whc_host_regd_set_country(cntcode) == -RTK_ERR_BADARG) {
		RTK_LOGS(TAG_WLAN_INIC, RTK_LOG_ERROR, "country code invalid, use WW\n");
		memcpy(info.country_code, "00", sizeof(info.country_code));
		info.channel_plan = 0x17;
		info.pwr_lmt = TXPWR_LMT_WW;
		wifi_set_regd(&info);
	}
}

s32 wifi_set_countrycode(u8 *cntcode)
{
	s32 ret = whc_host_regd_set_country(cntcode);

	if (ret == -RTK_ERR_BADARG) {
		RTK_LOGS(TAG_WLAN_INIC, RTK_LOG_ERROR, "cfg country code invalid\n");
	}
	return ret;
}
