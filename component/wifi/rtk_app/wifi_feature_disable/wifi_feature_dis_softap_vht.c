/**
  ******************************************************************************
  * @file    wifi_feature_dis_softap_vht.c
  * @author
  * @version
  * @date
  ******************************************************************************
  * @attention
  *
  * This module is a confidential and proprietary property of RealTek and
  * possession or use of this module requires written permission of RealTek.
  *
  * Copyright(c) 2026, Realtek Semiconductor Corporation. All rights reserved.
  ******************************************************************************
  */
#define __WIFI_FEATURE_DIS_SOFTAP_VHT_C__

#include "wifi_api_types.h"

#ifdef CONFIG_80211AC_VHT
u8 rtw_ap_vht_supported(void)
{
	return FALSE;
}

u8 *rtw_ap_build_vht_ie(void *pmlmeinfo, u8 *pie, u32 *pie_len, u32 max_ie_len)
{
	UNUSED(pmlmeinfo);
	UNUSED(pie_len);
	UNUSED(max_ie_len);
	return pie;
}

void rtw_ap_vht_ie_band_switch(void *pap_mlmeinfo)
{
	UNUSED(pap_mlmeinfo);
}

void rtw_ap_vht_negotiate(void *psta_mlmepriv, u8 *pie, u32 ies_len)
{
	UNUSED(psta_mlmepriv);
	UNUSED(pie);
	UNUSED(ies_len);
}
#endif /* CONFIG_80211AC_VHT */
