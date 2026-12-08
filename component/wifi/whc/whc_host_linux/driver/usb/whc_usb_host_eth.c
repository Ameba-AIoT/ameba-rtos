// SPDX-License-Identifier: GPL-2.0-only
/*
 * WHC ETH data path (USB interface). Kept apart from the WiFi code so the ethernet tunnel can be built
 * out (CONFIG_WHC_ETH) without touching the WiFi sources.
 */
#include <whc_host_linux.h>
#include "whc_usb_host.h"

/* parse the ETH interface endpoints: EP2 BULK IN -> eth_rx_pipe, EP3 BULK OUT -> eth_tx_pipe */
static void whc_usb_host_eth_parse_ep(struct whc_usb *priv, struct usb_interface *eth_intf)
{
	struct usb_host_interface *alt = eth_intf->cur_altsetting;
	struct usb_endpoint_descriptor *ep_desc;
	struct usb_device *usb = interface_to_usbdev(eth_intf);
	u8 ep;

	for (ep = 0; ep < alt->desc.bNumEndpoints; ep++) {
		ep_desc = &alt->endpoint[ep].desc;
		if (!usb_endpoint_xfer_bulk(ep_desc)) {
			continue;
		}
		if (usb_endpoint_dir_in(ep_desc)) {
			priv->eth_rx_pipe = usb_rcvbulkpipe(usb, usb_endpoint_num(ep_desc));
		} else {
			priv->eth_tx_pipe = usb_sndbulkpipe(usb, usb_endpoint_num(ep_desc));
		}
	}
}

/* build + submit a small pool of RX URBs on the ETH EP2 IN pipe; completions
 * enqueue into the shared rxnode_list and resubmit on the same pipe. */
static int whc_usb_host_eth_rx_init(struct whc_usb *priv)
{
	struct rtw_usbreq *req, *reqs;
	struct sk_buff *skb;
	int i, ret;

	INIT_LIST_HEAD(&priv->eth_rx_freeq);

	reqs = kzalloc(RTW_WHC_ETH_RXQ_NUM * sizeof(struct rtw_usbreq), GFP_ATOMIC);
	if (!reqs) {
		return false;
	}
	priv->eth_rxreqs = reqs;
	req = reqs;

	for (i = 0; i < RTW_WHC_ETH_RXQ_NUM; i++) {
		req->urb = usb_alloc_urb(0, GFP_ATOMIC);
		if (!req->urb) {
			goto fail;
		}
		skb = dev_alloc_skb(WHC_USB_RX_MAX_BUF_SIZE);
		if (!skb) {
			/* not on eth_rx_freeq yet, so the fail path below can not free its urb */
			usb_free_urb(req->urb);
			goto fail;
		}
		req->skb = skb;
		INIT_LIST_HEAD(&req->list);
		list_add_tail(&req->list, &priv->eth_rx_freeq);

		usb_fill_bulk_urb(req->urb, priv->usb_dev, priv->eth_rx_pipe,
						  skb->data, WHC_USB_RX_MAX_BUF_SIZE, whc_usb_host_rx_complete, req);
		ret = usb_submit_urb(req->urb, GFP_ATOMIC);
		if (ret) {
			list_del_init(&req->list);
			dev_kfree_skb_any(skb);
			req->skb = NULL;
			usb_free_urb(req->urb);
			printk("submit eth rx urb fail=%d\n", ret);
			goto fail;
		}
		req++;
	}
	return true;

fail:
	while (!list_empty(&priv->eth_rx_freeq)) {
		req = list_entry(priv->eth_rx_freeq.next, struct rtw_usbreq, list);
		/* kill first: these urbs were submitted, so the host controller may still be writing into
		 * req->skb->data and the skb can only be freed once the urb is dead */
		usb_kill_urb(req->urb);
		if (req->skb) {
			dev_kfree_skb_any(req->skb);
		}
		usb_free_urb(req->urb);
		list_del(priv->eth_rx_freeq.next);
	}
	kfree(reqs);
	priv->eth_rxreqs = NULL;
	return false;
}

/* find the ETH interface (vendor triple ff/00/02), claim it, parse EPs and arm RX.
 * driven from the WiFi-interface probe so netdev is registered exactly once. */
void whc_usb_host_eth_probe(struct whc_usb *priv, struct usb_device *usb, struct usb_driver *drv)
{
	struct usb_interface *eth_intf = NULL;
	struct usb_host_interface *alt;
	int i;

	if (!usb->actconfig) {
		return;
	}
	for (i = 0; i < usb->actconfig->desc.bNumInterfaces; i++) {
		struct usb_interface *it = usb->actconfig->interface[i];
		if (!it) {
			continue;
		}
		alt = it->cur_altsetting;
		if (alt->desc.bInterfaceClass == RTW_WHC_ITF_CLASS &&
			alt->desc.bInterfaceSubClass == RTW_WHC_ITF_SUBCLASS &&
			alt->desc.bInterfaceProtocol == RTW_WHC_ETH_ITF_PROTOCOL) {
			eth_intf = it;
			break;
		}
	}
	if (!eth_intf) {
		return;	/* WiFi-only device: no ETH interface */
	}

	if (usb_driver_claim_interface(drv, eth_intf, priv) != 0) {
		dev_err(priv->dev, "claim eth interface fail\n");
		return;
	}

	whc_usb_host_eth_parse_ep(priv, eth_intf);
	if (!priv->eth_rx_pipe || !priv->eth_tx_pipe) {
		dev_err(priv->dev, "eth ep parse fail rx=%u tx=%u\n", priv->eth_rx_pipe, priv->eth_tx_pipe);
		goto release;
	}
	if (whc_usb_host_eth_rx_init(priv) != true) {
		dev_err(priv->dev, "eth rx pool init fail\n");
		goto release;
	}
	/* Register eth0 only now: the pipes and the rx pool are ready, so a CTRL_INIT sent right after
	 * registration reaches EP3 (with eth_tx_pipe unset it would go out on a WiFi endpoint). A WiFi-only
	 * device returned above and never gets an eth0. */
	if (rtw_eth_iface_alloc() != 0) {
		goto release;
	}
	dev_info(priv->dev, "whc eth interface claimed (rx=EP2 IN, tx=EP3 OUT)\n");
	return;

release:
	/* The interface is claimed but unusable: tear down the rx pool (a no-op when rx_init already did) and
	 * clear the pipes so whc_usb_host_send_data() stops routing ETH events to EP3, then hand the interface
	 * back so it is not left bound to this driver. This runs in the WiFi interface's probe; the disconnect
	 * it triggers for the ETH interface only clears intfdata. */
	whc_usb_host_eth_disconnect(priv);
	usb_driver_release_interface(drv, eth_intf);
}

void whc_usb_host_eth_disconnect(struct whc_usb *priv)
{
	struct rtw_usbreq *req, *next;

	/* The rx pool is absent when the probe release path gets here after parse_ep or rx_init failed, but the
	 * pipes may already be set, so they are cleared below on every path. */
	if (priv->eth_rxreqs) {
		/* every req on eth_rx_freeq owns an allocated urb (see whc_usb_host_eth_rx_init) */
		req = NULL;
		list_for_each_entry_safe(req, next, &priv->eth_rx_freeq, list) {
			/* kill first (waits for the completion handler, which does not resubmit on -ENOENT), then free
			 * the skb the urb was receiving into */
			usb_kill_urb(req->urb);
			if (req->skb) {
				dev_kfree_skb_any(req->skb);
				req->skb = NULL;
			}
			usb_free_urb(req->urb);
			list_del_init(&req->list);
		}
		kfree(priv->eth_rxreqs);
		priv->eth_rxreqs = NULL;
	}

	/* Clear the pipes only after the urbs are dead: whc_usb_host_rx_complete() tells ETH from WiFi urbs by
	 * comparing against eth_rx_pipe, so clearing earlier would let an in-flight ETH transfer be handled as WiFi.
	 * Take priv->lock, which whc_usb_host_send_data() holds while it reads eth_tx_pipe and submits: a sender
	 * either finishes with the old pipe before this, or sees 0 and drops the ETH message. Both callers run in
	 * process context and do not hold the lock. */
	mutex_lock(&priv->lock);
	priv->eth_rx_pipe = 0;
	priv->eth_tx_pipe = 0;
	mutex_unlock(&priv->lock);
}
