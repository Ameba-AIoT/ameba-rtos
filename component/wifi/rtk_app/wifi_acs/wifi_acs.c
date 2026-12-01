/**
  ******************************************************************************
  * @file    wifi_acs.c
  * @author
  * @version
  * @date
  * @brief   This example demonstrate how to implement wifi auto reconnection
  ******************************************************************************
  * @attention
  *
  * This module is a confidential and proprietary property of RealTek and
  * possession or use of this module requires written permission of RealTek.
  *
  * Copyright(c) 2024, Realtek Semiconductor Corporation. All rights reserved.
  ******************************************************************************
  */

#define COMPIL_LOG_LEVEL  RTK_LOG_DEBUG
#include "wifi_api.h"
#include "os_wrapper.h"
#include "ameba_soc.h"

struct rtw_acs_best_ch {
	u8 channel;
	s8 score;
};

struct rtw_acs_best_ch acs_best_ch;
struct rtw_acs_mntr_rpt *g_acs_cur_ch_rpt;
static const char *TAG = "WIFI-ACS";

s32 rtw_acs_scan_one_channel_callback(struct rtw_acs_mntr_rpt *acs_mntr_rpt)
{
	if (acs_mntr_rpt->channel == 0) {
		return RTK_SUCCESS;
	}

	if (g_acs_cur_ch_rpt == NULL) {
		return RTK_FAIL;
	}

	memcpy(g_acs_cur_ch_rpt, acs_mntr_rpt, sizeof(struct rtw_acs_mntr_rpt));

	return RTK_SUCCESS;
}

s32 wifi_acs_find_ideal_channel(struct rtw_acs_config *acs_config, u8 *ideal_ch)
{
	struct rtw_scan_param scan_param;
	s32 ret = RTK_SUCCESS;
	u8 scan_ch;
	u8 i = 1;
	u8 wait_acs_rpt_ms = 100;
	s8 cur_ch_score = 0;
	u32 scaned_ap_num = 0;
	struct rtw_channel_list ch_list;
	struct rtw_scan_result *scanned_ap_list = NULL;

	g_acs_cur_ch_rpt = (struct rtw_acs_mntr_rpt *)rtos_mem_zmalloc(sizeof(struct rtw_acs_mntr_rpt));
	if (g_acs_cur_ch_rpt == NULL) {
		return -RTK_ERR_NOMEM;
	}

	memset(&scan_param, 0, sizeof(struct rtw_scan_param));
	memset(&acs_best_ch, 0, sizeof(struct rtw_acs_best_ch));

	scan_param.scan_report_acs_user_callback = rtw_acs_scan_one_channel_callback;
	scan_param.channel_list_num = 1;
	*ideal_ch = 0;

	if (acs_config->ch_list != NULL) {
		ch_list.ch_num = (acs_config->ch_num > RTW_MAX_CHANNEL_NUM) ? RTW_MAX_CHANNEL_NUM : acs_config->ch_num;
		for (i = 0; i < ch_list.ch_num; i++) {
			ch_list.ch_info[i].channel = acs_config->ch_list[i];
			ch_list.ch_info[i].scan_type = 0;
		}
	} else {
		wifi_get_channel_list(&ch_list);
	}
	RTK_LOGS(TAG, RTK_LOG_DEBUG, "scan start\n");
	for (i = 0; i < ch_list.ch_num; i++) {
		scan_ch = ch_list.ch_info[i].channel;
		if (((acs_config->band == RTW_SUPPORT_BAND_2_4G) && (scan_ch > 14))) { //2g only
			break;
		}
		if ((acs_config->band == RTW_SUPPORT_BAND_5G) && (scan_ch < 36)) { //5g only
			continue;
		}
		if (scan_ch == 14) { //ch14 is for JAPAN, only uses B Mode(CCK), skip it
			continue;
		}
		scan_param.channel_list = &scan_ch;

		/*Scan one channel*/
		ret = wifi_scan_networks(&scan_param, 1);
		if (ret < RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "scan api fail, ret: %d\n", ret);
			goto exit;
		}
		scaned_ap_num = ret;

		/*Wait acs report*/
		wait_acs_rpt_ms = 100;
		while (g_acs_cur_ch_rpt->channel != scan_ch) {
			wait_acs_rpt_ms--;
			rtos_time_delay_ms(1);
			if (wait_acs_rpt_ms == 0) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "wait ch: %d acs rpt fail\n", scan_ch);
				ret = RTK_FAIL;
				goto exit;
			}
		}

		/*Calculate channel score*/
		cur_ch_score = g_acs_cur_ch_rpt->noise + scaned_ap_num;
		RTK_LOGS(TAG, RTK_LOG_DEBUG, "channel: %d, score: %d, noise: %d, busy: %d, tx: %d, total:%d, ap_cnt:%d, \n",
				 g_acs_cur_ch_rpt->channel, cur_ch_score, g_acs_cur_ch_rpt->noise, g_acs_cur_ch_rpt->busy_time, g_acs_cur_ch_rpt->tx_time, g_acs_cur_ch_rpt->meas_time,
				 scaned_ap_num);
		if (cur_ch_score < acs_best_ch.score) {
			acs_best_ch.score = cur_ch_score;
			acs_best_ch.channel = g_acs_cur_ch_rpt->channel;
		}
	}

	if (scan_param.channel_list == NULL) {
		ret = -RTK_ERR_BADARG;/*input band is 5g only, but not support 5g*/
		goto exit;
	}

	*ideal_ch = acs_best_ch.channel;
	ret = RTK_SUCCESS;

	RTK_LOGS(TAG, RTK_LOG_DEBUG, "best channel: %d\n", acs_best_ch.channel);

exit:
	rtos_mem_free(g_acs_cur_ch_rpt);
	g_acs_cur_ch_rpt = NULL;

	/* free the scanned APs info stored in driver's dynamic allocated memory by wifi_scan_networks */
	if (scaned_ap_num != 0) {
		scanned_ap_list = (struct rtw_scan_result *)rtos_mem_zmalloc(scaned_ap_num * sizeof(struct rtw_scan_result));
		if (scanned_ap_list == NULL) {
			return -RTK_ERR_NOMEM;
		}
		wifi_get_scan_records(&scaned_ap_num, scanned_ap_list);
		rtos_mem_free((u8 *)scanned_ap_list);
	}

	return ret;

}
