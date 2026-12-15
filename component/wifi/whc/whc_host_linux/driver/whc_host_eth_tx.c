// SPDX-License-Identifier: GPL-2.0-only
/*
 * WHC ETH data path (host->dev tx). Kept apart from the WiFi code so the ethernet tunnel can be built
 * out (CONFIG_WHC_ETH) without touching the WiFi sources.
 */
#include <whc_host_linux.h>

/* enqueue a fully-built eth skb (data starts at the TX-desc region) to the xmit thread,
 * so the actual (sleeping) send happens in thread context, not in ndo_start_xmit.
 * ETH has its own queue: the thread keeps sending it during a WiFi scan and WiFi's stop/drop
 * thresholds do not see it. Both queues share the thread, so a blocked send_data still stalls both.
 * Returns 0 when the skb was handed over, -1 when it was dropped (and freed). */
int whc_eth_enqueue(struct sk_buff *skb)
{
	struct xmit_priv_t *xmit_priv = &global_idev.xmit_priv;
	struct whc_msg_node *p_node = kzalloc(sizeof(*p_node), GFP_ATOMIC);

	if (!p_node) {
		dev_kfree_skb_any(skb);
		return -1;
	}
	p_node->msg = skb;
	spin_lock(&xmit_priv->lock);
	list_add_tail(&p_node->list, &xmit_priv->eth_queue_head);
	atomic_inc(&xmit_priv->eth_msg_num);
	spin_unlock(&xmit_priv->lock);
	up(&xmit_priv->tx_sema);
	return 0;
}

struct whc_msg_node *whc_eth_dequeue(struct xmit_priv_t *xmit_priv)
{
	struct whc_msg_node *p_node = NULL;

	spin_lock_irq(&xmit_priv->lock);
	if (!list_empty(&xmit_priv->eth_queue_head)) {
		p_node = list_first_entry(&xmit_priv->eth_queue_head, struct whc_msg_node, list);
		list_del(&p_node->list);
		atomic_dec(&xmit_priv->eth_msg_num);
	}
	spin_unlock_irq(&xmit_priv->lock);

	return p_node;
}

/* eth0 ndo_start_xmit: prepend TX descriptor room + WHC_ETH_EVT_XMIT header, then enqueue */
netdev_tx_t whc_eth_xmit_entry(struct sk_buff *skb, struct net_device *ndev)
{
	struct whc_eth_msg_info *hdr;
	u32 need_headroom, pad_len, data_len;

	data_len = skb->len;	/* pure ethernet frame length */

	/* eth0 is not in global_idev.pndev[], so the WiFi stop/wake logic never throttles it. Without a bound a
	 * bridged eth0 sending faster than USB drains would grow its queue (a node + skb each) until memory runs
	 * out, so drop at the same depth WiFi does. Only data frames are limited: whc_eth_send_ctrl() also uses
	 * whc_eth_enqueue() and a lost CTRL_INIT is never retried. */
	if (atomic_read(&global_idev.xmit_priv.eth_msg_num) >= PKT_DROP_THRES) {
		ndev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	/* header = TX descriptor + ETH msg header; then 4-byte align pad (same as WiFi path) */
	need_headroom = SIZE_TX_DESC + sizeof(*hdr);
	pad_len = BUF_ALIGN_SZ ? ((uintptr_t)(skb->data - need_headroom) % BUF_ALIGN_SZ) : 0;
	need_headroom += pad_len;

	if (skb_headroom(skb) < need_headroom) {
		if (pskb_expand_head(skb, need_headroom, 0, GFP_ATOMIC)) {
			ndev->stats.tx_dropped++;
			dev_kfree_skb_any(skb);
			return NETDEV_TX_OK;
		}
	}
	skb_push(skb, need_headroom);

	/* header at data + SIZE_TX_DESC; the leading SIZE_TX_DESC bytes (0 on USB) are
	 * reserved for the bus TX desc */
	hdr = (struct whc_eth_msg_info *)(skb->data + SIZE_TX_DESC);
	hdr->event = WHC_ETH_EVT_XMIT;
	hdr->data_len = data_len;
	hdr->pad_len = pad_len;

	if (whc_eth_enqueue(skb) != 0) {
		ndev->stats.tx_dropped++;
		return NETDEV_TX_OK;
	}
	ndev->stats.tx_packets++;
	ndev->stats.tx_bytes += data_len;
	return NETDEV_TX_OK;
}

/* host->dev control command (CTRL_INIT / CTRL_STOP), also over the ETH channel */
void whc_eth_send_ctrl(u8 cmd)
{
	struct whc_eth_ctrl_msg *ctrl;
	struct sk_buff *skb;
	u32 body = SIZE_TX_DESC + sizeof(*ctrl);
	u32 misalign;

	skb = dev_alloc_skb(body + BUF_ALIGN_SZ);
	if (!skb) {
		/* a lost CTRL_INIT is never retried: eth0 would stay without a MAC and carrier */
		dev_err(global_idev.pwhc_dev, "eth ctrl %u dropped: no skb\n", cmd);
		return;
	}
	/* keep skb->data aligned to BUF_ALIGN_SZ for the bus transfer (no-op on USB) */
	misalign = BUF_ALIGN_SZ ? (((uintptr_t)skb->data) & (BUF_ALIGN_SZ - 1)) : 0;
	if (misalign) {
		skb_reserve(skb, BUF_ALIGN_SZ - misalign);
	}
	ctrl = (struct whc_eth_ctrl_msg *)(skb_put(skb, body) + SIZE_TX_DESC);
	/* dev_alloc_skb does not zero the data area: rsvd[] would otherwise send stale heap contents
	 * to the device */
	memset(ctrl, 0, sizeof(*ctrl));
	ctrl->event = WHC_ETH_EVT_CTRL;
	ctrl->cmd = cmd;

	if (whc_eth_enqueue(skb) != 0) {
		dev_err(global_idev.pwhc_dev, "eth ctrl %u dropped: no node\n", cmd);
	}
}
