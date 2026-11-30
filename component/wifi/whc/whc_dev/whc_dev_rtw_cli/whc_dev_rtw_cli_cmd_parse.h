// SPDX-License-Identifier: GPL-2.0-only
/*
* Realtek wireless local area network IC driver.
*   This is an interface between cfg80211 and firmware in other core. The
*   commnunication between driver and firmware is IPC（Inter Process
*   Communication）bus.
*
* Copyright (C) 2025, Realtek Corporation. All rights reserved.
*/

#ifndef __WHC_DEV_RTW_CLI_CMD_PARSE_H__
#define __WHC_DEV_RTW_CLI_CMD_PARSE_H__

#define BRIDGE_WPA_OPS_BUF_SIZE     1024

extern u8 *whc_rx_msg_free_addr;

void whc_dev_rtw_cli_get_phy_stats(u8 *ptr);
void whc_dev_rtw_cli_get_traffic_stats(u8 *ptr);

#endif //__WHC_DEV_RTW_CLI_CMD_PARSE_H__

