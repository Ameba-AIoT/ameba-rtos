// SPDX-License-Identifier: GPL-2.0-only
/*
 * WHC ETH data path (dev->host rx). Kept apart from the WiFi code so the ethernet tunnel can be built
 * out (CONFIG_WHC_ETH) without touching the WiFi sources.
 */
#include <whc_host_linux.h>

/* dev->host ethernet frame (WHC_ETH_EVT_RECV). Takes ownership of pskb. */
void whc_host_eth_recv(struct sk_buff *pskb)
{
	struct whc_eth_msg_info *hdr = (struct whc_eth_msg_info *)(pskb->data + SIZE_RX_DESC);
	/* WHY(76896): ETH rx-complete records actual_length in skb->len; tailroom is not valid payload. */
	u32 rx_len = pskb->len;
	u32 hdr_off, frame_end, rx_bytes;
	struct net_device *ndev;

	/* Check the header and payload against received bytes, not buffer capacity. Bound pad_len first
	 * to prevent hdr_off overflow, and check hdr_off before subtracting to prevent underflow. */
	if (rx_len < SIZE_RX_DESC + sizeof(*hdr) || hdr->pad_len > 3) {
		kfree_skb(pskb);
		return;
	}
	hdr_off = SIZE_RX_DESC + sizeof(*hdr) + hdr->pad_len;
	if (hdr_off > rx_len || hdr->data_len < ETH_HLEN || hdr->data_len > rx_len - hdr_off) {
		kfree_skb(pskb);
		return;
	}
	frame_end = hdr_off + hdr->data_len;

	/* ndev is freed by rtw_eth_iface_free() after synchronize_rcu(): keep it inside the read lock */
	rcu_read_lock();
	ndev = rcu_dereference(whc_eth_ndev);
	if (!ndev) {
		rcu_read_unlock();
		kfree_skb(pskb);
		return;
	}
	/* Only deliver the validated frame, not any trailing bytes in the USB transfer. */
	skb_trim(pskb, frame_end);
	skb_pull(pskb, hdr_off);
	pskb->dev = ndev;
	pskb->protocol = eth_type_trans(pskb, ndev);
	pskb->ip_summed = CHECKSUM_NONE;
	/* netif_rx() takes the skb: it may already be processed or freed on return, so read len first */
	rx_bytes = pskb->len;
	if (netif_rx(pskb) == NET_RX_SUCCESS) {
		ndev->stats.rx_packets++;
		ndev->stats.rx_bytes += rx_bytes;
	} else {
		ndev->stats.rx_dropped++;
	}
	rcu_read_unlock();
}

/* dev->host status notify (WHC_ETH_EVT_STATUS). Takes ownership of pskb. */
void whc_host_eth_status(struct sk_buff *pskb)
{
	struct whc_eth_status_msg *s = (struct whc_eth_status_msg *)(pskb->data + SIZE_RX_DESC);

	if (pskb->len >= SIZE_RX_DESC + sizeof(*s)) {
		whc_host_eth_status_handler(s);
	}
	kfree_skb(pskb);
}
