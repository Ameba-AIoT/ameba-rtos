// SPDX-License-Identifier: GPL-2.0-only
/*
* Realtek wireless local area network IC driver.
*   This is an interface between cfg80211 and firmware in other core. The
*   commnunication between driver and firmware is IPC（Inter Process
*   Communication）bus.
*
* Copyright (C) 2023, Realtek Corporation. All rights reserved.
*/

#ifndef __RTW_LLHW_OPS_H__
#define __RTW_LLHW_OPS_H__

struct axi_drv_priv {
	struct platform_driver rtw_axi_drv;
	int drv_registered;
};

#define RTW_JOIN_TIMEOUT		20000
#define RTW_SCAN_TIMEOUT		12000
#define RTW_SCAN_ABORT_TIMEOUT	100
#define DEV_REQ_NETWORK_INFO_MAX_LEN	6

#define SIZE_RX_DESC 0
#define SIZE_TX_DESC 0

#endif /* __RTW_LLHW_OPS_H__ */
