/*
 * Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "platform_autoconf.h"

#ifndef CONFIG_MP_SHRINK
#ifdef CONFIG_WLAN
#include "atcmd_service.h"
#include "atcmd_wifi.h"
#ifdef CONFIG_LWIP_LAYER
#include "dhcp/dhcps.h"
#endif
#ifdef CONFIG_WLAN
#include "wifi_intf_drv_to_upper.h"
#endif
#ifdef CONFIG_WHC_HOST
#ifdef CONFIG_WHC_INTF_IPC
#include "whc_ipc_host_api.h"
#else
#include "whc_host_api.h"
#endif
#endif
#if defined(CONFIG_IP6_RLOCAL) && (CONFIG_IP6_RLOCAL == 1)
#include "lwip/lwip_ip6_rlocal.h"
#endif

#ifdef CONFIG_WLAN
#if defined(CONFIG_ENABLE_WPS) && CONFIG_ENABLE_WPS
extern int cmd_wps(int argc, char **argv);
#endif

#ifdef CONFIG_WIFI_P2P_ENABLE
#include "wifi_p2p_supplicant.h"
#endif

#ifdef CONFIG_WIFI_XMESH
#include "wifi_xmesh_xgravitation_demo.h"
#endif

static struct rtw_network_info wifi = {0};
static struct rtw_softap_info ap = {0};
static unsigned char password[129] = {0};
static int security = -1;

extern int wifi_set_ips_internal(u8 enable);
#if defined(CONFIG_IEEE80211R) && defined(CONFIG_WIFI_11R_ENABLE)
extern int rtw_ft_reassoc_dbg(u16 argc, char **argv);
#endif
extern void wifi_set_dbg_dp_log(char *buf);

static void init_wifi_struct(void)
{
	memset(wifi.ssid.val, 0, sizeof(wifi.ssid.val));
	memset(wifi.bssid.octet, 0, ETH_ALEN);
	memset(wifi.prev_bssid.octet, 0, ETH_ALEN);
	memset(password, 0, sizeof(password));
	wifi.ssid.len = 0;
	wifi.password = NULL;
	wifi.password_len = 0;
	wifi.key_id = -1;
	wifi.channel = 0;
	wifi.pscan_option = 0;
	wifi.security_type = RTW_SECURITY_OPEN;

	memset(ap.ssid.val, 0, sizeof(ap.ssid.val));
	ap.ssid.len = 0;
	ap.password = NULL;
	ap.password_len = 0;
	ap.channel = 0;
	ap.hidden_ssid = 0;
	security = -1;
}

static void print_wifi_setting(unsigned char wlan_idx, struct rtw_wifi_setting *pSetting)
{
#ifndef CONFIG_INIC_NO_FLASH
	char *mode;

	at_printf("WLAN%d Setting:\r\n", wlan_idx);
	at_printf("==============================\r\n");

	switch (pSetting->mode) {
	case RTW_MODE_AP:
#ifdef CONFIG_WIFI_P2P_ENABLE
		if (wifi_p2p_check_role(P2P_R_GO)) {
			mode = "P2P GO";
		} else
#endif
		{
			mode = "AP";
		}
		break;
	case RTW_MODE_STA:
#ifdef CONFIG_WIFI_P2P_ENABLE
		if (wifi_p2p_check_role(P2P_R_CLIENT)) {
			mode = "P2P GC";
		} else if (wifi_p2p_check_role(P2P_R_DEVICE)) {
			mode = "P2P DEVICE";
		} else
#endif
		{
			mode = "STATION";
		}
		break;
	default:
		mode = "UNKNOWN";
	}
	at_printf("      MODE => %s\r\n", mode);
	at_printf("      SSID => %s\r\n", pSetting->ssid);
	at_printf("     BSSID => %02x:%02x:%02x:%02x:%02x:%02x\r\n", pSetting->bssid[0], pSetting->bssid[1], pSetting->bssid[2], pSetting->bssid[3],
			  pSetting->bssid[4], pSetting->bssid[5]);
	at_printf("   CHANNEL => %d\r\n", pSetting->channel);

	if (pSetting->security_type == RTW_SECURITY_OPEN) {
		at_printf("  SECURITY => OPEN\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WEP_PSK) {
		at_printf("  SECURITY => WEP\r\n");
		at_printf(" KEY INDEX => %d\r\n", pSetting->key_idx);
	} else if (pSetting->security_type == RTW_SECURITY_WPA_TKIP_PSK) {
		at_printf("  SECURITY => WPA TKIP\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA_AES_PSK) {
		at_printf("  SECURITY => WPA AES\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA_MIXED_PSK) {
		at_printf("  SECURITY => WPA MIXED\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA2_AES_PSK) {
		at_printf("  SECURITY => WPA2 AES\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA2_TKIP_PSK) {
		at_printf("  SECURITY => WPA2 TKIP\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA2_MIXED_PSK) {
		at_printf("  SECURITY => WPA2 MIXED\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA_WPA2_TKIP_PSK) {
		at_printf("  SECURITY => WPA/WPA2 TKIP\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA_WPA2_AES_PSK) {
		at_printf("  SECURITY => WPA/WPA2 AES\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA_WPA2_MIXED_PSK) {
		at_printf("  SECURITY => WPA/WPA2 MIXED\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA_TKIP_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA TKIP ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA_AES_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA AES ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA_MIXED_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA MIXED ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA2_TKIP_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA2 TKIP ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA2_AES_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA2 AES ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA2_MIXED_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA2 MIXED ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA_WPA2_TKIP_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA/WPA2 TKIP ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA_WPA2_AES_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA/WPA2 AES ENTERPRISE\r\n");
	} else if (pSetting->security_type == (RTW_SECURITY_WPA_WPA2_MIXED_PSK | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA/WPA2 MIXED ENTERPRISE\r\n");
#ifdef CONFIG_SAE_SUPPORT
	} else if (pSetting->security_type == RTW_SECURITY_WPA3_AES_PSK) {
		at_printf("  SECURITY => WPA3-SAE AES\r\n");
	} else if (pSetting->security_type == RTW_SECURITY_WPA2_WPA3_MIXED) {
		at_printf("  SECURITY => WPA2/WPA3-SAE AES\r\n");
#endif
	} else if (pSetting->security_type == (WPA2_SECURITY | WPA3_SECURITY | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA2/WPA3 ENTERPRISE\r\n");
	} else if (pSetting->security_type == (WPA3_SECURITY | ENTERPRISE_ENABLED)) {
		at_printf("  SECURITY => WPA3 ENTERPRISE\r\n");
#ifdef CONFIG_OWE_SUPPORT
	} else if (pSetting->security_type == RTW_SECURITY_WPA3_OWE) {
		at_printf("  SECURITY => WPA3-OWE\r\n");
#endif
	} else {
		at_printf("  SECURITY => UNKNOWN\r\n");
	}

	at_printf("  PASSWORD => %s\r\n", pSetting->password);
	at_printf("\r\n");
#endif
}

static void print_scan_result(struct rtw_scan_result *record)
{
#if (defined(WIFI_LOGO_CERTIFICATION_CONFIG) && WIFI_LOGO_CERTIFICATION_CONFIG)
	at_printf(""MAC_FMT",", MAC_ARG(record->bssid.octet));
	at_printf("%s,\r\n", record->ssid.val);
#else

	at_printf(""MAC_FMT", ", MAC_ARG(record->bssid.octet));
	at_printf("%d, ", record->signal_strength);
	at_printf("%d, ", record->channel);
	at_printf("%s, ", (record->wireless_mode & RTW_80211_AX) ? "AX" :
			  (record->wireless_mode & RTW_80211_AC) ? "AC" :
			  (record->wireless_mode & RTW_80211_N) ? "N" :
			  (record->wireless_mode & RTW_80211_A) ? "A" :
			  (record->wireless_mode & RTW_80211_G) ? "G" :
			  (record->wireless_mode & RTW_80211_B) ? "B" :
			  "Unknown");
	at_printf("\"%s\", ", (record->security == RTW_SECURITY_OPEN) ? "Open" :
			  (record->security == RTW_SECURITY_WEP_PSK) ? "WEP" :
			  (record->security == RTW_SECURITY_WPA_TKIP_PSK) ? "WPA TKIP" :
			  (record->security == RTW_SECURITY_WPA_AES_PSK) ? "WPA AES" :
			  (record->security == RTW_SECURITY_WPA_MIXED_PSK) ? "WPA Mixed" :
			  (record->security == RTW_SECURITY_WPA2_AES_PSK) ? "WPA2 AES" :
			  (record->security == RTW_SECURITY_WPA2_TKIP_PSK) ? "WPA2 TKIP" :
			  (record->security == RTW_SECURITY_WPA2_MIXED_PSK) ? "WPA2 Mixed" :
			  (record->security == RTW_SECURITY_WPA_WPA2_TKIP_PSK) ? "WPA/WPA2 TKIP" :
			  (record->security == RTW_SECURITY_WPA_WPA2_AES_PSK) ? "WPA/WPA2 AES" :
			  (record->security == RTW_SECURITY_WPA_WPA2_MIXED_PSK) ? "WPA/WPA2 Mixed" :
			  (record->security == (RTW_SECURITY_WPA_TKIP_PSK | ENTERPRISE_ENABLED)) ? "WPA TKIP Enterprise" :
			  (record->security == (RTW_SECURITY_WPA_AES_PSK | ENTERPRISE_ENABLED)) ? "WPA AES Enterprise" :
			  (record->security == (RTW_SECURITY_WPA_MIXED_PSK | ENTERPRISE_ENABLED)) ? "WPA Mixed Enterprise" :
			  (record->security == (RTW_SECURITY_WPA2_TKIP_PSK | ENTERPRISE_ENABLED)) ? "WPA2 TKIP Enterprise" :
			  (record->security == (RTW_SECURITY_WPA2_AES_PSK | ENTERPRISE_ENABLED)) ? "WPA2 AES Enterprise" :
			  (record->security == (RTW_SECURITY_WPA2_MIXED_PSK | ENTERPRISE_ENABLED)) ? "WPA2 Mixed Enterprise" :
			  (record->security == (RTW_SECURITY_WPA_WPA2_TKIP_PSK | ENTERPRISE_ENABLED)) ? "WPA/WPA2 TKIP Enterprise" :
			  (record->security == (RTW_SECURITY_WPA_WPA2_AES_PSK | ENTERPRISE_ENABLED)) ? "WPA/WPA2 AES Enterprise" :
			  (record->security == (RTW_SECURITY_WPA_WPA2_MIXED_PSK | ENTERPRISE_ENABLED)) ? "WPA/WPA2 Mixed Enterprise" :
#ifdef CONFIG_SAE_SUPPORT
			  (record->security == RTW_SECURITY_WPA3_AES_PSK) ? "WPA3-SAE AES" :
			  (record->security == RTW_SECURITY_WPA2_WPA3_MIXED) ? "WPA2/WPA3-SAE AES" :
#endif
			  (record->security == (WPA2_SECURITY | WPA3_SECURITY | ENTERPRISE_ENABLED)) ? "WPA2/WPA3 Enterprise" :
			  (record->security == (WPA3_SECURITY | ENTERPRISE_ENABLED)) ? "WPA3 Enterprise" :
#ifdef CONFIG_OWE_SUPPORT
			  (record->security == RTW_SECURITY_WPA3_OWE) ? "WPA3-OWE" :
#endif
			  "Unknown");

	at_printf("\"%s\" ", record->ssid.val);
	if (record->bss_type == RTW_BSS_TYPE_WTN_HELPER) {
		at_printf(" Helper ");
	}
	at_printf("\r\n");
#endif
}

static void at_wlconn_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLCONN=[<type>,<value>,<type>,<value>......]\r\n");
	RTK_LOGI(NOTAG, "\t<type>:\tA string as \"ssid\",\"bssid\",\"pw\",\"key_id\",\"ch\"\r\n");
	RTK_LOGI(NOTAG, "\t<value>:\tAny type of <ssid>, <bssid>, <pw>, <key_id>, <channel>\r\n");
	RTK_LOGI(NOTAG, "\t<ssid>:\tA string SSID name\r\n");
	RTK_LOGI(NOTAG, "\t<bssid>:\tA hex-number string with colons, e.g. 1a:2b:3c:4d:5e:6f\r\n");
	RTK_LOGI(NOTAG, "\t<pw>:\tWPA or WPA2 with length 8~64, WEP with length 5 or 13\r\n");
	RTK_LOGI(NOTAG, "\t<key_id>:\tFor WEP security, must be 0~3\r\n");
}

/****************************************************************
AT command process:
	AT+WLCONN
	Wifi AT Command:
	Connect to a wifi network.
	[+WLCONN]:OK
****************************************************************/
void at_wlconn(u16 argc, char **argv)
{
	int ret = 0, i = 0, j = 0, k = 0;
	int error_no = RTW_AT_OK;
	unsigned int mac[ETH_ALEN];
	char empty_bssid[6] = {0};

#ifdef CONFIG_LWIP_LAYER
	unsigned long tick1 = rtos_time_get_current_system_time_ms();
	unsigned long tick3;
#endif

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLCONN] The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if ((argc < 2) || (argc > 11)) {
		RTK_LOGW(NOTAG, "[+WLCONN] The parameters format ERROR\r\n");
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		goto end;
	}

#ifdef CONFIG_RMESH_EN
	if (0 == strcmp("zrpp", argv[1])) {
		extern void wtn_zrpp_start(void);
		wtn_zrpp_start();
		goto end;
	}
#endif

	/* The parameters appear by pairs, so i += 2. */
	for (i = 1; argc > i; i += 2) {
		j = i + 1;  /* next i. */
		/* SSID. */
		if (0 == strcmp("ssid", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) == 0) || (strlen(argv[j]) > RTW_ESSID_MAX_SIZE)) {
				RTK_LOGW(NOTAG, "[+WLCONN] Invalid SSID\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			wifi.ssid.len = strlen(argv[j]);
			strncpy((char *)wifi.ssid.val, argv[j], sizeof(wifi.ssid.val) - 1);
		}
		/* BSSID. */
		else if (0 == strcmp("bssid", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) != 17)) {
				RTK_LOGW(NOTAG, "[+WLCONN] Invalid BSSID\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			_sscanf_ss(argv[j], MAC_FMT, &mac[0], &mac[1], &mac[2], &mac[3], &mac[4], &mac[5]);
			for (k = 0; k < ETH_ALEN; k++) {
				wifi.bssid.octet[k] = mac[k] & 0xFF;
			}
		}
		/* password. */
		else if (0 == strcmp("pw", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) == 0)) {
				RTK_LOGW(NOTAG, "[+WLCONN] Invalid password\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			strncpy((char *)password, argv[j], sizeof(password) - 1);
			wifi.password = password;
			wifi.password_len = strlen(argv[j]);
		}
		/* Key ID. */
		else if (0 == strcmp("key_id", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) != 1)
				|| (*(char *)argv[j] < '0') || (*(char *)argv[j] > '3')) {
				RTK_LOGW(NOTAG, "[+WLCONN] Invalid KEYID\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			wifi.key_id = atoi(argv[j]);
		}
		/* Channel. */
		else if (0 == strcmp("ch", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				wifi.channel = (unsigned char)atoi(argv[j]);
			}
		}
		/* Invalid input. */
		else {
			RTK_LOGW(NOTAG, "[+WLCONN] Invalid parameter type\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

	/* Check bssid is empty && ssid is null */
	if (!memcmp(wifi.bssid.octet, empty_bssid, sizeof(empty_bssid)) && (wifi.ssid.val[0] == 0)) {
		RTK_LOGW(NOTAG, "[+WLCONN] SSID should exist here\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	/* Check WEP. */
	if ((wifi.key_id >= 0) && (wifi.key_id <= 3) && (wifi.password != NULL)) {
		wifi.security_type = RTW_SECURITY_WEP_SHARED;
	}

	/* Connecting ...... */
	ret = wifi_connect(&wifi, 1);
	if (ret != RTK_SUCCESS) {
		RTK_LOGW(NOTAG, "[+WLCONN] Fail:-0x%x", -ret);
		if (ret == -RTK_ERR_WIFI_CONN_INVALID_KEY) {
			RTK_LOGW(NOTAG, "(password format wrong)");
		} else if (ret == -RTK_ERR_WIFI_CONN_SCAN_FAIL) {
			RTK_LOGW(NOTAG, "(not found AP)");
		} else if (ret == -RTK_ERR_BUSY) {
			RTK_LOGW(NOTAG, "(busy)");
		}
		RTK_LOGW(NOTAG, "\r\n");
		error_no = RTW_AT_ERR_CONNECT_FAILED;
		goto end;
	}

#ifdef CONFIG_LWIP_LAYER
	ret = lwip_request_ip(NETIF_WLAN_STA_INDEX);
	tick3 = rtos_time_get_current_system_time_ms();
	if (DHCP_ADDRESS_ASSIGNED == ret) {
		RTK_LOGI(NOTAG, "\r\n[+WLCONN] Got IP after %d ms.\r\n", (unsigned int)(tick3 - tick1));
	} else {
		RTK_LOGI(NOTAG, "\r\n[+WLCONN] NOT Got IP after %d ms.\r\n", (unsigned int)(tick3 - tick1));
	}
#endif

end:
	init_wifi_struct();
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		if (error_no >= RTW_AT_ERR_REQUIRED_PARAM_MISS && error_no <= RTW_AT_ERR_PARAM_NUM_ERR) {
			at_wlconn_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

/****************************************************************
AT command process:
	AT+WLDISCONN
	Wifi AT Command:
	Disconnect from a wifi network.
	[+WLDISCONN]:OK
****************************************************************/
void at_wldisconn(u16 argc, char **argv)
{
	u8 join_status = RTW_JOINSTATUS_UNKNOWN;
	int timeout = 20, ret = 0;
	int error_no = RTW_AT_OK;
	struct rtw_wifi_setting wifi_setting = {0};

	UNUSED(argc);
	UNUSED(argv);

	if (wifi_get_setting(STA_WLAN_INDEX, &wifi_setting) >= 0) {
		if (wifi_setting.mode == RTW_MODE_AP) {
			RTK_LOGI(NOTAG, "[+WLDISCONN] No need do disconnect for softap mode\r\n");
			goto end;
		}
	} else {
		RTK_LOGI(NOTAG, "[+WLDISCONN] No need do disconnect when netif is down\r\n");
		goto end;
	}

	if (wifi_get_join_status(&join_status) != RTK_SUCCESS) {
		error_no = RTW_AT_ERR_UNKNOWN_ERR;
		RTK_LOGW(NOTAG, "[+WLDISCONN] Wifi get join status ERROR\r\n");
		goto end;
	}

	if (join_status == RTW_JOINSTATUS_UNKNOWN) {
		RTK_LOGI(NOTAG, "[+WLDISCONN] Not connected yet\r\n");
		goto end;
	}

	/* Disconnecting ...... */
	ret = wifi_disconnect();
	if (ret < 0) {
		RTK_LOGW(NOTAG, "[+WLDISCONN] Disconnect ERROR\r\n");
		error_no = RTW_AT_ERR_UNKNOWN_ERR;
		goto end;
	}

	/* error_no == RTW_AT_ERR_STATUS_GET_FAILED means that the expected results have not been obtained within the specified time */
	error_no = RTW_AT_ERR_RESULT_GET_FAILED;
	while (timeout > 0) {
		if ((wifi_get_join_status(&join_status) == RTK_SUCCESS) && join_status != RTW_JOINSTATUS_SUCCESS) {
			RTK_LOGI(NOTAG, "[+WLDISCONN] disconnect done\r\n");
			error_no = RTW_AT_OK;
			break;
		}

		/* Delay 1s */
		rtos_time_delay_ms(1000);
		timeout--;
	}

end:
#ifdef CONFIG_LWIP_LAYER
	user_static_ip.use_static_ip = 0;
	lwip_clear_ip(NETIF_WLAN_STA_INDEX);
#endif
	init_wifi_struct();
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlscan_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLSCAN\r\n");
	RTK_LOGI(NOTAG, "AT+WLSCAN=[<type>,<ssid>,<type>,<chl1>:<chl2>:<chl3>:......]\r\n");
	RTK_LOGI(NOTAG, "\t<type>:\tIt may be \"ssid\" or \"ch\"\r\n");
	RTK_LOGI(NOTAG, "\t\tIf the <type> is \"ssid\", it should be the 1st parameter\r\n");
	RTK_LOGI(NOTAG, "\t\tIf the <type> is \"ch\", it is followed by channel list\r\n");
	RTK_LOGI(NOTAG, "\t\tThe colon \':\' is the segmentation of chennel list\r\n");
}

static int count_get_channel_list(char *arg, u8 *channel_list)
{
	int i = 0, j = 0;
	u8 val = 0;

	for (i = 0; arg[i] != '\0'; i++) {
		if (':' == arg[i]) {
			/* Record the jth val. */
			if (channel_list != NULL) {
				channel_list[j] = val;
				val = 0;
			}
			/* Parse the colon as segmentation. */
			j++;
		}
		/* Should be digital 0~9, otherwise, return an invalid -1. */
		else if ('0' > arg[i] || '9' < arg[i]) {
			j = -1;
			goto end;
		} else if (channel_list != NULL) {
			val = val * 10 + (arg[i] - '0');
		}
	}
	/* The final val. */
	if (channel_list != NULL) {
		channel_list[j] = val;
	}
	j++;

end:
	return j;
}

/****************************************************************
AT command process:
	AT+WLSCAN
	Wifi AT Command:
	Scan all the SSIDs.
	[+WLSCAN]:OK
****************************************************************/
void at_wlscan(u16 argc, char **argv)
{
	u8 *channel_list = NULL;
	int num_channel = 0, ret = 0;
	unsigned int i = 0, j = 0;
	u32 scanned_AP_num = 0;
	int error_no = RTW_AT_OK;
	struct rtw_scan_result *scanned_AP_list = NULL;
	struct rtw_scan_param scan_param;
	struct rtw_scan_result *scanned_AP_info;
	u8 join_status = RTW_JOINSTATUS_UNKNOWN;

	memset(&scan_param, 0, sizeof(struct rtw_scan_param));

	if (wifi_get_join_status(&join_status) != RTK_SUCCESS) {
		error_no = RTW_AT_ERR_UNKNOWN_ERR;
		RTK_LOGW(NOTAG, "[+WLSCAN] wifi get join status ERROR\r\n");
		goto end;
	}
	if ((join_status > RTW_JOINSTATUS_UNKNOWN) && (join_status < RTW_JOINSTATUS_SUCCESS)) {
		RTK_LOGW(NOTAG, "[+WLSCAN] Connecting now, forbid scanning\r\n");
		error_no = RTW_AT_ERR_INVALID_WIFI_STATUS;
		goto end;
	}

	for (i = 1; argc > i; i += 2) {
		j = i + 1;  /* Next i. */
		/* SSID. */
		if (0 == strcmp("ssid", argv[i])) {
			if ((argc <= j) || (0 == strlen(argv[j]))
				|| (RTW_ESSID_MAX_SIZE < strlen(argv[j]))) {
				RTK_LOGW(NOTAG, "[+WLSCAN] Invalid ssid\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			wifi.ssid.len = strlen(argv[j]);
			strncpy((char *)wifi.ssid.val, argv[j], sizeof(wifi.ssid.val) - 1);
			scan_param.ssid = wifi.ssid.val;
		}
		/* Channel list. */
		else if (0 == strcmp("ch", argv[i])) {
			if ((argc <= j) || (0 == strlen(argv[j]))) {
				RTK_LOGW(NOTAG, "[+WLSCAN] Invalid channel list\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			num_channel = count_get_channel_list(argv[j], NULL);
			if (0 >= num_channel) {
				RTK_LOGW(NOTAG, "[+WLSCAN] Invalid channel list\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			channel_list = (u8 *)rtos_mem_zmalloc(num_channel);
			if (channel_list == NULL) {
				RTK_LOGW(NOTAG, "[+WLSCAN]ERROR: Can not malloc memory for channel list\r\n");
				error_no = RTW_AT_ERR_MEM_ALLOC_FAIL;
				goto end;
			}
			scan_param.channel_list_num = count_get_channel_list(argv[j], channel_list);
			scan_param.channel_list = channel_list;
		}
		/* Invalid input. */
		else {
			RTK_LOGW(NOTAG, "[+WLSCAN] Invalid input\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

	ret = wifi_scan_networks(&scan_param, 1);
	if (ret < RTK_SUCCESS) {
		RTK_LOGW(NOTAG, "[+WLSCAN] wifi_scan_networks ERROR\r\n");
		error_no = RTW_AT_ERR_INVALID_SCAN_PARAM;
		goto end;
	}

	/* get scan results and log them */
	scanned_AP_num = ret;

	if (scanned_AP_num != 0) {
		scanned_AP_list = (struct rtw_scan_result *)rtos_mem_zmalloc(scanned_AP_num * sizeof(struct rtw_scan_result));
		if (scanned_AP_list == NULL) {
			RTK_LOGW(NOTAG, "[+WLSCAN]ERROR: Can not malloc memory for scan result\r\n");
			error_no = RTW_AT_ERR_MEM_ALLOC_FAIL;
			goto end;
		}

		if (wifi_get_scan_records(&scanned_AP_num, scanned_AP_list) < 0) {
			RTK_LOGW(NOTAG, "[+WLSCAN] Get result failed\r\n");
			rtos_mem_free((void *)scanned_AP_list);
			error_no = RTW_AT_ERR_UNKNOWN_ERR;
			goto end;
		}

		for (i = 0; i < scanned_AP_num; i++) {
#if (defined(WIFI_LOGO_CERTIFICATION_CONFIG) && WIFI_LOGO_CERTIFICATION_CONFIG)
			at_printf("[%d],", (i + 1));
#else
			at_printf("%2d, ", (i + 1));
#endif
			scanned_AP_info = &scanned_AP_list[i];
			scanned_AP_info->ssid.val[scanned_AP_info->ssid.len] = 0; /* Ensure the SSID is null terminated */

			print_scan_result(scanned_AP_info);
		}

		rtos_mem_free((void *)scanned_AP_list);
	}

end:
	RTK_LOGI(NOTAG, "\r\n[+WLSCAN] scan_ap_num: %d\r\n", scanned_AP_num);
	rtos_mem_free((void *)channel_list);
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		if (error_no == RTW_AT_ERR_INVALID_PARAM_VALUE) {
			at_wlscan_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

/****************************************************************
AT command process:
	AT+WLRSSI
	Wifi AT Command:
	Get the RSSI value of current network.
	[+WLRSSI]:OK
****************************************************************/
void at_wlrssi(u16 argc, char **argv)
{
	union rtw_phy_stats phy_stats;

	UNUSED(argc);
	UNUSED(argv);

	RTK_LOGI(NOTAG, "[WLRSSI] _AT_WLAN_GET_RSSI_\r\n");
	wifi_get_phy_stats(STA_WLAN_INDEX, NULL, &phy_stats);

	/* cal complement for logs */
	at_printf("rssi = -%d\r\n", (signed char)(0xFF - phy_stats.sta.rssi + 1));
	at_printf("data rssi = -%d\r\n", (signed char)(0xFF - phy_stats.sta.data_rssi + 1));
	at_printf("beacon rssi = -%d\r\n", (signed char)(0xFF - phy_stats.sta.beacon_rssi + 1));
	at_printf(ATCMD_OK_END_STR);
}

static void at_wlcountry_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLCOUNTRY=<country_code>\r\n");
	RTK_LOGI(NOTAG, "\t<country_code>:\t2-char code, e.g. US, CN, JP, 00(World Wide)\r\n");
}

/****************************************************************
AT command process:
	AT+WLCOUNTRY
	Wifi AT Command:
	Set the country code.
	[+WLCOUNTRY]:OK
****************************************************************/
void at_wlcountry(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLCOUNTRY] The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if (argc != 2) {
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		RTK_LOGW(NOTAG, "[+WLCOUNTRY] Input ERROR parameter\r\n");
		goto end;
	}

	if (strlen(argv[1]) != 2 || wifi_set_countrycode((u8 *)argv[1]) != RTK_SUCCESS) {
		error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		RTK_LOGW(NOTAG, "[+WLCOUNTRY] Set country code fail!\r\n");
	}

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_wlcountry_help();
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlstartap_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLSTARTAP=[<type>,<value>,<type>,<value>......]\r\n");
	RTK_LOGI(NOTAG, "\t<type>:\tA string as \"ssid\",\"ch\",\"pw\",\"sec\"\r\n");
	RTK_LOGI(NOTAG, "\t<value>:\tAny type of <ssid>, <ch>, <pw>, <sec>\r\n");
	RTK_LOGI(NOTAG, "\t<ssid>:\tThe ssid of AP, could not be empty\r\n");
	RTK_LOGI(NOTAG, "\t<ch>:\t2G:scope is [1,14], step is 1,5G:scope is [36,177],step is 4.it depends on selected channel set\r\n");
	RTK_LOGI(NOTAG, "\t<sec>:\topen/wep/tkip/wpa2/wpa3\r\n");
	RTK_LOGI(NOTAG, "\t<pw>:\tWith length in [8,64]\r\n");
#ifdef CONFIG_LWIP_LAYER
	RTK_LOGI(NOTAG, "\t<ip>:\tThe ip of AP, default 192.168.43.1\r\n");
	RTK_LOGI(NOTAG, "\t<gw>:\tThe gateway of AP, default 192.168.43.1\r\n");
	RTK_LOGI(NOTAG, "\t<msk>:\tThe netmask of AP, default 255.255.255.0\r\n");
	RTK_LOGI(NOTAG, "\t<pl>:\tThe ip pool of AP\r\n");
#endif
	RTK_LOGI(NOTAG, "\te.g.\r\nAT+WLSTARTAP=ssid,test_ssid,pw,12345678,sec,wpa2\r\n");
}

void get_ip_addr(unsigned char *ip, const char *str)
{
#ifdef CONFIG_LWIP_LAYER
	ip[0] = (unsigned char) inet_addr(str) & 0xff;
	ip[1] = (unsigned char)(inet_addr(str) >> 8) & 0xff;
	ip[2] = (unsigned char)(inet_addr(str) >> 16) & 0xff;
	ip[3] = (unsigned char)(inet_addr(str) >> 24) & 0xff;
#else
	(void) ip;
	(void) str;
#endif
}

/****************************************************************
AT command process:
	AT+WLSTARTAP
	Wifi AT Command:
	Set the wifi soft AP.
	[+WLSTARTAP]:OK
****************************************************************/
void at_wlstartap(u16 argc, char **argv)
{
	int ret = 0, i = 0, j = 0;
	int error_no = RTW_AT_OK;
#ifdef CONFIG_LWIP_LAYER
	struct ip_addr start_ip, end_ip;
	int pool_specified = 0;
#endif
	int timeout = 20;
	struct rtw_wifi_setting *setting = NULL;
	struct rtw_acs_config acs_config = {0};
	acs_config.band = RTW_SUPPORT_BAND_2_4G;

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if ((argc < 2) || (argc > 18)) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] command format error\r\n");
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		goto end;
	}

	/* The parameters appear by pairs, so i += 2. */
	for (i = 1; argc > i; i += 2) {
		j = i + 1;  /* next i. */
		/* SSID */
		if (0 == strcmp("ssid", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) == 0) || (strlen(argv[j]) > RTW_ESSID_MAX_SIZE)) {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid SSID length\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			ap.ssid.len = strlen(argv[j]);
			strncpy((char *)ap.ssid.val, argv[j], sizeof(ap.ssid.val) - 1);
		}
		/* password */
		else if (0 == strcmp("pw", argv[i])) {
			if ((argc <= j) || (0 == strlen(argv[j])) || (128 < strlen(argv[j]))) {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid password\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}

			ap.password_len = strlen(argv[j]);
			strncpy((char *)password, argv[j], sizeof(password) - 1);
			ap.password = password;
		}
		/* Security */
		else if (0 == strcmp("sec", argv[i])) {
			if (argc > j) {
				if (0 == strcmp("open", argv[j])) {
					security = 0;
				} else if (0 == strcmp("wep", argv[j])) {
					security = 1;
				} else if (0 == strcmp("tkip", argv[j])) {
					security = 2;
				} else if (0 == strcmp("wpa2", argv[j])) {
					security = 3;
				} else if (0 == strcmp("wpa3", argv[j])) {
					security = 4;
				} else {
					RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid security value\r\n");
					error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
					goto end;
				}
			}
		}
		/* channel */
		else if (0 == strcmp("ch", argv[i])) {
			if ((argc > j) && (0 != strlen(argv[j]))) {
				ap.channel = atoi(argv[j]);
			}
		}
		/* band */
		else if (0 == strcmp("band", argv[i])) {
			if (argc > j) {
				if (0 == strcmp("2g", argv[j])) {
					acs_config.band = RTW_SUPPORT_BAND_2_4G;
				} else if (0 == strcmp("5g", argv[j])) {
					acs_config.band = RTW_SUPPORT_BAND_5G;
				} else if (0 == strcmp("2g_5g", argv[j])) {
					acs_config.band = RTW_SUPPORT_BAND_2_4G_5G_BOTH;
				} else {
					RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid band value\r\n");
					error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
					goto end;
				}
			}
		}
#ifdef CONFIG_LWIP_LAYER
		/* ip */
		else if (0 == strcmp("ip", argv[i])) {
			if (argv[j] != NULL && inet_addr(argv[j]) != IPADDR_NONE) {
				get_ip_addr(ap_ip, argv[j]);
				get_ip_addr(ap_gw, argv[j]);
			} else {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid ip value\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		} else if (0 == strcmp("pl", argv[i])) {
			if (argv[j] != NULL && inet_addr(argv[j]) != IPADDR_NONE) {
				ip_addr_set_ip4_u32(&start_ip, inet_addr(argv[j]));
			} else {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid start ip value\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}

			if (argv[j + 1] != NULL && inet_addr(argv[j + 1]) != IPADDR_NONE) {
				ip_addr_set_ip4_u32(&end_ip, inet_addr(argv[j + 1]));
			} else {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid end ip value\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}

			pool_specified = 1;
			i += 1;
		} else if (0 == strcmp("gw", argv[i])) {
			if (argv[j] != NULL && inet_addr(argv[j]) != IPADDR_NONE) {
				get_ip_addr(ap_gw, argv[j]);
			} else {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid gateway value\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		} else if (0 == strcmp("msk", argv[i])) {
			if (argv[j] != NULL && inet_addr(argv[j]) != IPADDR_NONE) {
				get_ip_addr(ap_netmask, argv[j]);
			} else {
				RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid netmask value\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		}
#endif
		/* Invalid input. */
		else {
			RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid parameter type\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

	/* Check SSID */
	if (ap.ssid.val[0] == 0) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] Empty SSID here\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	/* Check password */
	if (ap.password == NULL) {
		ap.security_type = RTW_SECURITY_OPEN;
	} else {
		if (ap.password_len <= RTW_WPA2_MAX_PSK_LEN &&
			ap.password_len >= RTW_MIN_PSK_LEN) {
			ap.security_type = RTW_SECURITY_WPA2_AES_PSK;
		} else if (ap.password_len <= RTW_WPA3_MAX_PSK_LEN &&
				   ap.password_len >= RTW_WPA2_MAX_PSK_LEN) {
			ap.security_type = RTW_SECURITY_WPA3_AES_PSK;
		} else if (ap.password_len == 5) {
			ap.security_type = RTW_SECURITY_WEP_PSK;
		} else {
			RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid password saved\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

	/* Check security */
	if (security == 0) {
		ap.security_type = RTW_SECURITY_OPEN;
	} else if (security == 1) {
		ap.security_type = RTW_SECURITY_WEP_PSK;
	} else if (security == 2) {
		ap.security_type = RTW_SECURITY_WPA2_TKIP_PSK;
	} else if (security == 3) {
		ap.security_type = RTW_SECURITY_WPA2_AES_PSK;
	} else if (security == 4) {
		ap.security_type = RTW_SECURITY_WPA3_AES_PSK;
	}
	if ((security > 0) && (ap.password == NULL)) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] Invalid password, please input it\r\n");
		error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		goto end;
	}

	if ((security == 0) && (ap.password != NULL)) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] err: sec is open, but password != null\r\n");
		error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		goto end;
	}

#ifdef CONFIG_LWIP_LAYER
	dhcps_deinit(pnetif_ap);
	lwip_clear_ip(SOFTAP_WLAN_INDEX);
#endif

	if (ap.channel == 0) {
		ret = wifi_acs_find_ideal_channel(&acs_config, &ap.channel);
		if (ret != RTK_SUCCESS) {
			ap.channel = (acs_config.band == RTW_SUPPORT_BAND_2_4G) ? 6 : 36;
			RTK_LOGW(NOTAG, "[+WLSTARTAP] Auto channel select fail, use default channel %d\r\n", ap.channel);
		} else {
			RTK_LOGI(NOTAG, "[+WLSTARTAP] Auto channel select %d\r\n", ap.channel);
		}
	}

	/* Starting ...... */
	wifi_stop_ap();
	ret = wifi_start_ap(&ap);
	if (ret < 0) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] wifi_start_ap failed\r\n");
		error_no = RTW_AT_ERR_SAP_START_FAILED;
		goto end;
	}

	setting = rtos_mem_zmalloc(sizeof(struct rtw_wifi_setting));
	if (setting == NULL) {
		RTK_LOGW(NOTAG, "[+WLSTARTAP] memory failed for setting\r\n");
		error_no = RTW_AT_ERR_MEM_ALLOC_FAIL;
		goto end;
	}

	/* error_no = RTW_AT_ERR_SAP_START_FAILED means time out. */
	error_no = RTW_AT_ERR_SAP_START_FAILED;
	while (timeout > 0) {
		wifi_get_setting(SOFTAP_WLAN_INDEX, setting);
		if (strlen((char *)setting->ssid) > 0) {
			if (strcmp((char *) setting->ssid, (char *)ap.ssid.val) == 0) {
				RTK_LOGI(NOTAG, "[+WLSTARTAP] %s started\n", ap.ssid.val);
				error_no = 0;
				break;
			}
		}

		/* Delay 1s */
		rtos_time_delay_ms(1000);
		timeout--;
	}

#ifdef CONFIG_LWIP_LAYER
	lwip_alloc_ip(NETIF_WLAN_AP_INDEX);
	dhcps_init(pnetif_ap);
	if (pool_specified) {
		dhcps_set_addr_pool(pnetif_ap, 1, &start_ip, &end_ip);
	}
	dhcps_start(pnetif_ap);
#endif

end:
	rtos_mem_free((void *)setting);
	init_wifi_struct();
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
#ifdef CONFIG_LWIP_LAYER
		dhcps_deinit(pnetif_ap);
#endif
		wifi_stop_ap();
		if (error_no >= RTW_AT_ERR_REQUIRED_PARAM_MISS && error_no <= RTW_AT_ERR_PARAM_NUM_ERR) {
			at_wlstartap_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

/****************************************************************
AT command process:

	AT+WLSTOPAP
	Wifi AT Command:
	Set the wifi soft AP.
	[+WLSTOPAP]:OK
****************************************************************/
void at_wlstopap(u16 argc, char **argv)
{
	UNUSED(argc);
	UNUSED(argv);

#ifdef CONFIG_LWIP_LAYER
	dhcps_deinit(pnetif_ap);
#endif
	wifi_stop_ap();
	at_printf(ATCMD_OK_END_STR);
}

/****************************************************************
AT command process:
	AT+WLSTATE
	Wifi AT Command:
	Get the parameters of network.
	[+WLSTATE]:OK
****************************************************************/
void at_wlstate(u16 argc, char **argv)
{
	int i = 0;
#ifdef CONFIG_LWIP_LAYER
	u8 *mac = lwip_get_mac(NETIF_WLAN_STA_INDEX);
	u8 *ip = lwip_get_ip(NETIF_WLAN_STA_INDEX);
	u8 *gw = lwip_get_gw(NETIF_WLAN_STA_INDEX);
	u8 *msk = lwip_get_mask(NETIF_WLAN_STA_INDEX);
#endif
	struct rtw_wifi_setting *p_wifi_setting = NULL;

	UNUSED(argc);
	UNUSED(argv);

	p_wifi_setting = (struct rtw_wifi_setting *)rtos_mem_zmalloc(sizeof(struct rtw_wifi_setting));
	if (p_wifi_setting == NULL) {
		RTK_LOGW(NOTAG, "[+WLSTATE]: alloc p_wifi_setting fail \r\n");
		at_printf(ATCMD_ERROR_END_STR, 1);
		return;
	}

	RTK_LOGI(NOTAG, "[+WLSTATE]: _AT_WLAN_INFO_\r\n");
	for (i = 0; i < WLAN_NET_IF_NUM; i++) {
		if (wifi_is_running(i)) {
#ifdef CONFIG_LWIP_LAYER
			mac = lwip_get_mac(i);
			ip = lwip_get_ip(i);
			gw = lwip_get_gw(i);
			msk = lwip_get_mask(i);
#endif
			at_printf("WLAN%d Status: Running\r\n",  i);
			at_printf("==============================\r\n");

			wifi_get_setting(i, p_wifi_setting);
			print_wifi_setting(i, p_wifi_setting);

#ifdef CONFIG_LWIP_LAYER
			at_printf("Interface (%d)\r\n", i);
			at_printf("==============================\r\n");
			at_printf("MAC => %02x:%02x:%02x:%02x:%02x:%02x\r\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]) ;
			at_printf("IP  => %d.%d.%d.%d\r\n", ip[0], ip[1], ip[2], ip[3]);
			at_printf("GW  => %d.%d.%d.%d\r\n", gw[0], gw[1], gw[2], gw[3]);
			at_printf("MSK  => %d.%d.%d.%d\r\n\r\n", msk[0], msk[1], msk[2], msk[3]);
#endif
			if (p_wifi_setting->mode == RTW_MODE_AP || i == 1) {
				unsigned int client_number;
				struct rtw_client_list client_info = {0};
				union rtw_phy_stats phy_stats = {0};
				wifi_ap_get_connected_clients(&client_info);

				at_printf("Associated Client List:\r\n");
				at_printf("==============================\r\n");

				if (client_info.count == 0) {
					at_printf("Client Num: %d\r\n\r\n", client_info.count);
				} else {
					at_printf("Client Num: %d\r\n", client_info.count);
					for (client_number = 0; client_number < client_info.count; client_number++) {
						at_printf("Client %d:\r\n", client_number + 1);
						u8 *mac = client_info.mac_list[client_number].octet;
						u8 ip_addr4 = dhcps_search_client_ip(pnetif_ap, mac);
						if (ip_addr4) {
							at_printf("IPv4 address: %d.%d.%d.%d, ", gw[0], gw[1], gw[2], ip_addr4);
							at_printf("MAC address: %02x:%02x:%02x:%02x:%02x:%02x, ", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
							wifi_get_phy_stats(SOFTAP_WLAN_INDEX, mac, &phy_stats);
							at_printf("RSSI: %d", phy_stats.ap.data_rssi);
							at_printf("\r\n");
						}
					}
				}
			}
		}
	}

	/* show the ethernet interface info */
#ifdef CONFIG_LWIP_LAYER
#if defined(CONFIG_LWIP_ETHERNET)
	mac = (uint8_t *)(pnetif_eth->hwaddr);
	ip = (uint8_t *) & (pnetif_eth->ip_addr);
	gw = (uint8_t *) & (pnetif_eth->gw);
	msk = (uint8_t *) & (pnetif_eth->netmask);
	at_printf("Interface ethernet\r\n");
	at_printf("==============================\r\n");
	at_printf("MAC => %02x:%02x:%02x:%02x:%02x:%02x\r\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]) ;
	at_printf("IP  => %d.%d.%d.%d\r\n", ip[0], ip[1], ip[2], ip[3]);
	at_printf("GW  => %d.%d.%d.%d\r\n", gw[0], gw[1], gw[2], gw[3]);
	at_printf("MSK  => %d.%d.%d.%d\r\n\r\n", msk[0], msk[1], msk[2], msk[3]);
#endif /* CONFIG_LWIP_ETHERNET */

#if defined(CONFIG_LWIP_USB_ETHERNET)
	mac = (uint8_t *)(pnetif_usb_eth->hwaddr);
	ip = (uint8_t *) & (pnetif_usb_eth->ip_addr);
	gw = (uint8_t *) & (pnetif_usb_eth->gw);
	msk = (uint8_t *) & (pnetif_usb_eth->netmask);
	at_printf("Interface usb ethernet\r\n");
	at_printf("==============================\r\n");
	at_printf("MAC => %02x:%02x:%02x:%02x:%02x:%02x\r\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]) ;
	at_printf("IP  => %d.%d.%d.%d\r\n", ip[0], ip[1], ip[2], ip[3]);
	at_printf("GW  => %d.%d.%d.%d\r\n", gw[0], gw[1], gw[2], gw[3]);
	at_printf("MSK  => %d.%d.%d.%d\r\n\r\n", msk[0], msk[1], msk[2], msk[3]);
#endif /* CONFIG_LWIP_USB_ETHERNET */
#endif /* CONFIG_LWIP_LAYER */

	rtos_mem_free((void *)p_wifi_setting);

	at_printf(ATCMD_OK_END_STR);
}

static void at_wlreconn_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLRECONN=<command>,<parameter>\r\n");
	RTK_LOGI(NOTAG, "<command>:\tauto: auto reconnect when wifi disconnect or connect fail\r\n");
	RTK_LOGI(NOTAG, "\t<parameter>:\t0: disable auto-reconnect, 1: enable auto-reconnect\r\n");
	RTK_LOGI(NOTAG, "<command>:\tfast: fast reconnect when wifi power on\r\n");
	RTK_LOGI(NOTAG, "\t<parameter>:\t0: clear stored flash data and disable fast reconnect, 1: enable fast reconnect\r\n");

}

/****************************************************************
AT command process:
	AT+WLRECONN
	Wifi AT Command:
	Set auto-connection.
	[+WLRECONN]:OK
****************************************************************/
void at_wlreconn(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	int mode = 0;

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLRECONN] The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if (argc != 3 || argv[1] == NULL || argv[2] == NULL) {
		RTK_LOGW(NOTAG, "[+WLRECONN] Invalid parameter number\r\n");
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		goto end;
	}

	mode = atoi(argv[2]);
	if (0 == strcmp("auto", argv[1])) {
		if (mode == 0) {
			RTK_LOGI(NOTAG, "[+WLRECONN] Disable autoreconnect\r\n");
			wifi_set_autoreconnect(0);
		} else if (mode == 1) {
			RTK_LOGI(NOTAG, "[+WLRECONN] Enable autoreconnect\r\n");
			wifi_set_autoreconnect(1);
		} else {
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		}
	} else if (0 == strcmp("fast", argv[1])) {
		extern void wifi_fast_connect_enable(unsigned char enable);
		if (mode == 0) {
			extern int32_t rt_kv_delete(const char *key);
			RTK_LOGI(NOTAG, "[+WLRECONN] Erase wifi flash and disable fast reconnect\r\n");
			rt_kv_delete("wlan_data");
			wifi_fast_connect_enable(0);
		} else if (mode == 1) {
			RTK_LOGI(NOTAG, "[+WLRECONN] Enable fast reconnect\r\n");
			wifi_fast_connect_enable(1);
		} else {
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		}
	} else {
		error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
	}

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_wlreconn_help();
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

static void at_wlpromisc_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLPROMISC=<enable>[,<all_apall>]\r\n");
	RTK_LOGI(NOTAG, "\t<enable>:\t\"enable\" or \"disable\"\r\n");
	RTK_LOGI(NOTAG, "\t<all_apall>:\t\"all\" or \"apall\" only when enabled\r\n");
}

static u8 at_wlpromisc_cb(struct rtw_rx_pkt_info *pkt_info)
{
	UNUSED(pkt_info);
	static u32 time = 0;
	static u32 pkt_cnt = 0;
	int time_diff;

	if (0 == time) {
		time = rtos_time_get_current_system_time_ms();
	}
	pkt_cnt++;
	time_diff = rtos_time_get_current_system_time_ms() - time;
	if (time_diff > 1000) {
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "recv %d pkts in %d ms\r\n", pkt_cnt, time_diff);
		pkt_cnt = 0;
		time = rtos_time_get_current_system_time_ms();
	}

	return RTW_PROMISC_NEED_DRV_HDL;
}

/****************************************************************
AT command process:
	AT+WLPROMISC
	Wifi AT Command:
	[+WLPROMISC]:OK
****************************************************************/
void at_wlpromisc(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	struct rtw_promisc_para promisc_para;
	u32 status;

	memset(&promisc_para, 0, sizeof(struct rtw_promisc_para));

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[WLPROMISC]: The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if (argc > 1) {
		if (strlen(argv[1]) == 0) {
			RTK_LOGW(NOTAG, "[WLPROMISC]: Input ERROR parameter\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
		if (strcmp((char *)argv[1], "enable") == 0) {
			if (argc != 3 || argv[2] == NULL) {
				RTK_LOGW(NOTAG, "[WLPROMISC]: Should be filter mode here\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			status = ENABLE;
			if (strcmp((char *)argv[2], "all") == 0) {
				promisc_para.filter_mode = RTW_PROMISC_FILTER_ALL_PKT;
			} else if (strcmp((char *)argv[2], "apall") == 0) {
				promisc_para.filter_mode = RTW_PROMISC_FILTER_AP_ALL;
			} else {
				RTK_LOGW(NOTAG, "[WLPROMISC]: WRONG filter mode\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		} else if (strcmp((char *)argv[1], "disable") == 0) {
			status = DISABLE;
		} else {
			RTK_LOGW(NOTAG, "[WLPROMISC]: ERROR parameter\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
		promisc_para.callback = at_wlpromisc_cb;
		wifi_promisc_enable(status, &promisc_para);
	}

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_wlpromisc_help();
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

static void at_wldbg_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLDBG=<command>[,<parameters>]\r\n");
}

/****************************************************************
AT command process:
	AT+WLDBG
	Wifi AT Command:
	[+WLDBG]:OK
****************************************************************/
void at_wldbg(u16 argc, char **argv)
{
	char buf[64] = {0};
	int error_no = RTW_AT_OK;
	int ret = 0;

	RTK_LOGI(NOTAG, "[WLDBG]: _AT_WLAN_IWPRIV_\r\n");

	// Check parameters
	if (argc < 2 || argv[1] == NULL) {
		RTK_LOGW(NOTAG, "[WLDBG]Usage: AT+WLDBG=COMMAND[,PARAMETERS]\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

#ifdef CONFIG_WHC_HOST
#if defined(CONFIG_IEEE80211R) && defined(CONFIG_WIFI_11R_ENABLE)
	if (!strcmp("sta_reassoc", argv[1])) {
		ret = rtw_ft_reassoc_dbg(argc - 2, &argv[2]);
		if (ret != RTK_SUCCESS) {
			error_no = RTW_AT_ERR_UNKNOWN_ERR;
		}
		goto end;
	}
#endif
#endif
	// Construct command string
	u32 pos = 0;
	for (int i = 1; i < argc && pos < sizeof(buf) - 1; i++) {
		int len = strlen(argv[i]);
		if (pos > 0) {
			buf[pos++] = ' ';  // Separate parameters with space
		}
		strncpy(buf + pos, argv[i], sizeof(buf) - pos - 1);
		pos += len;
	}
	buf[sizeof(buf) - 1] = '\0';  // Ensure null-terminated string

	// Execute command
#ifdef CONFIG_WHC_HOST
	if (!memcmp(buf, "dp_log", strlen("dp_log"))) {
		wifi_set_dbg_dp_log(buf);
	}
	ret = whc_host_api_iwpriv_command(buf, strlen(buf) + 1, 1);
#else
	ret = rtw_iwpriv_command(STA_WLAN_INDEX, buf, 1);
#endif
	if (ret != RTK_SUCCESS) {
		RTK_LOGW(NOTAG, "[WLDBG] Failed while iwpriv\r\n");
		error_no = RTW_AT_ERR_UNKNOWN_ERR;
		goto end;
	}

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		if (error_no == RTW_AT_ERR_REQUIRED_PARAM_MISS) {
			at_wldbg_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

#ifdef CONFIG_WPS
static void at_wlwps_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLWPS=<pbc_pin>\r\n");
}

/****************************************************************
AT command process:
	AT+WLWPS
	Wifi AT Command:
	[+WLWPS]:OK
****************************************************************/
void at_wlwps(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
#if defined(CONFIG_ENABLE_WPS) && CONFIG_ENABLE_WPS
	char *wps_argv[4];
	if (argc == 1) {
		RTK_LOGW(NOTAG, "[WLWPS]: The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if (argc < 2 || strlen(argv[1]) == 0) {
		RTK_LOGW(NOTAG, "[WLWPS]: Should be pbc or pin here\r\n");
		error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		goto end;
	}

	wps_argv[0] = "wifi_wps";
	wps_argv[1] = argv[1];
	wps_argv[2] = argv[2];  /* Maybe NULL, but does not matter. */
	error_no = cmd_wps(argc, wps_argv);
#else
	UNUSED(argc);
	UNUSED(argv);

	RTK_LOGW(NOTAG, "[WLWPS]: Not supported\r\n");
	error_no = RTW_AT_ERR_FUNC_NOT_SUPPORT;
	goto end;
#endif

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		if (error_no == RTW_AT_ERR_REQUIRED_PARAM_MISS || error_no == RTW_AT_ERR_INVALID_PARAM_VALUE) {
			at_wlwps_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}
#endif

#ifdef CONFIG_WIFI_P2P_ENABLE
static void at_wlp2p_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLP2PCONN=[<type>,<value>,<type>,<value>......]\n\r");
	RTK_LOGI(NOTAG, "\t<type>:\tA string as \"peer\",\"pbc\",\"pin_keypad\",\"pin_display\",\"go_intent\"\r\n");
	RTK_LOGI(NOTAG,
			 "\t<value>:\tIf the <type> is \"pbc\",\"pin_display\", the value can be omitted. Otherwise, it should be <peer>, <pin_keypad>, <go_intent>\r\n");
	RTK_LOGI(NOTAG, "\t<peer>:\thex-number string with colons to indicate the mac address of peer device, e.g. 1a:2b:3c:4d:5e:6f\r\n");
	RTK_LOGI(NOTAG, "\t<pin_keypad>:\t8-digit PIN code\n\r");
	RTK_LOGI(NOTAG, "\t<go_intent>:\tindicate the intent to become GO, must be 0~15, if absent, it will be a random value\n\r");
}

void at_wlp2p_start(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	int listen_ch = 0;
	int op_ch = 0;
	u32 r = 0;
	int i;
	u8 band_type;
	char *ssid_postfix = "-REALTEKDEV";

	RTK_LOGI(NOTAG, "[+WLP2PSTART]: _AT_P2P_START_\n\r");

	for (i = 1; i < argc; i += 2) {
		if (os_strcmp(argv[i], "listen_ch") == 0) {
			listen_ch = atoi(argv[i + 1]);

			/* listen channel: ch1,6,11 for 2.4G */
			if (listen_ch != 1 && listen_ch != 6 && listen_ch != 11) {
				RTK_LOGA(NOTAG, "[+WLP2PSTART] Invalid listen ch,should be 1,6,11\r\n\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		} else if (os_strcmp(argv[i], "op_ch") == 0) {
			op_ch = atoi(argv[i + 1]);

			wifi_get_band_type(&band_type);
			if (op_ch >= 36 && (band_type & RTW_SUPPORT_BAND_5G) == 0) {
				RTK_LOGE(NOTAG, "[+WLP2PSTART] Invalid operating ch, not support 5g!\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		} else if (os_strcmp(argv[i], "ssid_postfix") == 0) {
			ssid_postfix = argv[i + 1];
		} else {
			RTK_LOGA(NOTAG, "[+WLP2PSTART] Unknown parameters!\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			return;
		}
	}

	if (listen_ch == 0) {
		r = _rand();
		listen_ch = 1 + (r % 3) * 5;
	}
	if (op_ch == 0) {
		r = _rand();
		op_ch = 1 + (r % 3) * 5;
	}

	wifi_p2p_init(lwip_get_mac(0), listen_ch, op_ch, ssid_postfix);

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlp2p_stop(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;

	UNUSED(argc);
	UNUSED(argv);

	RTK_LOGI(NOTAG, "[+WLP2PSTOP]: _AT_P2P_STOP_\n\r");
	wifi_p2p_deinit();

	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlp2p_autogo(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	char *dev_name = "Ameba1234";	// max strlen 32
	char *manufacturer = "by customer";	// max strlen 64
	char *model_name = "customer";	// max strlen 32
	char *model_number = "v2.0";	// max strlen 32
	char *serial_number = "9";	// max strlen 32
	u8 pri_dev_type[8] = {0x00, 0x0A, 0x00, 0x50, 0xF2, 0x04, 0x00, 0x01};	// category ID:0x00,0x0A; sub category ID:0x00,0x01
	struct p2p_auto_go_params *param = NULL;
	enum p2p_wps_method wps_method = WPS_PBC;
	int i = 0, j = 0;

	RTK_LOGI(NOTAG, "[+WLP2PGO]: _AT_P2P_AUTO_GO_START_\n\r");

	if (wifi_p2p_check_role(P2P_R_DISABLE)) {
		RTK_LOGW(NOTAG, "[+WLP2PGO] P2P not started\r\n");
		error_no = RTW_AT_ERR_NOT_STARTED;
		goto end;
	}

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLP2PGO] The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if ((argc < 2) || (argc > 9)) {
		RTK_LOGW(NOTAG, "[+WLP2PGO] command format error\r\n");
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		goto end;
	}

	param = rtos_mem_zmalloc(sizeof(struct p2p_auto_go_params));
	param->channel = 6;

	for (i = 1; argc > i; i += 2) {
		j = i + 1;  /* next i. */
		/* SSID */
		if (0 == strcmp("ssid", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) == 0) || (strlen(argv[j]) > RTW_ESSID_MAX_SIZE)) {
				RTK_LOGW(NOTAG, "[+WLP2PGO] Invalid SSID length\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			if (strncmp(argv[j], P2P_WILDCARD_SSID, P2P_WILDCARD_SSID_LEN)) {
				RTK_LOGW(NOTAG, "[+WLP2PGO] Invalid SSID, should be prefixed with \"DIRECT-\"\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			param->ssid.len = strlen(argv[j]);
			strncpy((char *)param->ssid.val, argv[j], param->ssid.len);
		}
		/* password */
		else if (0 == strcmp("pw", argv[i])) {
			if ((argc <= j) || (0 == strlen(argv[j])) || (128 < strlen(argv[j]))) {
				RTK_LOGW(NOTAG, "[+WLP2PGO] Invalid password\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}

			param->password_len = strlen(argv[j]);
			strncpy((char *)password, argv[j], sizeof(password) - 1);
			param->password = password;
		}
		/* channel */
		else if (0 == strcmp("ch", argv[i])) {
			if ((argc > j) && (0 != strlen(argv[j]))) {
				param->channel = atoi(argv[j]);
			}
		}
		/* WPS method: "pbc" (default) or "pin" (GO displays PIN, peer enters it) */
		else if (0 == strcmp("wps", argv[i])) {
			if ((argc <= j) || (0 == strcmp("pbc", argv[j]))) {
				wps_method = WPS_PBC;
			} else if (0 == strcmp("pin", argv[j])) {
				wps_method = WPS_PIN_DISPLAY;
			} else {
				RTK_LOGW(NOTAG, "[+WLP2PGO] wps should be \"pbc\" or \"pin\"\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
		} else {
			RTK_LOGW(NOTAG, "[+WLP2PGO] Invalid parameter type\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

	param->dev_name = dev_name;
	param->manufacturer = manufacturer;
	param->model_name = model_name;
	param->model_number = model_number;
	param->serial_number = serial_number;
	param->pri_dev_type = pri_dev_type;
	param->wps_method = wps_method;

	if (wifi_p2p_start_auto_go(param) < 0) {
		RTK_LOGI(NOTAG, "\r\n[+WLP2PGO]: start p2p go fail.\n\r");
		error_no = RTW_AT_ERR_P2P_GO_START_FAILED;
	}

end:
	if (param) {
		rtos_mem_free(param);
	}

	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlp2p_connect(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	enum p2p_wps_method config_method = WPS_PBC;
	struct p2p_connect_params params = {0};
	u8 dest[ETH_ALEN];
	int go_intent = -1;
	int i = 0;

	RTK_LOGI(NOTAG, "[+WLP2PCONN]: _AT_P2P_CONNECT_\n\r");

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLP2PCONN]: The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	for (i = 1; i < argc;) {
		if (os_strcmp(argv[i], "peer") == 0) {
			if (argv[i + 1] == NULL) {
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			os_sscanf(argv[i + 1], MAC_FMT, (int *)&dest[0], (int *)&dest[1], (int *)&dest[2],
					  (int *)&dest[3], (int *)&dest[4], (int *)&dest[5]);
			i += 2;
		} else if (os_strcmp(argv[i], "pbc") == 0) {
			config_method = WPS_PBC;
			i++;
		} else if (os_strcmp(argv[i], "pin_keypad") == 0) {
			config_method = WPS_PIN_KEYPAD;
			if (argv[i + 1] == NULL) {
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			params.pin = argv[i + 1];
			i += 2;
		} else if (os_strcmp(argv[i], "pin_display") == 0) {
			config_method = WPS_PIN_DISPLAY;
			i++;
		} else if (os_strcmp(argv[i], "go_intent") == 0) {
			if (argv[i + 1] == NULL) {
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			go_intent = atoi(argv[i + 1]) % 16;
			i += 2;
		} else if (os_strcmp(argv[i], "join") == 0) {
			params.join = TRUE;
			i++;
		} else {
			RTK_LOGA(NOTAG, "Unknown parameters!\n");
			return;
		}
	}

	if (go_intent == -1) {
		go_intent = _rand() % 16; /*0-15*/
	}

	params.dest = dest;
	params.config_method = config_method;
	params.go_intent = go_intent;
	params.timeout_sec = 30;
	params.pd_before_go_neg = 0;

	wifi_p2p_connect_cmd(&params);

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		if (error_no == RTW_AT_ERR_REQUIRED_PARAM_MISS || error_no == RTW_AT_ERR_INVALID_PARAM_VALUE) {
			at_wlp2p_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlp2p_disconnect(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;

	UNUSED(argc);
	UNUSED(argv);

	RTK_LOGI(NOTAG, "[+WLP2PDISCONN]: _AT_P2P_DISCONNECT_\n\r");
	wifi_p2p_disconnect();

	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlp2p_find(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	u32 timeout = 30; //seconds

	RTK_LOGI(NOTAG, "[+WLP2PFIND]: _AT_P2P_FIND_\n\r");

	if (argc == 2) {
		timeout = os_atoi(argv[1]);
		RTK_LOGA(NOTAG, "\r\n%s(): timeout=%d\n", __func__, timeout);
	}

	wifi_p2p_find(timeout);

	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}

void at_wlp2p_peers(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;

	UNUSED(argc);
	UNUSED(argv);

	RTK_LOGI(NOTAG, "[+WLP2PPEERS]: _AT_P2P_PEERS_\n\r");
	if (wifi_p2p_show_peers() != RTK_SUCCESS) {
		RTK_LOGW(NOTAG, "[+WLP2PPEERS] P2P not started\r\n");
		error_no = RTW_AT_ERR_NOT_STARTED;
	}

	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}
#endif

static void at_wlps_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLPS=<mode>,<enable>[,<mode>,<enable>]");
	RTK_LOGI(NOTAG, "\t<mode>:\tShould be either \"lps\" or \"ips\"\r\n");
	RTK_LOGI(NOTAG, "\t<enable>:\t0: disable, 1: enable\r\n");
}

/****************************************************************
AT command process:
	AT+WLPS
	Wifi AT Command:
	[+WLPS]:OK
****************************************************************/
void at_wlps(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;
	int i = 0, j = 0;
	int ps_en;

	RTK_LOGI(NOTAG, "[WLPS]: _AT_WLAN_POWER_SAVE_MODE_\r\n");

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[WLPS] Usage: AT+WLPS=lps/ips[mode]\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if (argc < 3) {
		RTK_LOGW(NOTAG, "[WLPS] Usage: AT+WLPS=lps/ips/[mode]\r\n");
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		goto end;
	}

	for (i = 1; argc > i; i += 2) {
		j = i + 1;  /* Next i. */
		if (strcmp(argv[i], "lps") == 0) {
			if ((argc <= j) || (strlen(argv[j]) == 0)) {
				RTK_LOGW(NOTAG, "[WLPS] Invalid parameter");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			ps_en = atoi(argv[j]);
			wifi_set_lps_enable(ps_en);
			RTK_LOGW(NOTAG, "lps %s\r\n", (ps_en == 0) ? "disable" : "enable");
		} else if (strcmp(argv[i], "ips") == 0) {
			if ((argc <= j) || (strlen(argv[j]) == 0)) {
				RTK_LOGW(NOTAG, "[WLPS] Invalid parameter");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			ps_en = atoi(argv[j]);
			wifi_set_ips_internal(ps_en);
			RTK_LOGW(NOTAG, "ips %s\r\n", (ps_en == 0) ? "disable" : "enable");
		} else {
			RTK_LOGW(NOTAG, "[WLPS] Invalid parameter");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_wlps_help();
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}
#endif /* CONFIG_WLAN */

#ifdef CONFIG_LWIP_LAYER
static void at_wlstaticip_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLSTATICIP=<ip_addr>[,<gateway>,<netmask>]\r\n");
	RTK_LOGI(NOTAG, "\tThe <gateway> and <netmask> should be absent or present together\r\n");
}

/****************************************************************
AT command process:
	AT+WLSTATICIP
	Wifi AT Command:
	Set static IP address.
	[+WLSTATICIP]:OK
****************************************************************/
void at_wlstaticip(u16 argc, char **argv)
{
	int error_no = RTW_AT_OK;

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLSTATICIP]: The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if (argc != 2 && argc != 4) {
		RTK_LOGW(NOTAG, "[+WLSTATICIP]: Invalid parameter number\r\n");
		error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
		goto end;
	}

	/* Static IP will be set in lwip_request_ip(NETIF_WLAN_STA_INDEX). */
	user_static_ip.use_static_ip = 1;
	user_static_ip.addr = PP_HTONL(inet_addr(argv[1]));
	if (argc == 4) {
		user_static_ip.gw = PP_HTONL(inet_addr(argv[2]));
		user_static_ip.netmask = PP_HTONL(inet_addr(argv[3]));
	}

end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_wlstaticip_help();
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}
#endif /* CONFIG_LWIP_LAYER */

#ifdef CONFIG_CSI
static void wifi_csi_param_dump(struct rtw_csi_action_parm *csi_param)
{
	RTK_LOGI(NOTAG, "csi act params: grp_num = %d [0-num_1;1-num_2;2-num_4;3-num_8]\n", csi_param->group_num);
	RTK_LOGI(NOTAG, "csi act params: accuracy = %d [0-1B;1-2B]\n", csi_param->accuracy);
	RTK_LOGI(NOTAG, "csi act params: alg_opt = %d [0-LS;1-Smo]\n", csi_param->alg_opt);
	RTK_LOGI(NOTAG, "csi act params: ch_opt = %d [0-legacy;1-non legacy]\n", csi_param->ch_opt);
	RTK_LOGI(NOTAG, "csi act params: csi_role = %d[0-trx;1-tx;2-rx]\n", csi_param->csi_role);
	RTK_LOGI(NOTAG, "csi act params: trig_frame_mgnt = 0x%x\n", csi_param->trig_frame_mgnt);
	RTK_LOGI(NOTAG, "csi act params: trig_frame_ctrl = 0x%x\n", csi_param->trig_frame_ctrl);
	RTK_LOGI(NOTAG, "csi act params: trig_frame_data = 0x%x\n", csi_param->trig_frame_data);
	RTK_LOGI(NOTAG, "csi act params: multi_type = %d [0-uc csi triggering frame;1-bc csi triggering frame]\n", csi_param->multi_type);

	RTK_LOGI(NOTAG, "csi act params: mode = %d [0-rx normal;1-rx ndp;2-rx rsp]\n", csi_param->mode);
	RTK_LOGI(NOTAG, "csi act params: enable = %d [0-dis;1-en]\n", csi_param->enable);
	RTK_LOGI(NOTAG, "csi act params: period = %d [units:320us]\n", csi_param->trig_period);
	RTK_LOGI(NOTAG, "csi act params: rate = %d [mgn_rate]\n", csi_param->data_rate);
	RTK_LOGI(NOTAG, "csi act params: bw = %d [0-20M;1-40M]\n", csi_param->data_bw);
	RTK_LOGI(NOTAG, "csi act params: trig_flag = %d\n", csi_param->trig_flag);
	RTK_LOGI(NOTAG, "csi act params: trig_addr = " MAC_FMT "\n", MAC_ARG(csi_param->mac_addr));
}

static void at_wlcsi_help(void)
{
	RTK_LOGI(NOTAG, "\r\n");
	RTK_LOGI(NOTAG, "AT+WLCSI=[<type>,<value>,<type>,<value>......]\r\n");
	RTK_LOGI(NOTAG,
			 "\t<type>:\tA string as \"mode\",\"trig_period\",\"data_rate\",\"mac_addr\",\"trig_flag\",\"enable\",\"multi_type\",\"group_num\",\"accuracy\\r\n");
	RTK_LOGI(NOTAG, "\t<value>:\tAny type of <mode>, <trig_period>, <data_rate>, <mac_addr>, <trig_flag>, <enable>, <multi_type>, <group_num>, <accuracy>\r\n");
	RTK_LOGI(NOTAG, "\t<mode>:\tFor csi mode, must be 0 or 2, mandatory\r\n");
	RTK_LOGI(NOTAG, "\t<trig_period>:\tCsi sounding peirod[units:320us], optional\r\n");
	RTK_LOGI(NOTAG, "\t<data_rate>:\tmandatory\r\n");
	RTK_LOGI(NOTAG, "\t<mac_addr>:\tA hex-number string with colons, e.g. 1a:2b:3c:4d:5e:6f\r\n");
}

/****************************************************************
AT command process:
	AT+WLCSI
	Wifi AT Command:
	Config and Enable WiFi CSI.
	[+WLCSI]:OK
****************************************************************/
void at_wlcsi(u16 argc, char **argv)
{
	int ret = 0, i = 0, j = 0, k = 0;
	int error_no = RTW_AT_OK;
	unsigned int mac[ETH_ALEN];
	struct rtw_csi_action_parm csi_param = {0};

	if (argc == 1) {
		RTK_LOGW(NOTAG, "[+WLCSI] The parameters can not be ignored\r\n");
		error_no = RTW_AT_ERR_REQUIRED_PARAM_MISS;
		goto end;
	}

	if ((argc < 2) || (argc > 21)) {
		RTK_LOGW(NOTAG, "[+WLCSI] The parameters format ERROR\r\n");
		error_no = RTW_AT_ERR_PARAM_NUM_ERR;
		goto end;
	}

	/* The parameters appear by pairs, so i += 2. */
	for (i = 1; argc > i; i += 2) {
		j = i + 1;  /* next i. */

		/* group num */
		if (0 == strcmp("group_num", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.group_num = (unsigned char)atoi(argv[j]);
			}
		}
		/* accuracy */
		else if (0 == strcmp("accuracy", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.accuracy = (unsigned char)atoi(argv[j]);
			}
		}
		/* trig_period */
		else if (0 == strcmp("trig_period", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.trig_period = (unsigned char)atoi(argv[j]);
			}
		}
		/* mode */
		else if (0 == strcmp("mode", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.mode = (unsigned char)atoi(argv[j]);
			}
		}
		/* rate */
		else if (0 == strcmp("data_rate", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.data_rate = (unsigned char)atoi(argv[j]);
			}
		}
		/* trig_falg */
		else if (0 == strcmp("trig_flag", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.trig_flag = (unsigned char)atoi(argv[j]);
			}
		}
		/* mac_addr. */
		else if (0 == strcmp("mac_addr", argv[i])) {
			if ((argc <= j) || (strlen(argv[j]) != 17)) {
				RTK_LOGW(NOTAG, "[+WLCSI] Invalid mac_addr\r\n");
				error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
				goto end;
			}
			_sscanf_ss(argv[j], MAC_FMT, &mac[0], &mac[1], &mac[2], &mac[3], &mac[4], &mac[5]);
			for (k = 0; k < ETH_ALEN; k++) {
				csi_param.mac_addr[k] = mac[k] & 0xFF;
			}
		}
		/* en */
		else if (0 == strcmp("enable", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.enable = (unsigned char)atoi(argv[j]);
			}
		}
		/* multi_type */
		else if (0 == strcmp("multi_type", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.multi_type = (unsigned char)atoi(argv[j]);
			}
		}
		/* trig_frame_data */
		else if (0 == strcmp("trig_frame_data", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.trig_frame_data = (u16)atoi(argv[j]);
			}
		}
		/* csi_role */
		else if (0 == strcmp("csi_role", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.csi_role = (unsigned char)atoi(argv[j]);
			}
		}
		/* alg_opt */
		else if (0 == strcmp("alg_opt", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.alg_opt = (unsigned char)atoi(argv[j]);
			}
		}
		/* ch_opt */
		else if (0 == strcmp("ch_opt", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.ch_opt = (unsigned char)atoi(argv[j]);
			}
		}
		/* trig_frame_mgnt */
		else if (0 == strcmp("trig_frame_mgnt", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.trig_frame_mgnt = (u16)atoi(argv[j]);
			}
		}
		/* trig_frame_ctrl */
		else if (0 == strcmp("trig_frame_ctrl", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.trig_frame_ctrl = (u16)atoi(argv[j]);
			}
		}
		/* data_bw */
		else if (0 == strcmp("data_bw", argv[i])) {
			if ((argc > j) && (strlen(argv[j]) != 0)) {
				csi_param.data_bw = (unsigned char)atoi(argv[j]);
			}
		}
		/* Invalid input. */
		else {
			RTK_LOGW(NOTAG, "[+WLCSI] Invalid parameter type\r\n");
			error_no = RTW_AT_ERR_INVALID_PARAM_VALUE;
			goto end;
		}
	}

	wifi_csi_param_dump(&csi_param);

	if (csi_param.enable) {
		csi_param.act = 1;  /* csi cfg */
		ret = wifi_csi_config(&csi_param);
		if (ret == RTK_SUCCESS) {
			csi_param.act = 0;  /* csi en/dis */
			ret = wifi_csi_config(&csi_param);
		}
	} else {
		csi_param.act = 0;  /* csi en/dis */
		ret = wifi_csi_config(&csi_param);
	}

	if (ret != RTK_SUCCESS) {
		error_no = RTW_AT_ERR_UNKNOWN_ERR;
	}
end:
	if (error_no == RTW_AT_OK) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		if (error_no >= RTW_AT_ERR_REQUIRED_PARAM_MISS && error_no <= RTW_AT_ERR_PARAM_NUM_ERR) {
			at_wlcsi_help();
		}
		at_printf(ATCMD_ERROR_END_STR, error_no);
	}
}
#endif

#ifdef CONFIG_WIFI_XMESH
/****************************************************************
AT command process:
	AT+WLXMESH=reporter			        set reporter
	AT+WLXMESH=tx_nodes,tx_cnt,tx_interval,id1[,id2,...]  notify nodes to start tx (shared cnt/interval)
	AT+WLXMESH=selfid,<selfid>           save selfid to flash
	AT+WLXMESH=reset,<delaytime>,id1[,id2,...]  notify nodes to reset after delaytime seconds
****************************************************************/
__weak void at_wlxmesh(u16 argc, char **argv)
{
	if (argc < 2) {
		at_printf(ATCMD_ERROR_END_STR, RTW_AT_ERR_PARAM_NUM_ERR);
		return;
	}

	if (strcmp(argv[1], "tx_nodes") == 0) {
		if (argc < 5) {
			at_printf(ATCMD_ERROR_END_STR, RTW_AT_ERR_PARAM_NUM_ERR);
			return;
		}

		u8 node_num = (u8)(argc - 4);
		struct xmesh_tx_param params[XMESH_MAX_NODES];
		for (u8 i = 0; i < node_num; i++) {
			params[i].id          = (u8)atoi(argv[4 + i]);
			params[i].tx_cnt      = (u32)atoi(argv[2]);
			params[i].tx_interval = (u32)atoi(argv[3]);
		}

		wifi_xmesh_notify_tx_start(params, node_num);
		at_printf(ATCMD_OK_END_STR);
		return;
	}

	if (strcmp(argv[1], "reset") == 0) {
		if (argc < 4) {
			at_printf(ATCMD_ERROR_END_STR, RTW_AT_ERR_PARAM_NUM_ERR);
			return;
		}
		u8 delaytime = (u8)atoi(argv[2]);
		u8 node_num = (u8)(argc - 3);
		u8 buf[XMESH_MAX_NODES];
		for (u8 i = 0; i < node_num; i++) {
			buf[i] = (u8)atoi(argv[3 + i]);
		}

		wifi_xmesh_notify_reset(delaytime, buf, node_num);
		at_printf(ATCMD_OK_END_STR);
		return;
	}

	if (strcmp(argv[1], "reporter") == 0) {
		wifi_xmesh_set_reporter();
		at_printf(ATCMD_OK_END_STR);
		return;
	}

	if (strcmp(argv[1], "selfid") == 0) {
		if (argc < 3) {
			at_printf(ATCMD_ERROR_END_STR, RTW_AT_ERR_PARAM_NUM_ERR);
			return;
		}
		wifi_xmesh_set_selfid_to_flash((u8)atoi(argv[2]));
		at_printf(ATCMD_OK_END_STR);
		return;
	}

	at_printf(ATCMD_OK_END_STR);
}
#endif /* CONFIG_WIFI_XMESH */

ATCMD_APONLY_TABLE_DATA_SECTION
const log_item_t at_wifi_items[ ] = {
#if !(!defined(CONFIG_WHC_INTF_IPC) && !defined(CONFIG_WHC_WIFI_API_PATH) && !defined(CONFIG_WHC_NONE))
#ifdef CONFIG_LWIP_LAYER
	{"+WLSTATICIP", at_wlstaticip},
#endif /* CONFIG_LWIP_LAYER */
#ifdef CONFIG_WLAN
	{"+WLCONN", at_wlconn},
	{"+WLDISCONN", at_wldisconn},
	{"+WLSCAN", at_wlscan},
	{"+WLRSSI", at_wlrssi},
	{"+WLCOUNTRY", at_wlcountry},
	{"+WLSTARTAP", at_wlstartap},
	{"+WLSTOPAP", at_wlstopap},
	{"+WLSTATE", at_wlstate},
	{"+WLRECONN", at_wlreconn},
	{"+WLPROMISC", at_wlpromisc},
	{"+WLDBG", at_wldbg},
#ifdef CONFIG_WPS
	{"+WLWPS", at_wlwps},
#endif
#ifdef CONFIG_WIFI_P2P_ENABLE
	{"+WLP2PSTART", at_wlp2p_start},
	{"+WLP2PSTOP", at_wlp2p_stop},
	{"+WLP2PGO", at_wlp2p_autogo},
	{"+WLP2PCONN", at_wlp2p_connect},
	{"+WLP2PDISCONN", at_wlp2p_disconnect},
	{"+WLP2PFIND", at_wlp2p_find},
	{"+WLP2PPEERS", at_wlp2p_peers},
#endif
#ifdef CONFIG_CSI
	{"+WLCSI", at_wlcsi},
#endif
	{"+WLPS", at_wlps},
#ifdef CONFIG_WIFI_XMESH
	{"+WLXMESH", at_wlxmesh},
#endif
#endif /* CONFIG_WLAN */
#endif
};

void print_wifi_at(void)
{
	int index;
	int cmd_len = 0;

	cmd_len = sizeof(at_wifi_items) / sizeof(at_wifi_items[0]);
	for (index = 0; index < cmd_len; index++) {
		at_printf("AT%s\r\n", at_wifi_items[index].log_cmd);
	}
}

void at_wifi_init(void)
{
	init_wifi_struct();
}
#endif /* CONFIG_WLAN */
#endif /* CONFIG_MP_SHRINK */
