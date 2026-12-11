/*
 *  WHC ETH over USB - device side transport binding.
 *
 *  USB gives ETH its own dedicated endpoints: EP3 BULK OUT (host->dev) and EP2
 *  BULK IN (dev->host). Traffic is demuxed by endpoint address in whc_usb_dev.c,
 *  so this binding never touches the WiFi irq_task / TXAGG path.
 *
 *  DMA/cache: usbd_whc does DCache_Clean (before EP2 IN DMA) and DCache_Invalidate
 *  (after EP3 OUT DMA) on the buffers we hand it, at CACHE_LINE_SIZE granularity.
 *  The TX/RX buffers must therefore be cache-line aligned, otherwise the boundary
 *  cache lines shared with neighbouring allocations get corrupted (garbled frames).
 *  We use aligned static buffers + single-in-flight serialization (rtos_mem_zmalloc
 *  only guarantees 8-byte alignment, so it must not be used for these DMA buffers).
 *
 *  Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 *  This module is a confidential and proprietary property of RealTek and
 *  possession or use of this module requires written permission of RealTek.
 */

#include "whc_dev.h"
#include "usbd_whc.h"		/* usbd_whc_transmit_data / usbd_whc_receive_data / USBD_WHC_ETH_EP* */
#include "whc_usb_dev.h"	/* USB_BUFSZ */

/*
 * dev->host TX on EP2 IN: a single cache-line-aligned static buffer, one transfer
 * in flight at a time. eth_tx_done_sema (init 1) doubles as the "buffer idle" gate
 * and the mutual-exclusion token: a sender takes it before filling the buffer, the
 * EP2 IN tx-done gives it back after the DMA has drained the buffer.
 *
 * Known limitation: if a USB reset or re-enumeration hits while a transfer is in flight, the class
 * (usbd_whc_clear_eth_config) only resets the endpoint state and deinits it, and never calls transmitted,
 * so the token is lost. The waits below then time out (data frames are dropped, INIT_DONE is not sent)
 * and eth0 stays without carrier until the device reboots. A timeout can not tell a lost token from a
 * slow transfer, so forcing the token back here could corrupt a frame still being DMA-read. The WiFi
 * path (usb_tx_sema) has the same gap. A real fix belongs in the class: complete the in-flight IN
 * transfer with an error from clear_config so every user gets its token back.
 */
static rtos_sema_t	eth_tx_done_sema;
static u8		eth_tx_buf[USB_BUFSZ] __attribute__((aligned(CACHE_LINE_SIZE)));

/*
 * Bounded waits for the tx buffer, so an EP2 IN that stops completing can not block a sender forever.
 * Data frames are sent from the ETH_RX thread: blocking it stops RX descriptor recycling and all EMAC RX,
 * so wait briefly and drop (upper layers retransmit). Control replies (INIT_DONE / LINK_CHG) are sent
 * once from the ctrl/link tasks and must not be lost to a busy buffer, so they get a longer wait.
 */
#define WHC_ETH_TX_DATA_WAIT_MS	20
#define WHC_ETH_TX_CTRL_WAIT_MS	1000
/* data-frame drops are counted and logged on the first and every 256th, not per frame,
 * since a stuck EP2 IN would otherwise flood the loguart from the ETH_RX thread */
#define WHC_ETH_TX_DROP_LOG_MASK	0xFFU
static u32		eth_tx_drop_cnt;

/*
 * host->dev RX on EP3 OUT: a single cache-line-aligned static buffer. The received
 * callback (ISR context) only records the length and wakes the rx task; the task
 * runs eth_send_raw / ctrl handler and re-arms the endpoint. EP3 is NOT auto
 * re-armed by the whc class, so re-arming here is mandatory.
 */
static rtos_sema_t	eth_rx_sema;
static u8		eth_rx_buf[USB_BUFSZ] __attribute__((aligned(CACHE_LINE_SIZE)));
static volatile u16	eth_rx_len;

/* EP2 IN transmitted cb (from whc_usb_dev_tx_done_cb, ISR): release the tx buffer.
 * Only a sema give here (like the WiFi tx-done path) - no malloc/free in ISR. */
void whc_dev_eth_usb_txdone_isr(void)
{
	rtos_sema_give(eth_tx_done_sema);
}

/*
 * Start the EP2 IN transfer of the first len bytes of eth_tx_buf, which the caller has already filled.
 * The caller must hold eth_tx_done_sema: it is given back here on submit failure, and by the EP2 IN
 * tx-done ISR once DMA has drained the buffer.
 */
static void whc_dev_eth_usb_tx_submit(u32 len)
{
	if (usbd_whc_transmit_data(USBD_WHC_ETH_EP_BULK_IN, eth_tx_buf, len, NULL) != 0) {
		rtos_sema_give(eth_tx_done_sema);	/* submit failed, release buffer */
	}
}

/*
 * dev->host data frame (WHC_ETH_EVT_RECV): header at offset 0 (SIZE_RX_DESC == 0 on
 * the host). Build into the aligned static tx buffer only after acquiring the idle
 * token, so the previous EP2 IN DMA has finished reading it.
 */
void whc_dev_eth_send_to_host(u8 *buf, u32 len)
{
	u32 pad = (4 - (len % 4)) % 4;
	u32 total = sizeof(struct whc_eth_msg_info) + pad + len;
	struct whc_eth_msg_info *hdr;

	if (total > sizeof(eth_tx_buf)) {
		return;	/* oversized frame, drop */
	}
	/* A timeout means the previous frame is still in flight on EP2 IN: writing eth_tx_buf now would
	 * corrupt that transfer, so drop this frame. The token was not taken, so do not give it. */
	if (rtos_sema_take(eth_tx_done_sema, WHC_ETH_TX_DATA_WAIT_MS) != RTK_SUCCESS) {
		if ((eth_tx_drop_cnt++ & WHC_ETH_TX_DROP_LOG_MASK) == 0) {
			RTK_LOGS(NOTAG, RTK_LOG_WARN, "whc eth tx drop %u\n", eth_tx_drop_cnt);
		}
		return;
	}
	hdr = (struct whc_eth_msg_info *)eth_tx_buf;
	hdr->event = WHC_ETH_EVT_RECV;
	hdr->data_len = len;
	hdr->pad_len = pad;
	memcpy(eth_tx_buf + sizeof(*hdr) + pad, buf, len);
	whc_dev_eth_usb_tx_submit(total);
}

/* dev->host control/status reply: same aligned static tx buffer + idle token */
void whc_dev_eth_ctrl_resp(struct whc_eth_status_msg *msg)
{
	u32 len = sizeof(*msg);

	if (rtos_sema_take(eth_tx_done_sema, WHC_ETH_TX_CTRL_WAIT_MS) != RTK_SUCCESS) {
		RTK_LOGS(NOTAG, RTK_LOG_ERROR, "whc eth ctrl resp drop!\n");	/* EP2 IN stuck; the token was not taken */
		return;
	}
	memcpy(eth_tx_buf, msg, len);	/* event already at offset 0 */
	whc_dev_eth_usb_tx_submit(len);
}

/* EP3 OUT received cb (ISR): record len + wake rx task; buffer re-armed by the task */
void whc_dev_eth_usb_recv_isr(u8 *buf, u16 len)
{
	(void)buf;	/* always our static eth_rx_buf */
	eth_rx_len = len;
	rtos_sema_give(eth_rx_sema);
}

/* arm the EP3 OUT rx buffer; called from the set_config cb and after each rx is consumed.
 * Returns 0 on success; on failure EP3 OUT stays unarmed and no host->dev frame is received. */
int whc_dev_eth_usb_rxbuf_config(void)
{
	int ret = usbd_whc_receive_data(USBD_WHC_ETH_EP_BULK_OUT, eth_rx_buf, USB_BUFSZ, NULL);

	if (ret != 0) {
		RTK_LOGS(NOTAG, RTK_LOG_ERROR, "whc eth arm EP3 fail %d\n", ret);
	}
	return ret;
}

static void whc_dev_eth_usb_rx_task(void *ctx)
{
	u32 event;

	(void)ctx;
	while (1) {
		/* nothing was received on failure: do not parse eth_rx_buf or re-arm EP3 OUT */
		if (rtos_sema_take(eth_rx_sema, RTOS_MAX_TIMEOUT) != RTK_SUCCESS) {
			continue;
		}
		if (eth_rx_len >= sizeof(u32)) {
			event = *(u32 *)eth_rx_buf;
			if (event == WHC_ETH_EVT_XMIT) {
				/* eth_send_raw runs here, not in ISR; rx_len bounds the host-supplied header */
				whc_dev_eth_xmit_raw(eth_rx_buf, eth_rx_len);
			} else if (event == WHC_ETH_EVT_CTRL && eth_rx_len >= sizeof(struct whc_eth_ctrl_msg)) {
				whc_dev_eth_ctrl_handler(eth_rx_buf);
			}
		}
		/* Re-arm EP3 OUT for the next host->dev frame. A failure is logged inside and not retried: the
		 * receive path only fails with -RTK_ERR_IO (not configured: USB reset or disconnect, the next
		 * set_config arms it again) or with errors that are fixed by construction (-RTK_ERR_BADARG for an
		 * unopened endpoint or bad length, -RTK_ERR_NOMEM for a misaligned buffer). None is transient, so
		 * retrying would only spin; there is no "endpoint busy" return to wait out. */
		(void)whc_dev_eth_usb_rxbuf_config();
	}
}

void whc_dev_eth_usb_init(void)
{
	whc_dev_eth_core_init();	/* create the ctrl task/sema before frames can arrive */

	rtos_sema_create(&eth_tx_done_sema, 1, 1);	/* start idle (tx buffer free) */
	rtos_sema_create(&eth_rx_sema, 0, 0xFFFFFFFF);

	if (rtos_task_create(NULL, (const char *const)"whc_eth_usb_rx",
						 (rtos_task_function_t)whc_dev_eth_usb_rx_task, NULL, 1024, 1) != RTK_SUCCESS) {
		RTK_LOGS(NOTAG, RTK_LOG_ERROR, "create whc_eth_usb_rx_task fail!\n");
	}
}
