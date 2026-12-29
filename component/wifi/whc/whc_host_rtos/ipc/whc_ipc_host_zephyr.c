/**
  ******************************************************************************
  * @file    whc_ipc_host_zephyr.c
  * @author
  * @version
  * @date
  * @brief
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
#include "wifi_api.h"

extern struct host_priv g_inic_host_priv;
extern struct sk_buff *host_skb_buff;
extern int skb_buf_max_size;

struct net_pkt;
extern int net_pkt_read(struct net_pkt *pkt, void *data, size_t length);
extern void *eth_rtk_rx_alloc(uint8_t idx, void *buffer, uint16_t len);
extern int eth_rtk_rx_submit(uint8_t idx, void *pkt_addr);

/*****************************dummy func start****************************************/
/* for compile lib only, --whole-archive should be used when link this lib */
__weak void *eth_rtk_rx_alloc(uint8_t idx, void *buffer, uint16_t len)
{
	(void)idx;
	(void)buffer;
	(void)len;
	DiagPrintf("!!!error, should't call weak func: %s %d\r\n", __func__, __LINE__);

	return NULL;
}

__weak int eth_rtk_rx_submit(uint8_t idx, void *pkt_addr)
{
	(void)idx;
	(void)pkt_addr;
	DiagPrintf("!!!error, should't call weak func: %s %d\r\n", __func__, __LINE__);

	return 0;
}

__weak int settings_save_one(const char *name, const void *value, size_t val_len)
{
	(void)name;
	(void)value;
	(void)val_len;
	DiagPrintf("!!!error, should't call weak func: %s %d\r\n", __func__, __LINE__);

	return 0;

}

__weak int settings_load_one(const char *name, void *buf, size_t buf_len)
{
	(void)name;
	(void)buf;
	(void)buf_len;
	DiagPrintf("!!!error, should't call weak func: %s %d\r\n", __func__, __LINE__);

	return 0;

}

__weak void ameba_wifi_handle_connect_event(void)
{
	DiagPrintf("!!!error, should't call weak func: %s %d\r\n", __func__, __LINE__);
	return;
}

__weak int dhcps_ip_in_table_check(u8 gate, u8 d)
{
	/* TODO */
	(void) gate;
	(void) d;

	return 1;
}
/*****************************dummy func end****************************************/

static inline struct sk_buff *whc_ipc_host_find_one_free_skb(int *skb_index)
{
	struct sk_buff *skb;
	int start_idx = *skb_index;

	do {
		skb = &host_skb_buff[*skb_index];
		DCache_Invalidate((u32)skb, sizeof(struct sk_buff));
		if (skb->busy == 0) {
			return skb;
		}

		*skb_index = (*skb_index + 1) % wifi_user_config.skb_num_txdata;
	} while (*skb_index != start_idx);

	return NULL;
}

SRAMDRAM_ONLY_TEXT_SECTION
int whc_host_send_zephyr(int idx, void *pkt_addr, uint32_t len)
{
	static int used_skb_num = 0;
	struct sk_buff *skb = NULL;
	int size;
	int counter = 0;
	rtos_mutex_take(g_inic_host_priv.host_send_lock, MUTEX_WAIT_TIMEOUT);

retry:
	skb = whc_ipc_host_find_one_free_skb(&used_skb_num);

	if (skb == NULL) {
		rtos_time_delay_ms(1);
		counter++;
		if (counter >= 1000) {
			RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "no skb\r\n");
			counter = 0;
		}
		goto retry;
	}

	memset(&(skb->head), '\0', sizeof(struct sk_buff) - ((u32) & (skb->head) - (u32)skb));
	size = SKB_DATA_ALIGN(len + SKB_DATA_ALIGN(SKB_WLAN_TX_EXTRA_LEN));
	skb->head = skb->buf;
	skb->end = skb->buf + size;
	skb->data = skb->buf + SKB_DATA_ALIGN(SKB_WLAN_TX_EXTRA_LEN);
	skb->tail = skb->buf + SKB_DATA_ALIGN(SKB_WLAN_TX_EXTRA_LEN);
	skb->busy = 1;
	skb->no_free = 1;
	ATOMIC_SET(&skb->ref, 1);

	used_skb_num = (used_skb_num + 1) % wifi_user_config.skb_num_txdata;

	net_pkt_read((struct net_pkt *)pkt_addr, skb->tail, len);
	skb_put(skb, len);

	DCache_CleanInvalidate((u32)skb->head, skb_buf_max_size);
	DCache_CleanInvalidate((u32)skb, sizeof(struct sk_buff));

	whc_ipc_host_send_skb(idx, skb);
	rtos_mutex_give(g_inic_host_priv.host_send_lock);

	return 0;
}

SRAMDRAM_ONLY_TEXT_SECTION
void whc_ipc_host_rx_handler(int idx_wlan, struct sk_buff *skb)
{
	void *pkt;

	DCache_Invalidate(((u32)skb), sizeof(struct sk_buff));
	DCache_CleanInvalidate((u32)skb->head, skb_buf_max_size);

	pkt = eth_rtk_rx_alloc(idx_wlan, skb->data, skb->len);

	DCache_CleanInvalidate(((u32)skb), sizeof(struct sk_buff));
	DCache_CleanInvalidate((u32)skb->head, skb_buf_max_size);

	whc_ipc_send_msg(IPC_WIFI_MSG_RECV_DONE, (u32)skb, 0, 0);

	if (pkt) {
		eth_rtk_rx_submit(idx_wlan, pkt);
	}
}
