// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek wireless local area network IC driver.
 *
 * Copyright(c) 2024 Realtek Corporation. All rights reserved.
 */
#include <whc_host_linux.h>

struct rtw_usbreq *whc_usb_host_dequeue(struct list_head *q, int *counter)
{
	struct whc_usb *priv = &whc_usb_host_priv;
	unsigned long flags;
	struct rtw_usbreq  *req;

	spin_lock_irqsave(&priv->usb_qlock, flags);
	if (list_empty(q)) {
		spin_unlock_irqrestore(&priv->usb_qlock, flags);
		return NULL;
	}
	req = list_entry(q->next, struct rtw_usbreq, list);
	list_del(&req->list);
	if (counter) {
		(*counter)--;
	}
	spin_unlock_irqrestore(&priv->usb_qlock, flags);

	return req;

}
void whc_usb_host_enqueue(struct list_head *q, struct rtw_usbreq *req, int *counter)
{
	struct whc_usb *priv = &whc_usb_host_priv;
	unsigned long flags;

	spin_lock_irqsave(&priv->usb_qlock, flags);
	list_add_tail(&req->list, q);
	if (counter) {
		(*counter)++;
	}
	spin_unlock_irqrestore(&priv->usb_qlock, flags);
}

#ifdef CONFIG_WHC_USB_AUTOSUSPEND
/* Resume the device (if runtime suspended) and hold it awake until the URB completes. */
static int whc_usb_host_autopm_get_intf(struct whc_usb *priv)
{
	int ret = usb_autopm_get_interface(priv->wifi_usbintf);

	if (ret) {
		dev_err(priv->dev, "autopm get fail %d\n", ret);
	}
	return ret;
}

/* Drop the ref of whc_usb_host_autopm_get_intf(); the autosuspend delay restarts from now.
 * is_sync: false from the URB completion, which runs in atomic context and must not sleep. */
static void whc_usb_host_autopm_put_intf(struct whc_usb *priv, bool is_sync)
{
	usb_mark_last_busy(priv->usb_dev);
	if (is_sync) {
		usb_autopm_put_interface(priv->wifi_usbintf);
	} else {
		usb_autopm_put_interface_async(priv->wifi_usbintf);
	}
}
#endif

static void whc_usb_host_tx_complete_cb(struct urb *urb)
{
	struct whc_usb *priv = &whc_usb_host_priv;
	struct rtw_usbreq *req = (struct rtw_usbreq *)urb->context;

#ifdef CONFIG_WHC_USB_AUTOSUSPEND
	/* also for a failed TX, or the ref would keep the device from autosuspending */
	whc_usb_host_autopm_put_intf(priv, false);
#endif

	/* A failed or cancelled transfer must still hand the req back: returning here would leak the req, its skb
	 * and the tx_inflight count, and the pool is only RTW_USB_TXQ_NUM deep, shared by WiFi and ETH (EP3 OUT).
	 * disconnect only frees the reqs that sit on tx_freeq, so a req dropped here would never be freed either. */
	if (urb->status != 0) {
		printk("tx urb sts=%d\n", urb->status);
	}

	if (req->skb) {
#ifdef WHCH_TXAGG
		if (req->is_txagg) {
			whc_host_xmitbuf_free(req->skb);
		} else
#endif
		{
			if (!req->is_buf) {
				dev_kfree_skb_any(req->skb);
			} else {
				kfree(req->skb);
			}
		}
	}

	req->skb = NULL;
	req->is_buf = 0;
#ifdef WHCH_TXAGG
	req->is_txagg = 0;
#endif
	whc_usb_host_enqueue(&priv->tx_freeq, req, NULL);
	atomic_dec(&priv->tx_inflight);
	priv->txreq_available = 1;
	wake_up(&priv->txreq_wq);

	//USB_TODO: check free urb count, may netif wake queue
}

void whc_usb_host_send_data(u8 *buf, u32 len, struct sk_buff *pskb)
{
#ifdef CONFIG_INIC_USB_ASYNC_SEND
	struct whc_usb *priv = &whc_usb_host_priv;
	struct rtw_usbreq *req;
	int ret = 0;

	if (len > WHC_USB_TX_MAX_BUF_SIZE) {
		printk("usb send data size overflow!\n");
		len = WHC_USB_TX_MAX_BUF_SIZE;
	}

	if (priv->usb_disconnecting && (!priv->usb_deregistering)) {
		if (pskb) {
			dev_kfree_skb(pskb);
		} else {
			kfree(buf);
		}
		return;
	}
	mutex_lock(&priv->lock);

#ifdef CONFIG_WHC_ETH
	/* ETH frames carry a WHC_ETH_EVT_* id at offset 0 (SIZE_TX_DESC==0) and must go out on the dedicated
	 * EP3 OUT. Without an ETH pipe (WiFi-only device, claim failed, or the ETH interface already torn down:
	 * the CTRL_STOP sent by ndo_stop on unregister always lands here) they would fall back to a WiFi
	 * endpoint, where the device parses them as a WiFi message. Drop them instead; checked before a tx
	 * req is taken so nothing has to be handed back. */
	if (!priv->eth_tx_pipe && len >= sizeof(u32)) {
		u32 ev = *(u32 *)buf;

		if (ev == WHC_ETH_EVT_XMIT || ev == WHC_ETH_EVT_CTRL) {
			goto exit_free_buf;
		}
	}
#endif

dequeue_again:
	req = whc_usb_host_dequeue(&priv->tx_freeq, NULL);
	if (req == NULL) {
		priv->txreq_available = 0;
		if (!wait_event_timeout(priv->txreq_wq, priv->txreq_available == 1, msecs_to_jiffies(500))) {
			printk("wait txreq available timeout\n");
			goto exit_free_buf;
		} else {
			goto dequeue_again;
		}
	}
#ifdef CONFIG_WHC_USB_AUTOSUSPEND
	if (whc_usb_host_autopm_get_intf(priv)) {
		whc_usb_host_enqueue(&priv->tx_freeq, req, NULL);
		goto exit_free_buf;
	}
#endif

	if (pskb) {
		req->skb = pskb;
		req->is_buf = 0;
	} else {
		req->skb = buf;
		req->is_buf = 1;
	}

	req->urb->transfer_flags |= URB_ZERO_PACKET;
	{
		unsigned int pipe;
#ifdef CONFIG_WHC_ETH
		u32 event = (len >= sizeof(u32)) ? *(u32 *)buf : 0;
		/* ETH frames carry a WHC_ETH_EVT_* id at offset 0 (SIZE_TX_DESC==0) -> dedicated EP3 OUT */
		if (event == WHC_ETH_EVT_XMIT || event == WHC_ETH_EVT_CTRL) {
			pipe = priv->eth_tx_pipe;	/* non-zero: ETH msgs were dropped above otherwise */
		} else
#endif
		{
			pipe = priv->tx_pipe[priv->out_pipe_idx];
			priv->out_pipe_idx = (priv->out_pipe_idx + 1) % WIFI_OUT_EP_NUM_TOTAL;
		}
		usb_fill_bulk_urb(req->urb, priv->usb_dev, pipe,
						  buf, len, whc_usb_host_tx_complete_cb, req);
	}
	ret = usb_submit_urb(req->urb, GFP_ATOMIC);
	if (ret) {
		printk("%s: Failed to resubmit TX URB: %d\n", __func__, ret);
		req->skb = NULL;
		req->is_buf = 0;
		whc_usb_host_enqueue(&priv->tx_freeq, req, NULL);
#ifdef CONFIG_WHC_USB_AUTOSUSPEND
		whc_usb_host_autopm_put_intf(priv, true);
#endif
		goto exit_free_buf;
	}
	atomic_inc(&priv->tx_inflight);
	mutex_unlock(&priv->lock);
	return;

exit_free_buf:
	if (pskb) {
		dev_kfree_skb(pskb);
	} else {
		kfree(buf);
	}
	mutex_unlock(&priv->lock);
#else
	struct whc_usb *priv = &whc_usb_host_priv;
	int actual_len = 0;
	char *zlp_buf;

	if (priv->usb_disconnecting && (!priv->usb_deregistering)) {
		return;
	}

	if (len > WHC_USB_TX_MAX_BUF_SIZE) {
		printk("usb send data size overflow!\n");
		len = WHC_USB_TX_MAX_BUF_SIZE;
	}

	mutex_lock(&priv->lock);
#ifdef CONFIG_WHC_USB_AUTOSUSPEND
	if (whc_usb_host_autopm_get_intf(priv)) {
		mutex_unlock(&priv->lock);
		return;
	}
#endif
	atomic_inc(&priv->tx_inflight);

	usb_bulk_msg(priv->usb_dev, priv->tx_pipe[priv->out_pipe_idx], buf, len, &actual_len, 1000);
	//printk("%s: acutul sen=%d\n", __FUNCTION__, actual_len);
	if (len % priv->tx_mps == 0) {/*send ZLP*/
		zlp_buf = kmalloc(1, GFP_KERNEL);
		usb_bulk_msg(priv->usb_dev, priv->tx_pipe[priv->out_pipe_idx], zlp_buf, 0, &actual_len, 100);
		kfree(zlp_buf);
	}
	atomic_dec(&priv->tx_inflight);
#ifdef CONFIG_WHC_USB_AUTOSUSPEND
	whc_usb_host_autopm_put_intf(priv, true);
#endif
	mutex_unlock(&priv->lock);
#endif
}

#ifdef WHCH_TXAGG
void whc_usb_host_send_xmitbuf(struct whc_xmit_buf *pxmitbuf)
{
	struct whc_usb *priv = &whc_usb_host_priv;
	struct rtw_usbreq *req;
	int ret = 0;
	u8 pipe_idx;
	u32 len = pxmitbuf->len;

	if (len > WHC_USB_TX_MAX_BUF_SIZE) {
		printk("usb send txagg size overflow!\n");
		len = WHC_USB_TX_MAX_BUF_SIZE;
	}

	if (priv->usb_disconnecting && (!priv->usb_deregistering)) {
		whc_host_xmitbuf_free(pxmitbuf);
		return;
	}
	mutex_lock(&priv->lock);

dequeue_again:
	req = whc_usb_host_dequeue(&priv->tx_freeq, NULL);
	if (req == NULL) {
		priv->txreq_available = 0;
		if (!wait_event_timeout(priv->txreq_wq, priv->txreq_available == 1, msecs_to_jiffies(500))) {
			printk("wait txreq available timeout\n");
			goto exit_free_buf;
		} else {
			goto dequeue_again;
		}
	}
#ifdef CONFIG_WHC_USB_AUTOSUSPEND
	if (whc_usb_host_autopm_get_intf(priv)) {
		whc_usb_host_enqueue(&priv->tx_freeq, req, NULL);
		goto exit_free_buf;
	}
#endif

	req->skb = pxmitbuf;
	req->is_buf = 0;
	req->is_txagg = 1;

	/* one aggregate already spans a single sta+ac queue; no per-frame flow context here, round-robin the EP */
	pipe_idx = priv->out_pipe_idx;
	priv->out_pipe_idx = (priv->out_pipe_idx + 1) % WIFI_OUT_EP_NUM_TOTAL;

	req->urb->transfer_flags |= URB_ZERO_PACKET;
	usb_fill_bulk_urb(req->urb, priv->usb_dev, priv->tx_pipe[pipe_idx],
					  pxmitbuf->pbuf, len, whc_usb_host_tx_complete_cb, req);
	ret = usb_submit_urb(req->urb, GFP_ATOMIC);
	if (ret) {
		printk("%s: Failed to submit TX URB: %d\n", __func__, ret);
		req->skb = NULL;
		req->is_buf = 0;
		req->is_txagg = 0;
		whc_usb_host_enqueue(&priv->tx_freeq, req, NULL);
#ifdef CONFIG_WHC_USB_AUTOSUSPEND
		whc_usb_host_autopm_put_intf(priv, true);
#endif
		goto exit_free_buf;
	}
	atomic_inc(&priv->tx_inflight);
	mutex_unlock(&priv->lock);
	return;

exit_free_buf:
	whc_host_xmitbuf_free(pxmitbuf);
	mutex_unlock(&priv->lock);
}
#endif

void whc_usb_host_rx_complete(struct urb *urb)
{
	/*this will run in interrupt, thus just alloc a new skb and put it on usb_req,
	 enqueue the original skb and then notify other task to process */
	struct rtw_usbreq *req;
	struct sk_buff *skb;
	struct sk_buff *skb_copy;
	struct whc_usb *priv = &whc_usb_host_priv;
	int	 ret;
	unsigned long flags;
	unsigned int pipe = urb->pipe;	/* resubmit on the same pipe (WiFi EP4 IN or ETH EP2 IN) */
#ifdef CONFIG_WHC_ETH
	bool is_eth_rx = (pipe == priv->eth_rx_pipe);
#endif

	req = (struct rtw_usbreq *)urb->context;

	/* RX traffic keeps the link busy: restart the autosuspend delay */
	usb_mark_last_busy(priv->usb_dev);

	if (urb->status != 0) {
		/* killed on purpose (suspend/autosuspend, disconnect, unplug): not an error, and autosuspend
		 * would print one line per RX URB every idle period */
		if (urb->status != -ENOENT && urb->status != -ECONNRESET && urb->status != -ESHUTDOWN) {
			printk("urb sts=%d\n", urb->status);
		}
#ifdef CONFIG_WHC_ETH
		/* The ETH pipe has no recovery of its own: every req lost here is one RX URB less, and the pool is
		 * only a few deep. Resubmit only -EOVERFLOW (device sent more than the buffer), which a retry can
		 * clear; short transfers do not show up as errors since URB_SHORT_NOT_OK is not set. Everything else is
		 * not retried here: cancel/unplug (teardown kills the urbs), and -EPIPE (halted endpoint), -EPROTO,
		 * -EILSEQ, -ETIME, which the HCD completes again at once, so resubmitting would spin in this softirq
		 * callback. This callback can not sleep, so it can not usb_clear_halt() either: such a URB stays out
		 * until the next probe.
		 * Limited to ETH to leave the WiFi error behaviour as it was; the retry itself is not ETH specific. */
		if (is_eth_rx && urb->status == -EOVERFLOW && req->skb) {
			goto resubmit;
		}
#endif
		return;
	}

#ifdef CONFIG_WHC_ETH
	/* The dispatcher reads an event first: reject short ETH transfers before it can read stale bytes.
	 * The receive skb is empty until handed over, so tailroom is the DMA buffer capacity. */
	if (is_eth_rx && (urb->actual_length < (int)sizeof(u32) || urb->actual_length > skb_tailroom(req->skb))) {
		goto resubmit;
	}
#endif

	skb = dev_alloc_skb(WHC_USB_RX_MAX_BUF_SIZE);
	if (!skb) {
		/* No new buffer: drop this frame and receive into the old one again, otherwise this URB
		 * is never resubmitted and the pipe loses one RX slot for good. */
		printk("cannot alloc skb, drop this packet\n");
		if (req->skb) {
			goto resubmit;
		}
		return;
	}

	skb_copy = req->skb;
	req->skb = skb;
#ifdef CONFIG_WHC_ETH
	/* WHY(76896): capacity is not received length. Record the ETH transfer length so a truncated
	 * message cannot expose stale buffer contents through a device-supplied data_len. WiFi is unchanged. */
	if (is_eth_rx) {
		skb_put(skb_copy, urb->actual_length);
	}
#endif

	spin_lock_irqsave(&priv->usb_rxskb_lock, flags);
	skb_queue_tail(&priv->rxnode_list, skb_copy);
	spin_unlock_irqrestore(&priv->usb_rxskb_lock, flags);
	//printk("acutul rcv=%d\n", urb->actual_length);
	whc_host_recv_notify();

resubmit:
	/* Receive into req->skb again: the new buffer on the normal path (installed above), or, from a goto,
	 * the buffer whose frame was not handed over (error, or no replacement buffer). req->skb is a void *,
	 * so go through a typed pointer to reach ->data. */
	skb = req->skb;
	usb_fill_bulk_urb(req->urb, priv->usb_dev, pipe,
					  skb->data, WHC_USB_RX_MAX_BUF_SIZE, whc_usb_host_rx_complete, req);
	ret = usb_submit_urb(req->urb, GFP_ATOMIC);
	if (ret) {
		printk("%s: Failed to resubmit URB: %d\n", __func__, ret);
	}
}

void whc_usb_host_rx_kill(struct list_head *q)
{
	struct rtw_usbreq *req;

	list_for_each_entry(req, q, list) {
		if (req->urb) {
			usb_kill_urb(req->urb);
		}
	}
}

int whc_usb_host_rx_submit(struct whc_usb *priv, struct list_head *q, unsigned int pipe, gfp_t gfp)
{
	struct rtw_usbreq *req;
	struct sk_buff *skb;
	int ret, err = 0;

	list_for_each_entry(req, q, list) {
		if (!req->urb || !req->skb) {
			continue;
		}
		skb = req->skb;
		usb_fill_bulk_urb(req->urb, priv->usb_dev, pipe,
						  skb->data, WHC_USB_RX_MAX_BUF_SIZE, whc_usb_host_rx_complete, req);
		ret = usb_submit_urb(req->urb, gfp);
		if (ret) {
			printk("%s: submit rx urb fail %d\n", __func__, ret);
			if (!err) {
				err = ret;
			}
		}
	}
	return err;
}

void whc_usb_host_recv_data(void *intf_priv)
{
	struct whc_usb *priv = (struct whc_usb *)intf_priv;
	struct sk_buff *skb;
	unsigned long flags;
	int budget = 64;

	while (budget--) {
		spin_lock_irqsave(&priv->usb_rxskb_lock, flags);
		skb = skb_dequeue(&priv->rxnode_list);
		spin_unlock_irqrestore(&priv->usb_rxskb_lock, flags);
		if (!skb) {
			break;
		}
		whc_host_recv_dispatch(skb);
	}
}


struct hci_ops_t whc_usb_host_intf_ops = {
	.send_data = whc_usb_host_send_data,
	.recv_data = whc_usb_host_recv_data,
#ifdef WHCH_TXAGG
	.send_xmitbuf = whc_usb_host_send_xmitbuf,
#endif
};

int whc_usb_host_send_event_check(u32 event_id)
{
	struct whc_usb *priv = &whc_usb_host_priv;

	/*when kernel's usb_disconnect triggered, endpoint will be disabled, thus cannot send event*/
	/*but when driver->disconnect called by unregister_usb, since soft_unbind=1,
	endpoint will not be disabled, event can still be send*/
	if (priv->usb_disconnecting && (!priv->usb_deregistering)) {
		if (event_id == WHC_API_WIFI_DISCONNECT) {
			whc_host_disconnect_indicate(0, 1, global_idev.bssid);
			complete(&global_idev.mlme_priv.disconnect_done_sema);
		}
		return -1;
	}
	return 0;
}

