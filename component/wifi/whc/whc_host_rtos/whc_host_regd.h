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

void rtw_set_regd_info_from_config(void);
s32 rtw_set_regd_info_from_country_code(u8 *cntcode);
const struct rtw_regd_info *rtw_get_regd_info(void);
s32 rtw_set_regd(struct rtw_regd_info *info);
void rtw_get_efuse_regd(struct rtw_efuse_regd *efuse);
bool rtw_get_regd_info_from_cc_table(u8 *country_code, struct rtw_regd_info *info);

#endif /* __WHC_HOST_REGD_H__ */
