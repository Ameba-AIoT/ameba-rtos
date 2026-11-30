#include "whc_dev.h"
#include "lwip/sys.h"
#include "lwip_netconf.h"
#include "os_wrapper.h"

extern struct whc_cmd_path_priv whc_cmdpath_data;

__weak int whc_wpa_ops_disconnect(char *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_select_network(char *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_list_network(char *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_set_network(char *ptr, u8 *buf, int msg_len)
{
	(void)ptr;
	(void)buf;
	(void)msg_len;

	return 0;
}

__weak int whc_wpa_ops_get_macaddr(u8 *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_set_macaddr(u8 *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_do_scan(u8 *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_init_wpas_std(u8 *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

	return 0;
}

__weak int whc_wpa_ops_wifi_on(u8 *ptr, u8 *buf)
{
	(void)ptr;
	(void)buf;

#ifdef CONFIG_WHC_DEV_TCPIP_KEEPALIVE
	whc_dev_api_set_host_state(WHC_HOST_READY);
#endif
	wifi_on(RTW_MODE_STA);

	return 0;
}


int whc_wpa_ops_cli_cmd_parse(char *ptr, u8 *buf)
{
	int msg_len = 0;
	char *cmd = NULL;
	char *params = NULL;

	msg_len = *ptr;
	ptr += 4;

	cmd = ptr;
	params = strchr(cmd, ' ');
	if (params != NULL) {
		*params = '\0';
		params++;

		while (*params == ' ') {
			params++;
		}

		if (*params == '\0') {
			params = NULL;
		}
	}

	RTK_LOGI(TAG_WLAN_INIC, "%s, cmd: %s, params: %s, msg_len: %d\n", __func__, cmd, params, msg_len);

	if (!cmd) {
		RTK_LOGI(TAG_WLAN_INIC, "%s, No command\n", __func__);
		return 0;
	}

	if (strcmp(cmd, "set_network") == 0) {
		if (params) {
			whc_wpa_ops_set_network(params, buf, msg_len - strlen("set_network") - 1);
		} else {
			RTK_LOGI(TAG_WLAN_INIC, "%s, missing parameter\n", __func__);
		}
	} else if (strcmp(cmd, "disconnect") == 0) {
		whc_wpa_ops_disconnect(params, buf);
	} else if (strcmp(cmd, "list_networks") == 0) {
		whc_wpa_ops_list_network(params, buf);
	} else if (strcmp(cmd, "select_network") == 0) {
		whc_wpa_ops_select_network(params, buf);
	} else if (strcmp(cmd, "status") == 0) {
		whc_wpa_ops_get_status(params, buf);
	} else if (strcmp(cmd, "remove_network") == 0) {
		whc_dev_rtw_cli_remove_network(params, buf);
	} else if (strcmp(cmd, "wpas_cmd") == 0) {
		whc_dev_rtw_cli_wpas_cmd_hdl(params, buf, msg_len - strlen("wpas_cmd") - 1);
	} else {
		RTK_LOGI(TAG_WLAN_INIC, "%s, Unknown command\n", __func__);
	}


	return 0;
}


void whc_dev_cmd_rx_to_user_task(void)
{
	u8 *rxbuf = NULL;
	u8 *ptr = NULL;
	u32 event = 0;
	u8 *buf = NULL;

	while (1) {
		/* block on the queue; each recv returns one rxbuf to handle */
		if (rtos_queue_receive(whc_cmdpath_data.whc_rx_queue, &rxbuf, RTOS_MAX_TIMEOUT) == RTK_SUCCESS) {
			ptr = rxbuf + sizeof(struct whc_cmd_path_hdr);
			event = *(u32 *)ptr;
			ptr += 4;

			buf = rtos_mem_malloc(BRIDGE_WPA_OPS_BUF_SIZE);
			if (!buf) {
				RTK_LOGE(TAG_WLAN_INIC, "%s, can't alloc buffer!!\n", __func__);
				rtos_mem_free(rxbuf);
				continue;
			}

			if (event == WHC_WPA_OPS_UTIL) {
				if (*ptr == WHC_WPA_OPS_UTIL_GET_MAC_ADDR) {
					ptr += 1;
					whc_wpa_ops_get_macaddr(ptr, buf);

				} else if (*ptr == WHC_WPA_OPS_UTIL_SET_MAC_ADDR) {
					ptr += 1;
					whc_wpa_ops_set_macaddr(ptr, buf);

				} else if (*ptr == WHC_WPA_OPS_UTIL_GET_PHY_STATS) {
					ptr += 1;
					whc_dev_rtw_cli_get_phy_stats(ptr);

				} else if (*ptr == WHC_WPA_OPS_UTIL_GET_TRAFFIC_STATS) {
					ptr += 1;
					whc_dev_rtw_cli_get_traffic_stats(ptr);

				} else if (*ptr == WHC_WPA_OPS_UTIL_SET_NETWORK) {
					ptr += 1;

					whc_wpa_ops_cli_cmd_parse((char *)ptr, buf);
				}
			} else if (event == WHC_WPA_OPS_CUSTOM_API) {
				if (*ptr == WHC_WPA_OPS_CUSTOM_API_SCAN) {
					ptr += 1;
					whc_wpa_ops_do_scan(ptr, buf);

				} else if (*ptr == WHC_WPA_OPS_CUSTOM_API_INIT_WPAS_STD) {
					ptr += 1;

					whc_wpa_ops_init_wpas_std(ptr, buf);

				} else if (*ptr == WHC_WPA_OPS_CUSTOM_API_WIFION) {
					ptr += 1;

					whc_wpa_ops_wifi_on(ptr, buf);
				}
			}

			if (buf != NULL) {
				rtos_mem_free(buf);
			}

			rtos_mem_free(rxbuf);
		}
	}

}
