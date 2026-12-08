// SPDX-License-Identifier: GPL-2.0-only
/*
 * WHC ETH data path (eth0 netdev). Kept apart from the WiFi code so the ethernet tunnel can be built
 * out (CONFIG_WHC_ETH) without touching the WiFi sources.
 */
#include <whc_host_linux.h>

/* Independent eth0 for the WHC ETH data path. Not in global_idev.pndev[], no wiphy/wdev,
 * uses its own dev->stats (do NOT reuse rtw_ndev_get_stats: it indexes by rtw_netdev_idx). */
/* Read by the rx thread (whc_host_recv_dispatch) while rtw_eth_iface_free() runs on the disconnect path:
 * readers must hold rcu_read_lock() and use rcu_dereference(); the free path clears it and waits in
 * synchronize_rcu() before the netdev is unregistered and freed. */
struct net_device __rcu *whc_eth_ndev = NULL;

static int whc_eth_ndo_open(struct net_device *ndev)
{
	(void)ndev;
	/* async: MAC address and carrier are set when CTRL_INIT reply (INIT_DONE) arrives */
	whc_eth_send_ctrl(WHC_ETH_CTRL_INIT);
	return 0;
}

static int whc_eth_ndo_stop(struct net_device *ndev)
{
	netif_carrier_off(ndev);
	netif_stop_queue(ndev);
	whc_eth_send_ctrl(WHC_ETH_CTRL_STOP);
	return 0;
}

static const struct net_device_ops whc_eth_ndev_ops = {
	.ndo_open = whc_eth_ndo_open,
	.ndo_stop = whc_eth_ndo_stop,
	.ndo_start_xmit = whc_eth_xmit_entry,
};

/* Registers eth0. Must be called once the ETH USB interface is claimed and its pipes are ready: the
 * netdev can be brought up as soon as it is registered, and CTRL_INIT has to reach EP3. Returns 0 on success. */
int rtw_eth_iface_alloc(void)
{
	struct net_device *ndev = alloc_etherdev(0);

	if (!ndev) {
		dev_err(global_idev.pwhc_dev, "alloc eth netdev fail!\n");
		return -ENOMEM;
	}
	ndev->netdev_ops = &whc_eth_ndev_ops;
	/* room for the bus TX desc + ETH header + align slack (desc/align are 0 on USB) */
	ndev->needed_headroom = SIZE_TX_DESC + sizeof(struct whc_eth_msg_info) + BUF_ALIGN_SZ;
	SET_NETDEV_DEV(ndev, global_idev.pwhc_dev);
	if (dev_alloc_name(ndev, "eth%d") < 0) {
		dev_err(global_idev.pwhc_dev, "eth dev_alloc_name fail!\n");
	}
	/* publish before register_netdev: the device may send INIT_DONE as soon as it is opened,
	 * and the rx path looks it up here */
	rcu_assign_pointer(whc_eth_ndev, ndev);
	if (register_netdev(ndev)) {
		dev_err(global_idev.pwhc_dev, "register eth netdev fail!\n");
		RCU_INIT_POINTER(whc_eth_ndev, NULL);
		synchronize_rcu();
		free_netdev(ndev);
		return -ENODEV;
	}
	/* MAC address and link state are set by the CTRL_INIT reply */
	netif_carrier_off(ndev);
	return 0;
}

void rtw_eth_iface_free(void)
{
	struct net_device *ndev = rcu_dereference_protected(whc_eth_ndev, 1);

	if (!ndev) {
		return;
	}
	/* Stop the rx thread from finding the netdev, then wait for readers that already did: it keeps
	 * using it (eth_type_trans, stats, netif_rx) inside rcu_read_lock() and can still be running
	 * here, since it is only stopped later in whc_host_deinit().
	 * RCU only covers those readers. A skb they passed to netif_rx() sits in the per-CPU backlog with
	 * skb->dev set and is processed after rcu_read_unlock(). Nothing here flushes that: it relies on the
	 * core, which unregister_netdev() uses to drop/process backlog skbs of the device before it returns,
	 * as for any other driver that calls netif_rx(). That holds only because the pointer is cleared first,
	 * so no new skb can reference this ndev once unregistering starts. Do not reorder these steps. */
	RCU_INIT_POINTER(whc_eth_ndev, NULL);
	synchronize_rcu();
	unregister_netdev(ndev);
	free_netdev(ndev);
}

/* dev->host status reply / async notify (called from whc_host_recv_dispatch) */
void whc_host_eth_status_handler(struct whc_eth_status_msg *s)
{
	struct net_device *ndev;

	rcu_read_lock();
	ndev = rcu_dereference(whc_eth_ndev);
	if (!ndev) {
		rcu_read_unlock();
		return;
	}

	if (s->type == WHC_ETH_STATUS_INIT_DONE) {
#if (LINUX_VERSION_CODE < KERNEL_VERSION(5, 17, 0))
		memcpy((void *)ndev->dev_addr, s->mac, ETH_ALEN);
#else
		eth_hw_addr_set(ndev, s->mac);
#endif
	}

	/* both INIT_DONE and LINK_CHG carry the current link state */
	if (s->link_up) {
		netif_carrier_on(ndev);
		netif_wake_queue(ndev);
	} else {
		netif_carrier_off(ndev);
		netif_stop_queue(ndev);
	}
	rcu_read_unlock();
}
