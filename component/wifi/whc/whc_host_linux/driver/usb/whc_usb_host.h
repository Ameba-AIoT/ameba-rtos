// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek wireless local area network IC driver.
 *
 * Copyright(c) 2024 Realtek Corporation. All rights reserved.
 */
#ifndef __WHC_USB_HOST_H__
#define __WHC_USB_HOST_H__

#define SIZE_RX_DESC			0
#define SIZE_TX_DESC			0

#define BUF_ALIGN_SZ			0

#ifdef CONFIG_AMEBADPLUS
#define WIFI_OUT_EP_NUM_TOTAL	2
#else
#define WIFI_OUT_EP_NUM_TOTAL	3
#endif
#ifdef CONFIG_WHCH
#define RTW_USB_MAX_SKB_SIZE				1800
#else
#define RTW_USB_MAX_SKB_SIZE				1600
#endif

#ifdef WHCH_TXAGG
#define WHC_USB_TX_MAX_BUF_SIZE				WHCH_TXAGG_BUFSZ
#else
#define WHC_USB_TX_MAX_BUF_SIZE				RTW_USB_MAX_SKB_SIZE
#endif

#ifdef WHCH_RXAGG
#define WHC_USB_RX_MAX_BUF_SIZE				WHCH_RXAGG_BUFSZ
#else
#define WHC_USB_RX_MAX_BUF_SIZE				RTW_USB_MAX_SKB_SIZE
#endif

#define CONFIG_INIC_USB_ASYNC_SEND

#ifdef CONFIG_WHC_ETH
/* ETH is a second vendor interface: class 0xFF / subclass 0x00 / protocol 0x02
 * (WiFi interface uses protocol 0x01). Match this triple, then claim it. */
#define RTW_WHC_ITF_CLASS						0xFFU
#define RTW_WHC_ITF_SUBCLASS						0x00U
#define RTW_WHC_ETH_ITF_PROTOCOL					0x02U
#define RTW_WHC_ETH_RXQ_NUM						0x04U
#endif

struct whc_usb {
	struct mutex	lock; /* mutex to protect send host event_priv message */

	struct usb_device *usb_dev;
	struct usb_interface *wifi_usbintf;	/* WiFi interface, the one whose PM usage count TX holds */

	struct device *dev;
	s32 bSurpriseRemoved;

	struct semaphore dev_rdy_sema;

	u8 dev_state;

	bool rx_pending;

	unsigned int rx_pipe;
	unsigned int tx_pipe[WIFI_OUT_EP_NUM_TOTAL];
	unsigned int tx_mps;
	u8	out_pipe_idx;

	struct list_head rx_freeq;
	struct list_head tx_freeq;
	struct rtw_usbreq *rxreqs;
	struct rtw_usbreq *txreqs;
	struct sk_buff_head rxnode_list;

#ifdef CONFIG_WHC_ETH
	/* dedicated ETH endpoints (EP2 IN / EP3 OUT) on a second USB interface */
	unsigned int eth_rx_pipe;
	unsigned int eth_tx_pipe;
	struct list_head eth_rx_freeq;
	struct rtw_usbreq *eth_rxreqs;
#endif

	spinlock_t usb_qlock;
	spinlock_t usb_rxskb_lock;
	wait_queue_head_t txreq_wq;

	atomic_t tx_inflight;
	u8 txreq_available;
	u8 usb_disconnecting;
	u8 usb_deregistering;
};

struct rtw_usbreq {
	struct list_head list;
	struct urb *urb;
	void  *skb;
	u8	is_buf;
#ifdef WHCH_TXAGG
	u8	is_txagg;
#endif
};

extern struct whc_usb whc_usb_host_priv;
extern struct hci_ops_t whc_usb_host_intf_ops;

#ifdef CONFIG_WHC_ETH
/* whc_usb_host_eth.c; drv is the usb_driver the WiFi interface registered, used to claim/release the ETH interface */
void whc_usb_host_eth_probe(struct whc_usb *priv, struct usb_device *usb, struct usb_driver *drv);
void whc_usb_host_eth_disconnect(struct whc_usb *priv);
#endif
void whc_usb_host_rx_kill(struct list_head *q);
int whc_usb_host_rx_submit(struct whc_usb *priv, struct list_head *q, unsigned int pipe, gfp_t gfp);

void whc_usb_host_rx_complete(struct urb *urb);
void whc_usb_host_enqueue(struct list_head *q, struct rtw_usbreq *req, int *counter);
struct rtw_usbreq *whc_usb_host_dequeue(struct list_head *q, int *counter);
void whc_usb_host_recv_data_process(void *intf_priv);
int whc_usb_host_send_event_check(u32 event_id);
int whc_usb_xfer_download(struct whc_usb *priv);

#endif /* __INIC_USB_H__ */
