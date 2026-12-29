/**
  ******************************************************************************
  * @file    wifi_feature_dis_softap_he.c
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
#define __WIFI_FEATURE_DIS_SOFTAP_HE_C__

#include "wifi_api_types.h"

#ifdef CONFIG_80211AX_HE
u8 rtw_ap_he_supported(void)
{
	return FALSE;
}

u8 *rtw_ap_build_he_ie(void *pmlmeinfo, u8 *pie, u32 *pie_len, u32 max_ie_len)
{
	UNUSED(pmlmeinfo);
	UNUSED(pie_len);
	UNUSED(max_ie_len);
	return pie;
}

void rtw_ap_he_negotiate(void *psta_mlmepriv, u8 *pie, u32 ies_len)
{
	UNUSED(psta_mlmepriv);
	UNUSED(pie);
	UNUSED(ies_len);
}
#endif /* CONFIG_80211AX_HE */
