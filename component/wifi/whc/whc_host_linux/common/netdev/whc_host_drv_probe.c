// SPDX-License-Identifier: GPL-2.0-only
/*
* Realtek wireless local area network IC driver.
*   This is an interface between cfg80211 and firmware in other core. The
*   commnunication between driver and firmware is IPC（Inter Process
*   Communication）bus.
*
* Copyright (C) 2023, Realtek Corporation. All rights reserved.
*/

#include <whc_host_linux.h>
#if defined(CONFIG_WHC_TSF_SYNC)
#include "whc_host_tsf_sync.h"
#endif
#ifdef CONFIG_WHC_HOST_LOG_FWD
#include "whc_host_log_fwd.h"
#endif

/* Match table for of_platform binding */
static const struct of_device_id rtw_axi_of_match[] = {
	{ .compatible = "realtek,rtl8730e_nic", },
	{},
};

MODULE_DEVICE_TABLE(of, rtw_axi_of_match);

static struct work_struct whc_netinfo_update_work;

static void whc_netinfo_update_work_handler(struct work_struct *work)
{
	whc_host_update_ip_addr();
}

/* IPv4, IPv6 IP addr notifier */
static int rtw_inetaddr_notifier_call(struct notifier_block *nb, unsigned long action, void *data)
{
	struct in_ifaddr *ifa = (struct in_ifaddr *)data;
	struct net_device *ndev;

	if (!ifa || !ifa->ifa_dev || !ifa->ifa_dev->dev) {
		return NOTIFY_DONE;
	}

	ndev = ifa->ifa_dev->dev;
	if (rtw_netdev_label(ndev) != WIFI_FULLMAC_LABEL) {
		dev_dbg(global_idev.pwhc_dev, "%s is not whc dev\n", ifa->ifa_label);
		return NOTIFY_DONE;
	}

	switch (action) {
	case NETDEV_UP:
		memcpy(global_idev.ip_addr, &ifa->ifa_address, RTW_IP_ADDR_LEN);
		dev_dbg(global_idev.pwhc_dev, "%s[%s]: up IP: [%pI4]\n", __func__, ifa->ifa_label, global_idev.ip_addr);
		schedule_work(&whc_netinfo_update_work);
		break;
	case NETDEV_DOWN:
		memset(global_idev.ip_addr, 0, RTW_IP_ADDR_LEN);
		dev_dbg(global_idev.pwhc_dev, "%s[%s]: down IP: [%pI4]\n", __func__, ifa->ifa_label, global_idev.ip_addr);
		break;
	default:
		dev_dbg(global_idev.pwhc_dev, "%s: default action\n", __func__);
		break;
	}
	return NOTIFY_DONE;
}

#if IS_ENABLED(CONFIG_IPV6)
static int rtw_inet6addr_notifier_call(struct notifier_block *nb, unsigned long action, void *data)
{
	struct inet6_ifaddr *inet6_ifa = (struct inet6_ifaddr *)data;
	struct net_device *ndev;

	if (!inet6_ifa || !inet6_ifa->idev || !inet6_ifa->idev->dev) {
		return NOTIFY_DONE;
	}

	ndev = inet6_ifa->idev->dev;
	if (rtw_netdev_label(ndev) != WIFI_FULLMAC_LABEL) {
		dev_dbg(global_idev.pwhc_dev, "Not whc dev\n");
		return NOTIFY_DONE;
	}

	switch (action) {
	case NETDEV_UP:
		memcpy(global_idev.ipv6_addr, &inet6_ifa->addr, RTW_IPv6_ADDR_LEN);
		schedule_work(&whc_netinfo_update_work);
		dev_dbg(global_idev.pwhc_dev, "%s: up IP: [%pI6]\n", __func__, global_idev.ipv6_addr);
		break;
	case NETDEV_DOWN:
		memset(global_idev.ipv6_addr, 0, RTW_IPv6_ADDR_LEN);
		dev_dbg(global_idev.pwhc_dev, "%s: down IP: [%pI6]\n", __func__, global_idev.ipv6_addr);
		break;
	default:
		dev_dbg(global_idev.pwhc_dev, "%s: default action\n", __func__);
		break;
	}
	return NOTIFY_DONE;
}
#endif

static struct notifier_block rtw_inetaddr_notifier = {
	.notifier_call = rtw_inetaddr_notifier_call
};

#if IS_ENABLED(CONFIG_IPV6)
static struct notifier_block rtw_inet6addr_notifier = {
	.notifier_call = rtw_inet6addr_notifier_call
};
#endif

void rtw_inetaddr_notifier_register(void)
{
	INIT_WORK(&whc_netinfo_update_work, whc_netinfo_update_work_handler);
	register_inetaddr_notifier(&rtw_inetaddr_notifier);
#if IS_ENABLED(CONFIG_IPV6)
	register_inet6addr_notifier(&rtw_inet6addr_notifier);
#endif
}

void rtw_inetaddr_notifier_unregister(void)
{
	cancel_work_sync(&whc_netinfo_update_work);
	unregister_inetaddr_notifier(&rtw_inetaddr_notifier);
#if IS_ENABLED(CONFIG_IPV6)
	unregister_inet6addr_notifier(&rtw_inet6addr_notifier);
#endif
}

int rtw_netdev_probe(struct device *pdev)
{
	int ret = false;

	memset(&global_idev, 0, sizeof(struct whc_device));

	/* Initialize axi_priv */
	global_idev.pwhc_dev = pdev;

	dev_dbg(global_idev.pwhc_dev, "rtw_dev_probe start\n");

#if defined(CONFIG_WHC_WIFI_API_PATH)
	whc_host_ch_switch_init();
	/*step1: alloc and init wiphy */
	ret = rtw_wiphy_init();
	if (ret == false) {
		dev_err(global_idev.pwhc_dev, "wiphy init fail");
		goto exit;
	}

	/*step3: register wiphy */
	if (wiphy_register(global_idev.pwiphy_global) != 0) {
		dev_err(global_idev.pwhc_dev, "wiphy register fail");
		goto os_ndevs_deinit;
	}
#endif
	/*step4: register netdev */
	ret = rtw_ndev_alloc();
	if (ret < 0) {
		dev_err(global_idev.pwhc_dev, "ndev alloc fail");
		goto os_ndevs_deinit;
	}

	ret = whc_host_init();
	if (ret < 0) {
		dev_err(global_idev.pwhc_dev, "llhw init fail");
		goto os_ndevs_deinit;
	}

	ret = rtw_ndev_register();
	if (ret < 0) {
		dev_err(global_idev.pwhc_dev, "ndev register fail");
		goto os_ndevs_deinit;
	}

#if defined(CONFIG_WHC_WIFI_API_PATH)
	whc_host_regd_init();
	rtw_drv_proc_init();
#ifdef CONFIG_IEEE80211R
	whc_host_ft_init();
#endif

#ifdef CONFIG_WAR_OFFLOAD
	rtw_proxy_init();
#endif
#endif

#if defined(CONFIG_WHC_CMD_PATH)
	whc_host_register_genl_family();
#endif

#if defined(CONFIG_WHC_TSF_SYNC)
	whc_host_tsf_sync_register();
#endif

	return 0; /* probe success */

os_ndevs_deinit:
#if defined(CONFIG_WHC_WIFI_API_PATH)
	whc_host_ch_switch_deinit();
#endif
	rtw_ndev_unregister();
#if defined(CONFIG_WHC_WIFI_API_PATH)
	rtw_wiphy_deinit();

exit:
#endif
	return -ENODEV;
}

int rtw_netdev_remove(struct device *pdev)
{
	dev_dbg(global_idev.pwhc_dev, "%s start.", __func__);

#ifdef CONFIG_WHC_HOST_LOG_FWD
	/* The device keeps log forwarding on after the host is gone; leaving it on stalls the next probe */
	(void)whc_host_log_forward_set(false);
#endif

#if defined(CONFIG_WHC_WIFI_API_PATH)
	rtw_drv_proc_deinit();
	whc_host_ch_switch_deinit();
#endif
	rtw_ndev_unregister();
	dev_dbg(global_idev.pwhc_dev, "unregister netdev done.");
#if defined(CONFIG_WHC_WIFI_API_PATH)
	wiphy_unregister(global_idev.pwiphy_global);

	rtw_wiphy_deinit();
#endif
	dev_dbg(global_idev.pwhc_dev, "unregister and deinit wiphy done.");

	whc_host_deinit();
	dev_dbg(global_idev.pwhc_dev, "remove llhw done.");

	pr_info("%s done\n", __func__);

#if defined(CONFIG_WHC_TSF_SYNC)
	whc_host_tsf_sync_unregister();
#endif

	memset(&global_idev, 0, sizeof(struct whc_device));
#if defined(CONFIG_WHC_CMD_PATH)
	whc_host_unregister_genl_family();
#endif
	return 0;
}

#ifdef CONFIG_WHC_HCI_IPC
static void platform_device_init(struct platform_device *pdev)
{
	unsigned long pmem_len = 0;
	struct axi_data *axi_data;

	axi_data = (struct axi_data *)kzalloc(sizeof(struct axi_data), in_interrupt() ? GFP_ATOMIC : GFP_KERNEL);
	if (!axi_data) {
		pr_err("Can't get axi_data\n");
		goto exit;
	}
	paxi_data_global = axi_data;
	axi_data->pdev = pdev;

	axi_data->wifi_reg_res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!axi_data->wifi_reg_res) {
		pr_err("Can't get axi IORESOURCE_MEM\n");
		goto free_dvobj;
	}

	pmem_len = axi_data->wifi_reg_res->end - axi_data->wifi_reg_res->start + 1;

	axi_data->wifi_reg_start = (unsigned long)devm_ioremap_resource(&pdev->dev, axi_data->wifi_reg_res);
	if (!axi_data->wifi_reg_start) {
		pr_err("Can't map CTRL mem\n");
		goto free_dvobj;
	}
	axi_data->wifi_reg_end = axi_data->wifi_reg_start + pmem_len;

	pr_info("wifi reg mapped space start: 0x%08lx len:%08lx, after map:0x%08lx\n",
			(unsigned long)axi_data->wifi_reg_res->start, pmem_len, axi_data->wifi_reg_start);

	axi_data->fw_mem_res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!axi_data->fw_mem_res) {
		pr_err("Can't get np IORESOURCE_MEM\n");
		goto free_dvobj;
	}

	pmem_len = axi_data->fw_mem_res->end - axi_data->fw_mem_res->start + 1;

	axi_data->fw_mem_start = (unsigned long)devm_ioremap_resource(&pdev->dev, axi_data->fw_mem_res);
	if (!axi_data->fw_mem_start) {
		pr_err("Can't map np mem\n");
		goto free_dvobj;
	}
	axi_data->fw_mem_end = axi_data->fw_mem_start + pmem_len;

	pr_info("fw memory mapped space start: 0x%08lx len:%08lx, after map:0x%08lx\n",
			(unsigned long)axi_data->fw_mem_res->start, pmem_len, axi_data->fw_mem_start);

	return;

free_dvobj:
	kfree((u8 *)axi_data);
	paxi_data_global = NULL;
	platform_set_drvdata(pdev, NULL);

exit:
	return ;
}

static void platform_device_deinit(struct platform_device *pdev)
{
	struct axi_data *axi_data = paxi_data_global;

	platform_set_drvdata(pdev, NULL);
	if (axi_data) {
		kfree((u8 *)axi_data);
		paxi_data_global = NULL;
	}
}

static int rtw_dev_probe(struct platform_device *pdev)
{
	int err = 0;

	platform_device_init(pdev);

	err = rtw_netdev_probe(&pdev->dev);
	if (err != 0) {
		platform_device_deinit(pdev);
	}

	return err;
}

#if (KERNEL_VERSION(6, 18, 0) <= LINUX_VERSION_CODE)
static void rtw_dev_remove(struct platform_device *pdev)
#else
static int rtw_dev_remove(struct platform_device *pdev)
#endif
{
	rtw_netdev_remove(&pdev->dev);
	platform_device_deinit(pdev);

#if (KERNEL_VERSION(6, 18, 0) <= LINUX_VERSION_CODE)
	return;
#else
	return 0;
#endif
}

static void rtw_dev_shutdown(struct platform_device *pdev)
{
	dev_dbg(global_idev.pwhc_dev, "%s", __func__);
	rtw_dev_remove(pdev);
}

static int rtw_dev_suspend(struct platform_device *pdev, pm_message_t state)
{
	u32 ret = 0;

	dev_dbg(global_idev.pwhc_dev, "%s", __func__);

	if (rtw_netdev_priv_is_on(global_idev.pndev[1])) {
		/* AP is up, stop to suspend */
		return -EPERM;
	}

	/* staion mode */
	if (whc_host_wifi_get_join_status() == RTW_JOINSTATUS_SUCCESS) {
		/* wowlan */
		ret = whc_host_update_ip_addr();
		if (ret == 0) {
			/* update ip address success, to suspend */
			/* set wowlan_state, to not schedule rx work */
			global_idev.wowlan_state = 1;
			netif_tx_stop_all_queues(global_idev.pndev[0]);
		} else {
			/* not suspend */
		}
	}

	return ret;
}

static int rtw_dev_resume(struct platform_device *pdev)
{
	dev_dbg(global_idev.pwhc_dev, "%s", __func__);

	netif_tx_start_all_queues(global_idev.pndev[0]);
	netif_tx_wake_all_queues(global_idev.pndev[0]);

	global_idev.wowlan_state = 0;

	/* wakeup recv work */
	if (!work_pending(&(global_idev.msg_priv.msg_work))) {
		schedule_work(&(global_idev.msg_priv.msg_work));
	}

	return 0;
}

static struct axi_drv_priv axi_drvpriv = {
	.rtw_axi_drv.probe = rtw_dev_probe,
	.rtw_axi_drv.remove = rtw_dev_remove,
	.rtw_axi_drv.shutdown = rtw_dev_shutdown,
	.rtw_axi_drv.suspend = rtw_dev_suspend,
	.rtw_axi_drv.resume = rtw_dev_resume,
	.rtw_axi_drv.driver = {
		.name = "fullmac-8730e",
		.owner = THIS_MODULE,
		.of_match_table = rtw_axi_of_match
	},
};

int __init rtw_drv_entry(void)
{
	int ret = 0;

	rtw_inetaddr_notifier_register();

	ret = platform_driver_register(&axi_drvpriv.rtw_axi_drv);

	if (ret != 0) {
		rtw_inetaddr_notifier_unregister();
		goto exit;
	}

exit:
	pr_info("WHC module init ret=%d\n", ret);
	return ret;
}

void __exit rtw_drv_halt(void)
{
	pr_info("WHC module exit start\n");
	dev_dbg(global_idev.pwhc_dev, "%s", __func__);
	platform_driver_unregister(&axi_drvpriv.rtw_axi_drv);
	rtw_inetaddr_notifier_unregister();
	pr_info("WHC module exit success\n");
}

module_init(rtw_drv_entry);
module_exit(rtw_drv_halt);
#endif
