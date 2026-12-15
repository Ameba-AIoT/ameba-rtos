/*
 * Copyright (c) 2025 Realtek Corporation
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "osif.h"
#include "hci_common.h"
#include "hci_platform.h"
#include "bt_debug.h"
#include "ameba.h"
#include "platform_autoconf.h"
#if defined(CONFIG_WLAN) && CONFIG_WLAN
#include "wifi_api_types.h"
extern void wifi_ps_en_by_bt_state(u8 enable);
extern int wifi_is_running(unsigned char wlan_idx);
#endif
extern void sdn_host_fix_bt_addr(uint8_t *addr);

bool rtk_bt_pre_enable(void)
{
#if defined(CONFIG_WLAN) && CONFIG_WLAN
	if (!(wifi_is_running(STA_WLAN_INDEX) || wifi_is_running(SOFTAP_WLAN_INDEX))) {
		BT_LOGE("WiFi is OFF! Please Restart BT after Wifi on!\r\n");
		return false;
	}

	wifi_ps_en_by_bt_state(DISABLE);
#endif

	return true;
}

void rtk_bt_post_enable(void)
{
#if defined(CONFIG_WLAN) && CONFIG_WLAN
	wifi_ps_en_by_bt_state(ENABLE);
#endif
}

void hci_platform_cfg_bd_addr(uint8_t *bdaddr)
{
	sdn_host_fix_bt_addr(bdaddr);
}

