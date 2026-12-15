/**
  ******************************************************************************
  * @file    whc_host_regd.h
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

#ifndef __WHC_HOST_REGD_H__
#define __WHC_HOST_REGD_H__

void wifi_set_regd_info_from_config(void);
s32 wifi_set_regd_info_from_country_code(u8 *cntcode, u8 refresh_txpwr_11d);
s32 wifi_get_regd_info(struct rtw_country_code_table *pinfo);
s32 wifi_set_regd(struct rtw_regd_info *info);
void wifi_get_efuse_regd(struct rtw_efuse_regd *efuse);
void wifi_get_chset_from_chplan(struct rtw_regd_info *info);
bool wifi_get_regd_info_from_cc_table(u8 *country_code, struct rtw_regd_info *info);

#endif /* __WHC_HOST_REGD_H__ */
