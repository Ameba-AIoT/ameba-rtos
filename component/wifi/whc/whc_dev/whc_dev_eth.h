/*
 *  WHC ETH over WHC transport - device side, transport-agnostic prototypes.
 *
 *  Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 *  This module is a confidential and proprietary property of RealTek and
 *  possession or use of this module requires written permission of RealTek.
 */

#ifndef __WHC_DEV_ETH_H__
#define __WHC_DEV_ETH_H__

#include "basic_types.h"
#include "whc_def.h"

/* implemented in whc_dev_eth.c (transport-agnostic upper layer) */
void whc_dev_eth_core_init(void);
void whc_dev_eth_ctrl_handler(u8 *buf);
void whc_dev_eth_xmit_raw(u8 *pdata, u32 rx_len);

/* implemented in the per-transport binding (e.g. whc_dev_eth_usb.c) */
void whc_dev_eth_send_to_host(u8 *buf, u32 len);
void whc_dev_eth_ctrl_resp(struct whc_eth_status_msg *msg);

#ifdef CONFIG_WHC_INTF_USB
void whc_dev_eth_usb_init(void);
int whc_dev_eth_usb_rxbuf_config(void);	/* arm EP3 OUT rx buffer (from set_config cb), 0 on success */
void whc_dev_eth_usb_recv_isr(u8 *buf, u16 len);	/* EP3 OUT received cb (ISR) */
void whc_dev_eth_usb_txdone_isr(void);		/* EP2 IN transmitted cb (ISR) */
#endif

#endif /* __WHC_DEV_ETH_H__ */
