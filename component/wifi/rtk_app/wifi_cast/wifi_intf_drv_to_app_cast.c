#include "wifi_intf_drv_to_app_cast.h"
#include "rtw_80211spec_macro.h"
#include "rtw_skbuff.h"

/* IEEE 802.11 QoS data frame header (3 addr). Kept local so the driver-internal 802.11 headers need not be released. */
struct wifi_cast_qos_hdr {
	u16 frame_ctl;
	u16 duration_id;
	u8 addr1[ETH_ALEN];
	u8 addr2[ETH_ALEN];
	u8 addr3[ETH_ALEN];
	u16 seq_ctl;
	u16 qc;
} RTW_PACK_STRUCT_STRUCT;

#define WIFI_CAST_MAC_HEADER_LEN		WLAN_HDR_A3_QOS_LEN + WLAN_SNAP_HEADER

/* Total frame header size (wlan hdr + wifi_cast hdr), rounded up to RTOS_MEM_BYTE_ALIGNMENT boundary. */
#define WIFI_CAST_HDR_LEN_ALIGNED(wlanhdr_len)	\
	(((int)(wlanhdr_len) + (int)sizeof(struct wifi_cast_frame_hdr) + (RTOS_MEM_BYTE_ALIGNMENT) - 1) \
	 / (RTOS_MEM_BYTE_ALIGNMENT) * (RTOS_MEM_BYTE_ALIGNMENT))

#define MAX_MSG_NUM						16
#define MAX_CACHE_NUM					24
#define WIFI_CAST_MAGIC					"Wcast"
#define WIFI_CAST_TYPE_NEED_ACK			BIT(15)
#define WIFI_CAST_TYPE_ACK				BIT(14)
#define WIFI_CAST_TYPE_DATA				BIT(13)

struct wifi_cast_frame_hdr {
	u8	magic[10];
	u16	magic_num;
	u16	type;
	u16	seq;
};

typedef struct wifi_cast_node_info {
	wifi_cast_node_t 	node;
	u8	key_mac_id;
} wifi_cast_node_info_t;

typedef struct wifi_cast_node_priv {
	u32	node_num;		/* node number */
	rtos_sema_t 	node_chk_sema;
	wifi_cast_node_info_t 	*node_list[MAX_NODE_NUM]; /* node list */
} wifi_cast_node_priv_t;

struct wifi_cast_priv_adapter {
	u8		channel;			/* channel */
	u8		if_idx;
	u8		msg_cache_next;
	u8		initialized;
	u16		tx_seq;
	u16		rx_seq;
	u32		max_frame_len;		/* max user-data per send(), derived from skb_buf_size at init */
	rtos_sema_t 	send_lock;
	wifi_cast_addr_t	mac_addr_self;
	rtos_queue_t	recv_ack_queue;
	wifi_cast_node_priv_t 	node_priv;
	wifi_cast_recv_cb_t recv_cb; 			/* receive callback */
	wifi_cast_ack_notify_t ack_notify; 		/* ACK notify callback */
	u32		hdr_overhead;   /* runtime 802.11+wifi_cast header size (bytes), 32B-aligned, worst-case encrypt=1 */
	u8		*tx_frame_buf;  /* DATA sends only; size = hdr_overhead + max_frame_len; held under send_lock */
	u8		*ack_frame_buf; /* ACK sends only; size = hdr_overhead; promisc CB is single-threaded, no extra lock needed */
	struct rtw_channel_list ch_list_buf; /* CHANNEL_ALL scratch; heap avoids 88B stack cost; DATA path holds send_lock, ACK never enters CHANNEL_ALL */
};

struct wifi_cast_msg_cache_entry {
	u16 type;
	u16 seq;
	u16 magic_num;
} __attribute__((packed));

static const char *const TAG = "WIFI CAST";
const wifi_cast_addr_t WIFI_CAST_BROADCAST_MAC = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static struct wifi_cast_priv_adapter *g_wifi_cast_adapter;
static struct wifi_cast_msg_cache_entry *g_msg_seq_cache; //pointer to MAX_CACHE_NUM * (struct wifi_cast_msg_cache_entry) array
static wifi_cast_frame_info_t g_default_frame_info = WIFI_CAST_FRAME_INFO_DEFAULT();

#define wifi_cast_get_node_priv(padapter)	&(padapter->node_priv)
#define WIFI_CAST_INITIALIZED_CHECK(ret) do { \
        if ((g_wifi_cast_adapter == NULL) || (!(g_wifi_cast_adapter->initialized))) { \
            RTK_LOGW(TAG, "%s, wifi cast is not initialized\n", __func__); \
            return ret; \
        } \
    } while(0)

static int wifi_cast_send_with_type(wifi_cast_frame_type_t type, wifi_cast_node_t *pnode, u8 *data, int data_len, wifi_cast_frame_info_t *info);

u32 wifi_cast_get_max_frame_len(void)
{
	WIFI_CAST_INITIALIZED_CHECK(0);
	return g_wifi_cast_adapter->max_frame_len;
}

u8 wifi_cast_get_initialized(void)
{
	WIFI_CAST_INITIALIZED_CHECK(0);
	return g_wifi_cast_adapter->initialized;
}

wcast_err_t wifi_cast_switch_channel(u8 channel)
{
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);
	/* Take send_lock to serialize with any ongoing CHANNEL_ALL send.
	 * Without the lock, the CHANNEL_ALL exit: restore could run after
	 * our wifi_set_channel() and silently revert the channel. */
	rtos_sema_take(g_wifi_cast_adapter->send_lock, 0xFFFFFFFF);
	g_wifi_cast_adapter->channel = channel;
	wifi_set_channel(g_wifi_cast_adapter->if_idx, channel);
	rtos_sema_give(g_wifi_cast_adapter->send_lock);
	RTK_LOGI(TAG, "%s, ch=%u\n", __func__, (u32)channel);
	return WIFI_CAST_OK;
}

u8 wifi_cast_get_channel(void)
{
	WIFI_CAST_INITIALIZED_CHECK(0);
	return g_wifi_cast_adapter->channel;
}

static u8 wifi_cast_recv(u8 *buf, int buf_len, int rssi)
{
	wifi_cast_node_t node = {0};
	wifi_cast_node_t *pnode;
	struct wifi_cast_frame_hdr *pwcasthdr;
	wifi_cast_addr_t src_mac;
	wifi_cast_addr_t dst_mac;
	u32 to_fr_ds = (GetToDs(buf) << 1) | GetFrDs(buf);
	int wlanhdr_len = 0;
	int hdr_len = 0;

	/* Frame type filtering */
	if (GetFrameType(buf) != RTW_DATA) {
		RTK_LOGD(TAG, "%s, buf type is not match, %x(should be %x)\n", __func__, GetFrameType(buf), RTW_DATA);
		return RTW_PROMISC_NEED_DRV_HDL;
	}

	switch (to_fr_ds) {
	case 0x01:	// ToDs=0, FromDs=1
		memcpy(dst_mac, GetAddr1Ptr(buf), ETH_ALEN);
		memcpy(src_mac, GetAddr3Ptr(buf), ETH_ALEN);
		break;
	case 0x02:	// ToDs=1, FromDs=0
		memcpy(dst_mac, GetAddr3Ptr(buf), ETH_ALEN);
		memcpy(src_mac, GetAddr2Ptr(buf), ETH_ALEN);
		break;
	default:	// ToDs=1, FromDs=1
		return RTW_PROMISC_NEED_DRV_HDL;
	}

	memcpy(node.mac, src_mac, ETH_ALEN);
	/* Frame node filtering if is not broadcast */
	if (IS_BROADCAST(dst_mac)) {
		pnode = &node;
	} else {
		if ((pnode = wifi_cast_get_node_info(&node)) == NULL) {
			RTK_LOGD(TAG, "%s, src node is NULL\n", __func__);
			return RTW_PROMISC_NEED_DRV_HDL;
		}
	}

	/* Frame security filtering */
	if ((GetPrivacy(buf) && !pnode->encrypt) || (!GetPrivacy(buf) && pnode->encrypt)) {
		RTK_LOGD(TAG, "%s, node: "MAC_FMT", security is not match: %d : %d\n",
				 __func__, MAC_ARG(pnode->mac), GetPrivacy(buf), pnode->encrypt);
		return RTW_PROMISC_NEED_DRV_HDL;
	}

	wlanhdr_len = WIFI_CAST_MAC_HEADER_LEN;
	if (GetPrivacy(buf)) {
		wlanhdr_len += WLAN_MAX_IV_LEN;
		buf_len -= WLAN_MAX_MIC_LEN; // remove mic_len
	}

	hdr_len = WIFI_CAST_HDR_LEN_ALIGNED(wlanhdr_len);

	/* Frame length filtering */
	if (buf_len < hdr_len) {
		RTK_LOGD(TAG, "%s, buf length < min header length: %d < %d\n", __func__, buf_len, hdr_len);
		return RTW_PROMISC_NEED_DRV_HDL;
	}

	pwcasthdr = (struct wifi_cast_frame_hdr *)(buf + wlanhdr_len);
	/* Frame magic and mac filtering, only check with source mac address and magic matched, only rx dst mac is for me or broadcast */
	if ((strncmp((char *)pwcasthdr->magic, WIFI_CAST_MAGIC, sizeof(pwcasthdr->magic)) != 0) ||
		(memcmp(dst_mac, g_wifi_cast_adapter->mac_addr_self, ETH_ALEN) && !IS_BROADCAST(dst_mac))) {
		return RTW_PROMISC_NEED_DRV_HDL;
	}

	RTK_LOGD(TAG, "%s, src: "MAC_FMT", dst: "MAC_FMT", rssi: %d, size: %d, type: %x, seq: %d\n",
			 __func__, MAC_ARG(src_mac), MAC_ARG(dst_mac), rssi, buf_len, pwcasthdr->type, pwcasthdr->seq);

	/* deal with re-transmition packet */
	for (int i = 0, index = g_wifi_cast_adapter->msg_cache_next; i < MAX_CACHE_NUM;
		 i++, index = (g_wifi_cast_adapter->msg_cache_next + i) % MAX_CACHE_NUM) {
		if (g_msg_seq_cache[index].type == pwcasthdr->type
			&& g_msg_seq_cache[index].seq == pwcasthdr->seq && g_msg_seq_cache[index].magic_num == pwcasthdr->magic_num) {
			RTK_LOGD(TAG, "%s, this is a retransmit packet, recv seq: %d, last seq: %d, dropped!\n", __func__, pwcasthdr->seq, g_msg_seq_cache[index].seq);
			return RTW_PROMISC_BYPASS_DRV_HDL;
		}
	}

	if (pwcasthdr->type & WIFI_CAST_TYPE_ACK) {
		/*
		 * ack_notify: non-blocking send path — ISR-safe hook, wakes flush task.
		 * recv_ack_queue: blocking send path — push header for send_process().
		 * The two mechanisms are independent; ack_notify is cleared in deinit
		 * alongside initialized=0, so no UAF risk after teardown.
		 */
		if (g_wifi_cast_adapter->ack_notify) {
			g_wifi_cast_adapter->ack_notify(pwcasthdr->magic_num);
		}
		if (g_wifi_cast_adapter->recv_ack_queue) {
			struct wifi_cast_frame_hdr *ack_data =
				(struct wifi_cast_frame_hdr *)rtos_mem_malloc(sizeof(struct wifi_cast_frame_hdr));
			if (ack_data == NULL) {
				return RTW_PROMISC_BYPASS_DRV_HDL;
			}
			ack_data->seq = pwcasthdr->seq;
			ack_data->magic_num = pwcasthdr->magic_num;
			if (RTK_SUCCESS != rtos_queue_send(g_wifi_cast_adapter->recv_ack_queue, &ack_data, 0)) {
				RTK_LOGD(TAG, "%s, send recv ack queue failed\n", __func__);
				rtos_mem_free(ack_data);
			}
		}
	} else if (pwcasthdr->type & WIFI_CAST_TYPE_DATA) {
		g_wifi_cast_adapter->rx_seq = pwcasthdr->seq;
		/* send ack if need */
		if (pwcasthdr->type & WIFI_CAST_TYPE_NEED_ACK) {
			wifi_cast_frame_info_t info = {0};
			memcpy(&info, &g_default_frame_info, sizeof(wifi_cast_frame_info_t));
			info.magic_num = pwcasthdr->magic_num;
			info.retransmit_count = 1;
			info.ack = 0;
			info.ac_queue = WIFI_CAST_AC_MGNT;
			if (wifi_cast_send_with_type(WIFI_CAST_ACK, pnode, NULL, 0, &info) != WIFI_CAST_OK) {
				RTK_LOGE(TAG, "%s, send ack failed\n", __func__);
			}
		}
		/* receive data callback to user */
		if (g_wifi_cast_adapter->recv_cb) {
			buf += hdr_len;
			buf_len -= hdr_len;
			if (buf_len > 0) {
				g_wifi_cast_adapter->recv_cb(pnode, buf, buf_len, rssi);
			}
		}
	}

	g_wifi_cast_adapter->msg_cache_next = (g_wifi_cast_adapter->msg_cache_next + 1) % MAX_CACHE_NUM;
	g_msg_seq_cache[g_wifi_cast_adapter->msg_cache_next].type  = pwcasthdr->type;
	g_msg_seq_cache[g_wifi_cast_adapter->msg_cache_next].seq = pwcasthdr->seq;
	g_msg_seq_cache[g_wifi_cast_adapter->msg_cache_next].magic_num = pwcasthdr->magic_num;
	return RTW_PROMISC_BYPASS_DRV_HDL;
}

static u8 promisc_callback(struct rtw_rx_pkt_info *pkt_info)
{
	return wifi_cast_recv(pkt_info->buf, pkt_info->len, pkt_info->recv_signal_power);
}

static void wifi_cast_set_promisc(u8 enable)
{
	struct rtw_promisc_para promisc_para;

	if (enable) {
		memset(&promisc_para, 0, sizeof(struct rtw_promisc_para));
		promisc_para.filter_mode = RTW_PROMISC_FILTER_ALL_PKT;
		promisc_para.callback = promisc_callback;
		wifi_promisc_enable(enable, &promisc_para);
		HAL_WRITE16(WIFI_REG_BASE, 0x6A4, 0xFFFF);
	} else {
		wifi_promisc_enable(0, NULL);
		HAL_WRITE16(WIFI_REG_BASE, 0x6A4, 0);
	}
}

void wifi_cast_wifi_join_status_ev_hdl(u8 *evt_info)
{
	struct rtw_wifi_setting ap_info;
	struct rtw_event_join_status_info *join_status_info = (struct rtw_event_join_status_info *)evt_info;
	u8 join_status = join_status_info->status;

	if (join_status == RTW_JOINSTATUS_SUCCESS) {
		wifi_get_setting(g_wifi_cast_adapter->if_idx, &ap_info);
		RTK_LOGI(TAG, "%s, connect to ssid: %s, channel: %d\n", __func__, ap_info.ssid, ap_info.channel);
		/* reset rcr and rxfilter */
		wifi_cast_set_promisc(1);
		return;
	}

	if (join_status == RTW_JOINSTATUS_FAIL || join_status == RTW_JOINSTATUS_DISCONNECT) {
		RTK_LOGI(TAG, "%s, wifi disconnected, reset channel to %d\n", __func__, g_wifi_cast_adapter->channel);
#if CONFIG_AUTO_RECONNECT == 0
		/* reset rcr and rxfilter */
		wifi_cast_set_promisc(1);
		/* reset channel */
		wifi_set_channel(g_wifi_cast_adapter->if_idx, g_wifi_cast_adapter->channel);
#endif
	}
}

static void wifi_cast_set_key(int index, wifi_cast_addr_t mac, wifi_cast_key_t key, u8 add)
{
	struct rtw_crypt_info crypt;

	memset(&crypt, 0, sizeof(struct rtw_crypt_info));

	crypt.device_id = index; /* identifier for per peer device */
	crypt.force_cam_entry = 1;
	crypt.pairwise = 1;
	if (add && key != NULL) {
		crypt.driver_cipher = 0x4;
		memcpy(crypt.mac_addr, mac, ETH_ALEN);
		memcpy(crypt.key, key, WIFI_CAST_KEY_LEN);
		RTK_LOGI(TAG, "%s add, mac:"MAC_FMT"\n", __func__, MAC_ARG(mac));
	} else {
		crypt.driver_cipher = 0x0;
		memset(crypt.mac_addr, 0, sizeof(crypt.mac_addr));
		memset(crypt.key, 0, sizeof(crypt.key));
		RTK_LOGI(TAG, "%s clear, mac:"MAC_FMT"\n", __func__, MAC_ARG(mac));
	}

	wifi_wpa_add_key(&crypt);
}

wcast_err_t wifi_cast_add_node(wifi_cast_node_t *pnode)
{
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);
	struct wifi_cast_node_priv 	*pnode_priv = wifi_cast_get_node_priv(g_wifi_cast_adapter);
	wifi_cast_node_info_t *pnew, *padd;
	int i = 0;

	/* create new node */
	pnew = (wifi_cast_node_info_t *)rtos_mem_malloc(sizeof(wifi_cast_node_info_t));
	if (pnew == NULL) {
		RTK_LOGE(TAG, "%s, node malloc failed!\n", __func__);
		return WIFI_CAST_ERR_NO_MEMORY;
	}
	memset(pnew, 0x0, sizeof(wifi_cast_node_info_t));
	memcpy(pnew->node.mac, pnode->mac, ETH_ALEN);

	if (pnode->encrypt) {
		memcpy(pnew->node.key, pnode->key, WIFI_CAST_KEY_LEN);
		pnew->node.encrypt = 1;
	}
	RTK_LOGI(TAG, "%s, node: "MAC_FMT", set encrypt: %d\n", __func__,  MAC_ARG(pnode->mac), pnew->node.encrypt);

	rtos_sema_take(pnode_priv->node_chk_sema, 0xFFFFFFFF);
	for (i = 0; i < MAX_NODE_NUM; i++) {
		padd = pnode_priv->node_list[i];
		if (padd != NULL) {
			if (!memcmp(pnew->node.mac, padd->node.mac, ETH_ALEN)) {
				RTK_LOGI(TAG, "%s, "MAC_FMT" is already exist\n", __func__, MAC_ARG(pnode->mac));
				if (padd->node.encrypt == 1 && pnew->node.encrypt == 0) {
					/* clear key cam */
					wifi_cast_set_key(i, padd->node.mac, NULL, 0);
					padd->node.encrypt = 0;
				} else if (padd->node.encrypt == 0 && pnew->node.encrypt == 1) {
					padd->key_mac_id = i;
					wifi_cast_set_key(i, padd->node.mac, pnew->node.key, 1);
				}
				rtos_sema_give(pnode_priv->node_chk_sema);
				rtos_mem_free(pnew);
				return WIFI_CAST_OK;
			}
		} else if (pnode_priv->node_list[i] == NULL) {
			break;
		}
	}

	if (i == MAX_NODE_NUM) {
		RTK_LOGE(TAG, "%s, no free node memory!\n", __func__);
		rtos_sema_give(pnode_priv->node_chk_sema);
		rtos_mem_free(pnew);
		return WIFI_CAST_ERR_NO_MEMORY;
	} else {
		/* add new node */
		pnode_priv->node_list[i] = pnew;
		pnode_priv->node_num++;
		if (pnew->node.encrypt) {
			pnew->key_mac_id = i;
			wifi_cast_set_key(i, pnew->node.mac, pnew->node.key, 1);
		}
	}
	rtos_sema_give(pnode_priv->node_chk_sema);
	RTK_LOGI(TAG, "%s, "MAC_FMT" add success\n", __func__, MAC_ARG(pnode->mac));
	return WIFI_CAST_OK;
}

wcast_err_t wifi_cast_del_node(wifi_cast_node_t *pnode)
{
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);
	struct wifi_cast_node_priv 	*pnode_priv = wifi_cast_get_node_priv(g_wifi_cast_adapter);
	wifi_cast_node_info_t *pdel;

	rtos_sema_take(pnode_priv->node_chk_sema, 0xFFFFFFFF);

	for (int i = 0; i < MAX_NODE_NUM; i++) {
		pdel = pnode_priv->node_list[i];
		if (pdel == NULL) {
			continue;
		}
		if (pnode == NULL) {
			if (pdel->node.encrypt) {
				/* clear key cam */
				wifi_cast_set_key(i, pdel->node.mac, NULL, 0);
			}
			RTK_LOGI(TAG, "%s, "MAC_FMT" delete success\n", __func__, MAC_ARG(pdel->node.mac));
			rtos_mem_free(pdel);
			pnode_priv->node_list[i] = NULL;
		} else {
			if (!memcmp(pnode->mac, pdel->node.mac, ETH_ALEN)) {
				if (pdel->node.encrypt) {
					/* clear key cam */
					wifi_cast_set_key(i, pdel->node.mac, NULL, 0);
				}
				RTK_LOGI(TAG, "%s, "MAC_FMT" delete success\n", __func__, MAC_ARG(pdel->node.mac));
				rtos_mem_free(pdel);
				pnode_priv->node_list[i] = NULL;
				break;
			}
		}
	}
	rtos_sema_give(pnode_priv->node_chk_sema);
	return WIFI_CAST_OK;
}

wifi_cast_node_t *wifi_cast_get_node_info(wifi_cast_node_t *pnode)
{
	WIFI_CAST_INITIALIZED_CHECK(NULL);
	struct wifi_cast_node_priv 	*pnode_priv = wifi_cast_get_node_priv(g_wifi_cast_adapter);
	wifi_cast_node_info_t *pnew;

	rtos_sema_take(pnode_priv->node_chk_sema, 0xFFFFFFFF);

	for (int i = 0; i < MAX_NODE_NUM; i++) {
		pnew = pnode_priv->node_list[i];
		if (pnew == NULL) {
			continue;
		}
		if (!memcmp(pnode->mac, pnew->node.mac, ETH_ALEN)) {
			rtos_sema_give(pnode_priv->node_chk_sema);
			return &pnew->node;
		}
	}
	rtos_sema_give(pnode_priv->node_chk_sema);
	return NULL;
}

static u8 wifi_cast_get_mac_id(wifi_cast_addr_t mac)
{
	struct wifi_cast_node_priv 	*pnode_priv = wifi_cast_get_node_priv(g_wifi_cast_adapter);
	u8 key_mac_id = 0;
	wifi_cast_node_info_t *pnew;

	if ((*mac) & 0x01) {
		return 0;
	}

	rtos_sema_take(pnode_priv->node_chk_sema, 0xFFFFFFFF);

	for (int i = 0; i < MAX_NODE_NUM; i++) {
		pnew = pnode_priv->node_list[i];
		if (pnew == NULL) {
			continue;
		}
		if (!memcmp(mac, pnew->node.mac, ETH_ALEN)) {
			key_mac_id = pnew->key_mac_id;
			break;
		}
	}
	rtos_sema_give(pnode_priv->node_chk_sema);
	RTK_LOGD(TAG, "%s, "MAC_FMT", macid: %d\n", __func__, MAC_ARG(mac), key_mac_id);
	return key_mac_id;
}

static wcast_err_t wifi_cast_send_process(wifi_cast_addr_t addr, struct wifi_cast_frame_hdr *pwcasthdr, u8 *ack, u32 per_attempt_ms)
{
	wcast_err_t ret = WIFI_CAST_OK;

	if ((pwcasthdr->type & WIFI_CAST_TYPE_NEED_ACK) && !IS_BROADCAST(addr)) {
		struct wifi_cast_frame_hdr *ack_data = NULL;
		/*
		 * Blocking receive with timeout: the task sleeps until an ACK
		 * arrives or the deadline passes, so latency = actual ACK RTT
		 * rather than a fixed 2 ms polling interval.
		 *
		 * Stale ACKs (wrong seq, left over from previous timed-out sends)
		 * are drained in the inner loop; remaining shrinks by actual
		 * elapsed time after each stale dequeue so the deadline is exact.
		 *
		 * per_attempt_ms = wait_ms * weight_i / weight_sum, preserving
		 * exponential backoff shape while making total equal info->wait_ms.
		 */
		uint32_t timeout_ms = per_attempt_ms;
		uint32_t t0 = rtos_time_get_current_system_time_ms();
		uint32_t remaining = timeout_ms;
		while (remaining > 0) {
			if (RTK_SUCCESS == rtos_queue_receive(
					g_wifi_cast_adapter->recv_ack_queue,
					&ack_data, remaining)) {
				RTK_LOGD(TAG, "%s, recv ack, seq: %d\n", __func__, ack_data->seq);
				if (ack_data->seq == (pwcasthdr->seq & 0xFFFF)) {
					*ack = 1;
					rtos_mem_free(ack_data);
					return ret;
				}
				/* Stale seq — discard, recalculate remaining */
				rtos_mem_free(ack_data);
				uint32_t elapsed = RTOS_TIME_GET_PASSING_TIME_MS(t0);
				remaining = (elapsed < timeout_ms)
							? timeout_ms - elapsed : 0U;
			} else {
				break;  /* queue timed out, no more items */
			}
		}
		ret = WIFI_CAST_ERR_WAIT_TIMEOUT;
	}

	return ret;
}

static int wifi_cast_send_with_type(wifi_cast_frame_type_t type, wifi_cast_node_t *pnode, u8 *data, int data_len, wifi_cast_frame_info_t *info)
{
	struct wifi_cast_qos_hdr 	*pwlanhdr;
	struct wifi_cast_frame_hdr 	*pwcasthdr;
	u8 *pframe = NULL;
	u16	pframe_len = 0;
	u16	fctrl = 0;
	int wlanhdr_len = 0;
	int hdr_len = 0;
	char snap[8] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0xFF, 0xFF};
	int ret = WIFI_CAST_ERR;
	int set_channel_flag = 0; /* tracks whether this call switched channel (CHANNEL_ALL DATA path only) */

	struct rtw_raw_frame_desc raw_data_desc = {
		.wlan_idx		= STA_WLAN_INDEX,
		.ac_queue		= info->ac_queue,
	};

	wlanhdr_len = WIFI_CAST_MAC_HEADER_LEN;
	if (pnode->encrypt) {
		wlanhdr_len += WLAN_MAX_IV_LEN; // add iv_len
	}

	hdr_len = WIFI_CAST_HDR_LEN_ALIGNED(wlanhdr_len);

	/*
	 * Use the pre-allocated frame buffer — no per-call malloc/free.
	 * DATA sends run under send_lock (exclusive ownership of tx_frame_buf).
	 * ACK sends run in the promisc callback (single-threaded WiFi driver context,
	 * exclusive ownership of ack_frame_buf).
	 * Only the header region needs to be zeroed; the data portion is
	 * overwritten by the memcpy below.
	 */
	if (type == WIFI_CAST_DATA) {
		pframe = g_wifi_cast_adapter->tx_frame_buf;
	} else {
		pframe = g_wifi_cast_adapter->ack_frame_buf;
	}
	memset(pframe, 0, hdr_len);

	/* make wlan header */
	pwlanhdr = (struct wifi_cast_qos_hdr *)(pframe);

	SetFrameType(&fctrl, RTW_DATA | BIT(7));
	SetFrDs(&fctrl);
	memcpy(pwlanhdr->addr1, pnode->mac, ETH_ALEN);  // RA=DA
	memcpy(pwlanhdr->addr2, g_wifi_cast_adapter->mac_addr_self, ETH_ALEN); // TA=BSSID
	memcpy(pwlanhdr->addr3, g_wifi_cast_adapter->mac_addr_self, ETH_ALEN); // SA
	pwlanhdr->duration_id = info->duration_id;

	if (pnode->encrypt) {
		SetPrivacy(&fctrl);
	}

	pwlanhdr->frame_ctl = fctrl;
	pwlanhdr->qc = 0;
	memcpy(pframe + wlanhdr_len - WLAN_SNAP_HEADER, snap, 8);

	/* make wifi cast header */
	pwcasthdr = (struct wifi_cast_frame_hdr *)(pframe + wlanhdr_len);
	strncpy((char *)pwcasthdr->magic, WIFI_CAST_MAGIC, sizeof(pwcasthdr->magic));
	pwcasthdr->magic_num = info->magic_num ? info->magic_num : rand() & 0xFFFF;
	pframe_len += hdr_len;

	switch (type) {
	case WIFI_CAST_DATA:
		pwcasthdr->type |= WIFI_CAST_TYPE_DATA;

		if (info->ack && !IS_BROADCAST(pnode->mac)) {
			pwcasthdr->type |= WIFI_CAST_TYPE_NEED_ACK;
		}
		raw_data_desc.retry_limit = info->retry_limit;
		raw_data_desc.tx_rate = info->tx_rate;

		memcpy(pframe + pframe_len, data, data_len);
		pframe_len += data_len;
		g_wifi_cast_adapter->tx_seq++;
		pwcasthdr->seq = g_wifi_cast_adapter->tx_seq & 0xFFFF;
		break;
	case WIFI_CAST_ACK:
		pwcasthdr->seq = g_wifi_cast_adapter->rx_seq;
		pwcasthdr->type |= WIFI_CAST_TYPE_ACK;
		break;
	}
	RTK_LOGD(TAG, "%s, src: "MAC_FMT", dst: "MAC_FMT", size: %d, type: %x, seq: %d, magic_num: %x\n",
			 __func__, MAC_ARG(g_wifi_cast_adapter->mac_addr_self), MAC_ARG(pnode->mac), data_len, pwcasthdr->type, pwcasthdr->seq, pwcasthdr->magic_num);

	raw_data_desc.buf = (u8 *)pframe;
	raw_data_desc.buf_len = pframe_len;
	raw_data_desc.device_id = wifi_cast_get_mac_id(pnode->mac);
	int tx_attempts = 1 + info->retransmit_count;

	/* Pre-compute sum of exponential weights so per-attempt timeouts sum to wait_ms.
	 * Weight for attempt i: min(1<<i, 50), matching the original backoff shape. */
	u32 weight_sum = 0;
	for (int i = 0; i < tx_attempts; i++) {
		weight_sum += (u32)(i < 6 ? (1U << i) : 50U);
	}

	u8 success_times = 0;

	/* For CHANNEL_ALL data frames, collect the channel list once up-front.
	 * ACK frames always use the current channel to avoid uninitialized ch_list. */
	u8 ch_count = 1;
	if (info->channel == WIFI_CAST_CHANNEL_ALL && type != WIFI_CAST_ACK) {
		wifi_get_channel_list(&g_wifi_cast_adapter->ch_list_buf);
		ch_count = g_wifi_cast_adapter->ch_list_buf.ch_num;
	}

	for (int ch = 0; ch < ch_count; ++ch) {
		if (ch_count > 1) {
			wifi_set_channel(g_wifi_cast_adapter->if_idx, g_wifi_cast_adapter->ch_list_buf.ch_info[ch].channel);
			set_channel_flag = 1;
		}

		if (info->ack && !IS_BROADCAST(pnode->mac)) {
			/* Reliable path: up to tx_attempts attempts with exponential
			 * back-off (attempt index drives the delay in wifi_cast_send_process).
			 * Exit immediately on ACK confirmation.
			 *
			 * Non-blocking path (info->non_block): send once per channel without
			 * waiting for ACK; the upper layer's flush task handles ACK correlation.
			 * The channel loop continues so all channels are still covered.
			 *
			 * Broadcast is excluded: send_process() never marks ACK success for
			 * broadcast addresses, so ack=1 + broadcast falls through to the
			 * fire-and-forget path below to avoid blocking on every retransmit. */
			for (int attempt = 0; attempt < tx_attempts; ++attempt) {
				ret = wifi_send_raw_frame(&raw_data_desc);
				if (ret != WIFI_CAST_OK) {
					continue;
				}
				success_times++;
				if (info->non_block) {
					break; /* skip ACK wait; channel loop continues */
				}
				u8 ack_rcvd = 0;
				u32 w = (u32)(attempt < 6 ? (1U << attempt) : 50U);
				u32 per_attempt_ms = info->wait_ms * w / weight_sum;
				if (per_attempt_ms == 0) {
					per_attempt_ms = 1;
				}
				ret = wifi_cast_send_process(pnode->mac, pwcasthdr, &ack_rcvd, per_attempt_ms);
				if (ret == WIFI_CAST_OK && ack_rcvd) {
					goto exit;
				}
			}
		} else {
			/* Unreliable / broadcast path: fire tx_attempts times, no ACK wait. */
			for (int attempt = 0; attempt < tx_attempts; ++attempt) {
				ret = wifi_send_raw_frame(&raw_data_desc);
				if (ret == WIFI_CAST_OK) {
					success_times++;
				}
			}
		}

		RTK_LOGD(TAG, "%s, channel: %d\n", __func__,
				 set_channel_flag
				 ? g_wifi_cast_adapter->ch_list_buf.ch_info[ch].channel
				 : g_wifi_cast_adapter->channel);
	}

	/* At least one send succeeded but last attempt hit TX_BUF_FULL → return OK. */
	if (ret == -RTK_ERR_WIFI_TX_BUF_FULL && success_times > 0) {
		ret = WIFI_CAST_OK;
	}
exit:
	if (set_channel_flag) {
		wifi_set_channel(g_wifi_cast_adapter->if_idx, g_wifi_cast_adapter->channel);
	}
	/* pframe is pre-allocated — do not free here */
	return ret;
}

wcast_err_t wifi_cast_send(wifi_cast_node_t *pnode, u8 *data,
						   int data_len, wifi_cast_frame_info_t *info)
{
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);
	wifi_cast_node_t *dst_node;
	wcast_err_t ret = WIFI_CAST_ERR;

	if (!data || data_len == 0) {
		RTK_LOGE(TAG, "%s, invalid data, data_len(%d)\n", __func__, data_len);
		return WIFI_CAST_ERR_INVALID_DATA;
	}

	if (data_len > (int)g_wifi_cast_adapter->max_frame_len) {
		RTK_LOGE(TAG, "%s, data length(%d) over than max length(%d)\n", __func__, data_len, g_wifi_cast_adapter->max_frame_len);
		return WIFI_CAST_ERR_INVALID_DATA;
	}

	if (pnode == NULL) {
		RTK_LOGE(TAG, "%s, pnode is NULL\n", __func__);
		return WIFI_CAST_ERR_INVALID_DATA;
	}

	if ((dst_node = wifi_cast_get_node_info(pnode)) == NULL) {
		RTK_LOGE(TAG, "%s, dst node is NULL\n", __func__);
		return WIFI_CAST_ERR_INVALID_DATA;
	}

	wifi_cast_frame_info_t fi;
	if (info) {
		memcpy(&fi, info, sizeof(fi));
	} else {
		memcpy(&fi, &g_default_frame_info, sizeof(fi));
	}

	if (fi.ack && IS_BROADCAST(dst_node->mac)) {
		RTK_LOGW(TAG, "%s, ack=1 has no effect for broadcast, sending without ACK\n", __func__);
	}

	rtos_sema_take(g_wifi_cast_adapter->send_lock, 0xFFFFFFFF);
	ret = wifi_cast_send_with_type(WIFI_CAST_DATA, dst_node, data, data_len, &fi);
	rtos_sema_give(g_wifi_cast_adapter->send_lock);
	return ret;
}

wcast_err_t wifi_cast_register_recv_cb(wifi_cast_recv_cb_t recv_cb)
{
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);

	g_wifi_cast_adapter->recv_cb = recv_cb;
	return WIFI_CAST_OK;
}

wcast_err_t wifi_cast_register_ack_notify(wifi_cast_ack_notify_t hook)
{
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);
	g_wifi_cast_adapter->ack_notify = hook;
	return WIFI_CAST_OK;
}

wcast_err_t wifi_cast_init(wifi_cast_config_t *pconfig)
{
	wcast_err_t ret = WIFI_CAST_ERR_NO_MEMORY;
	u8 join_status = RTW_JOINSTATUS_UNKNOWN;
	struct wifi_cast_node_priv 	*pnode_priv;
	struct rtw_wifi_setting ap_info;
	struct rtw_mac  src_mac = {0};

	if (g_wifi_cast_adapter && g_wifi_cast_adapter->initialized) {
		RTK_LOGI(TAG, "%s, wifi cast already initialized\n", __func__);
		return WIFI_CAST_OK;
	}

	g_wifi_cast_adapter = (struct wifi_cast_priv_adapter *)rtos_mem_zmalloc(sizeof(struct wifi_cast_priv_adapter));
	if (g_wifi_cast_adapter == NULL) {
		RTK_LOGE(TAG, "%s, malloc failed!\n", __func__);
		return WIFI_CAST_ERR_NO_MEMORY;
	}

	g_msg_seq_cache = (struct wifi_cast_msg_cache_entry *)rtos_mem_zmalloc(sizeof(struct wifi_cast_msg_cache_entry) * MAX_CACHE_NUM);
	if (g_msg_seq_cache == NULL) {
		RTK_LOGE(TAG, "%s, malloc failed!\n", __func__);
		goto err_free;
	}

	/* Initialize parameters */
	g_wifi_cast_adapter->if_idx = STA_WLAN_INDEX;

	if (wifi_get_join_status(&join_status) == RTK_SUCCESS && join_status == RTW_JOINSTATUS_SUCCESS) {
		wifi_get_setting(g_wifi_cast_adapter->if_idx, &ap_info);
		RTK_LOGI(TAG, "device already connected to ssid: %s, channel: %d\n", ap_info.ssid, ap_info.channel);
		g_wifi_cast_adapter->channel = ap_info.channel;
	} else {
		RTK_LOGI(TAG, "device is not connected to ap, now set channel\n");
		if (pconfig->channel == 0) {
			RTK_LOGI(TAG, "%s, channel is %d, please set channel\n", __func__, pconfig->channel);
			ret = WIFI_CAST_ERR;
			goto err_free;
		}
		g_wifi_cast_adapter->channel = pconfig->channel;
		RTK_LOGI(TAG, "%s, set channel to %d\n", __func__, g_wifi_cast_adapter->channel);
		wifi_set_channel(g_wifi_cast_adapter->if_idx, g_wifi_cast_adapter->channel);
	}

	wifi_get_mac_address(0, &src_mac, 0);
	memcpy(g_wifi_cast_adapter->mac_addr_self, src_mac.octet, ETH_ALEN);

	/* Worst-case header size (encrypt=1) for buffer pre-allocation. */
	g_wifi_cast_adapter->hdr_overhead = (u32)WIFI_CAST_HDR_LEN_ALIGNED(WIFI_CAST_MAC_HEADER_LEN + WLAN_MAX_IV_LEN);

	{
		int _max = (int)wifi_user_config.skb_buf_size
				   - (int)g_wifi_cast_adapter->hdr_overhead
				   - (int)SKB_DATA_ALIGN(SKB_WLAN_TX_EXTRA_LEN);
		if (_max <= 0) {
			RTK_LOGE(TAG, "%s, skb_buf_size(%u) too small (hdr_overhead=%u), init failed\n",
					 __func__, wifi_user_config.skb_buf_size, g_wifi_cast_adapter->hdr_overhead);
			ret = WIFI_CAST_ERR;
			goto err_free;
		}
		g_wifi_cast_adapter->max_frame_len = (u32)_max;
	}
	RTK_LOGI(TAG, "%s, hdr_overhead=%u max_frame_len=%u\n",
			 __func__, g_wifi_cast_adapter->hdr_overhead, g_wifi_cast_adapter->max_frame_len);

	/* Pre-allocate TX frame buffers (eliminates per-send malloc/free). */
	g_wifi_cast_adapter->tx_frame_buf = (u8 *)rtos_mem_malloc(
											g_wifi_cast_adapter->hdr_overhead + g_wifi_cast_adapter->max_frame_len);
	if (!g_wifi_cast_adapter->tx_frame_buf) {
		RTK_LOGE(TAG, "%s, tx_frame_buf malloc failed\n", __func__);
		goto err_free;
	}

	g_wifi_cast_adapter->ack_frame_buf = (u8 *)rtos_mem_malloc(g_wifi_cast_adapter->hdr_overhead);
	if (!g_wifi_cast_adapter->ack_frame_buf) {
		RTK_LOGE(TAG, "%s, ack_frame_buf malloc failed\n", __func__);
		goto err_ack_buf;
	}

	pnode_priv = wifi_cast_get_node_priv(g_wifi_cast_adapter);
	rtos_sema_create_static(&pnode_priv->node_chk_sema, 1, 0xFFFFFFFF);
	rtos_queue_create(&g_wifi_cast_adapter->recv_ack_queue, MAX_MSG_NUM, sizeof(struct wifi_cast_frame_hdr *));
	rtos_sema_create_static(&g_wifi_cast_adapter->send_lock, 1, 0xFFFFFFFF);
	/* enable promisc */
	wifi_cast_set_promisc(1);
	g_wifi_cast_adapter->initialized = 1;

	/* add node for broadcast */
	wifi_cast_node_t node = {0};
	memcpy(node.mac, WIFI_CAST_BROADCAST_MAC, ETH_ALEN);
	wifi_cast_add_node(&node);

	RTK_LOGI(TAG, "%s, success\n", __func__);
	return WIFI_CAST_OK;

	/* ---- error unwind ---- */
err_ack_buf:
	rtos_mem_free(g_wifi_cast_adapter->tx_frame_buf);
	g_wifi_cast_adapter->tx_frame_buf = NULL;
err_free:
	rtos_mem_free(g_msg_seq_cache);
	g_msg_seq_cache = NULL;
	rtos_mem_free(g_wifi_cast_adapter);
	g_wifi_cast_adapter = NULL;
	return ret;
}

wcast_err_t wifi_cast_deinit(wifi_cast_config_t *pconfig)
{
	UNUSED(pconfig);
	WIFI_CAST_INITIALIZED_CHECK(WIFI_CAST_ERR);
	struct wifi_cast_node_priv 	*pnode_priv = wifi_cast_get_node_priv(g_wifi_cast_adapter);
	struct wifi_cast_frame_hdr *ack_data = NULL;

	wifi_cast_del_node(NULL);
	rtos_sema_delete_static(g_wifi_cast_adapter->send_lock);
	rtos_sema_delete_static(pnode_priv->node_chk_sema);
	while (rtos_queue_message_waiting(g_wifi_cast_adapter->recv_ack_queue) != 0) {
		if (rtos_queue_receive(g_wifi_cast_adapter->recv_ack_queue, &ack_data, 0) == RTK_SUCCESS) {
			rtos_mem_free(ack_data);
		}
	}
	rtos_queue_delete(g_wifi_cast_adapter->recv_ack_queue);

	wifi_cast_set_promisc(0);

	g_wifi_cast_adapter->recv_cb = NULL;
	g_wifi_cast_adapter->ack_notify = NULL;
	g_wifi_cast_adapter->initialized = 0;

	if (g_msg_seq_cache) {
		rtos_mem_free(g_msg_seq_cache);
		g_msg_seq_cache = NULL;
	}

	if (g_wifi_cast_adapter->tx_frame_buf) {
		rtos_mem_free(g_wifi_cast_adapter->tx_frame_buf);
		g_wifi_cast_adapter->tx_frame_buf = NULL;
	}
	if (g_wifi_cast_adapter->ack_frame_buf) {
		rtos_mem_free(g_wifi_cast_adapter->ack_frame_buf);
		g_wifi_cast_adapter->ack_frame_buf = NULL;
	}

	rtos_mem_free(g_wifi_cast_adapter);
	g_wifi_cast_adapter = NULL;

	RTK_LOGI(TAG, "%s, success\n", __func__);
	return WIFI_CAST_OK;
}
