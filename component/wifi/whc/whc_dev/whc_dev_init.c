#include "whc_dev.h"
#ifdef CONFIG_LOG_FWD
#include "log_forward.h"

static void whc_log_output(const u8 *buf, u32 len)
{
	u8 *pkt = rtos_mem_malloc(sizeof(u32) + len);
	if (!pkt) {
		return;
	}

	*(u32 *)pkt = WHC_LOG_EVENT;
	memcpy(pkt + sizeof(u32), buf, len);
	whc_dev_api_send_to_host(pkt, sizeof(u32) + len, NULL, 0);
	rtos_mem_free(pkt);
}
#endif /* CONFIG_LOG_FWD */


/**
 * @brief  to initialize the whc device (non-IPC).
 * @param  none.
 * @return none.
 */
void whc_dev_init(void)
{
	rtk_log_level_set(TAG_WLAN_INIC, RTK_LOG_DEBUG);

#ifdef CONFIG_WHC_CMD_PATH
	whc_dev_init_cmd_path();
#endif

	wifi_set_user_config();
	/* sync usrcfg to rom2flash mirror unconditionally (wpaoD or wpaoH), otherwise
	 * bw_40_enable etc. stay at compile-time zero (RSWLANDIOT-16608) */
	wifi_set_rom2flash_user_config();

	/* init skb pool early(before wifi_on) to ensure the intf path is ready, because whc uses skb as rxbuf */
	if (wifi_user_config.skb_num_common) {
		if (init_skb_pool(SKB_POOL_DEV_COMMON, wifi_user_config.skb_num_common, wifi_user_config.skb_buf_size) != RTK_SUCCESS) {
			return;
		}
	}

#ifndef WHCH_TXAGG
	if (wifi_user_config.skb_num_txdata) {
		if (init_skb_pool(SKB_POOL_DEV_TXDATA, wifi_user_config.skb_num_txdata, wifi_user_config.skb_buf_size) != RTK_SUCCESS) {
			return;
		}
	}
#endif

	whc_dev_intf_init();

#ifdef CONFIG_WHC_DEV_TCPIP_KEEPALIVE
	whc_dev_pktfilter_init();
#endif

	/* initialize the dev priv */
	whc_dev_xmit_init();

#ifdef CONFIG_WHC_ETH
	/* create the eth rx task + tx sync and arm the rx buffer before frames arrive */
	whc_dev_eth_intf_init();
#endif

#ifdef CONFIG_WHC_WIFI_API_PATH
	whc_dev_api_init();
#endif

#ifdef CONFIG_LOG_FWD
	rtk_log_forward_init(whc_log_output);
#endif
}
