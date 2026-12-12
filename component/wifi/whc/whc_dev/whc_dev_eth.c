/*
 *  WHC ETH over WHC transport - device side, transport-agnostic upper layer.
 *
 *  Bridges the Ameba EMAC (component/ethernet/ethernet.c, lwIP-based) to the
 *  WHC transport: EMAC RX frames are intercepted and forwarded to the host,
 *  host TX frames are injected into the EMAC. The device's own lwIP never sees
 *  the bridged traffic (prehandler returns UNUPLOAD_TO_LWIP).
 *
 *  Copyright (c) 2024 Realtek Semiconductor Corp.
 *
 *  This module is a confidential and proprietary property of RealTek and
 *  possession or use of this module requires written permission of RealTek.
 */

#include "whc_dev.h"
#include "ethernet.h"		/* eth_init / eth_send_raw / eth_register_* / eth_get_* / prehandler_ret */

#define WHC_ETH_INIT_WAIT_MS	3000	/* max wait for eth_init to finish */

static rtos_sema_t whc_eth_ctrl_sema;
static volatile u8 whc_eth_init_req;	/* CTRL_INIT pending */
static u8 whc_eth_inited;		/* eth_init() already called once */
static volatile u8 whc_eth_running;	/* forwarding enabled (between INIT and STOP) */

/* ── EMAC RX interception → forward to host, keep it away from device lwIP ── */
static enum prehandler_ret whc_dev_eth_rx_prehandler(struct pbuf **p, u8 *buf, u32 len)
{
	(void)p;
	/* buf is the frame start. len is the descriptor length: it excludes the 2 bytes the MAC puts
	 * ahead of the frame but includes the 4-byte FCS, which the MAC can not strip on RX (measured
	 * on board: a 128B IPv4 packet arrives as 146B). Forward the frame without the FCS. */
	if (whc_eth_running && len >= ETH_HEADER_LEN + ETH_CRC_LEN) {
		whc_dev_eth_send_to_host(buf, len - ETH_CRC_LEN);
	}
	return UNUPLOAD_TO_LWIP;	/* frame consumed by WHC, not uploaded to device lwIP */
}

/* ── EMAC link change → notify host ──
 * The driver gives eth_link_sema from the ISR on every link change; the state is read here. */
static void whc_dev_eth_link_task(void *ctx)
{
	struct whc_eth_status_msg msg = {0};
	int up, last = -1;

	(void)ctx;
	while (1) {
		if (rtos_sema_take(eth_link_sema, RTOS_MAX_TIMEOUT) != RTK_SUCCESS) {
			continue;
		}
		up = eth_get_link();
		if (up == last) {
			continue;
		}
		last = up;
		if (!whc_eth_running) {
			continue;
		}
		msg.event = WHC_ETH_EVT_STATUS;
		msg.type = WHC_ETH_STATUS_LINK_CHG;
		msg.link_up = up;
		whc_dev_eth_ctrl_resp(&msg);	/* ctrl_resp heap-copies, stack msg is safe */
	}
}

/*
 * Control task: eth_init() is asynchronous (MAC is populated inside its worker
 * task), so INIT_DONE must be replied from task context after init has settled,
 * never inline in the transport rx callback.
 */
static void whc_dev_eth_ctrl_task(void *ctx)
{
	struct whc_eth_status_msg resp;
	u32 waited;

	(void)ctx;
	while (1) {
		if (rtos_sema_take(whc_eth_ctrl_sema, RTOS_MAX_TIMEOUT) != RTK_SUCCESS || !whc_eth_init_req) {
			continue;
		}
		whc_eth_init_req = 0;

		if (!whc_eth_inited) {
			/* link sema and rx patch must be set before eth_init so no RX/link event is missed */
			/* Without the sema the link task is never started (it would take a NULL sema) and the ISR skips
			 * the give, so later link changes are not reported; INIT_DONE still carries the initial state. */
			if (rtos_sema_create_binary(&eth_link_sema) != RTK_SUCCESS) {
				RTK_LOGS(NOTAG, RTK_LOG_ERROR, "whc eth link sema fail!\n");
			} else if (rtos_task_create(NULL, (const char *const)"whc_eth_link", whc_dev_eth_link_task, NULL, 1024, 3) != RTK_SUCCESS) {
				RTK_LOGS(NOTAG, RTK_LOG_ERROR, "whc eth link task fail!\n");
			}
			eth_register_rx_patch(whc_dev_eth_rx_prehandler);
			eth_init();

			/* wait until eth_init has populated MAC and brought up the MAC */
			waited = 0;
			while (!eth_get_init_status() && waited < WHC_ETH_INIT_WAIT_MS) {
				rtos_time_delay_ms(10);
				waited += 10;
			}
			/* No eth_deinit and eth_init() is not re-entrant, so it is attempted only once. If it failed, later
			 * CTRL_INIT requests still re-check eth_get_init_status() below (so a merely slow init recovers),
			 * but a real failure needs a reboot. */
			whc_eth_inited = 1;
		}
		if (!eth_get_init_status()) {
			/* EMAC not up: no INIT_DONE, the host keeps the netdev without carrier */
			RTK_LOGS(NOTAG, RTK_LOG_ERROR, "whc eth init fail!\n");
			continue;
		}
		whc_eth_running = 1;

		memset(&resp, 0, sizeof(resp));
		resp.event = WHC_ETH_EVT_STATUS;
		resp.type = WHC_ETH_STATUS_INIT_DONE;
		resp.link_up = (u8)eth_get_link();
		eth_get_mac(resp.mac);
		whc_dev_eth_ctrl_resp(&resp);
	}
}

/* ── host→dev control command (runs in the transport rx callback context) ── */
void whc_dev_eth_ctrl_handler(u8 *buf)
{
	struct whc_eth_ctrl_msg *ctrl = (struct whc_eth_ctrl_msg *)buf;

	switch (ctrl->cmd) {
	case WHC_ETH_CTRL_INIT:
		/* defer the (possibly blocking) init + reply to the ctrl task */
		whc_eth_init_req = 1;
		rtos_sema_give(whc_eth_ctrl_sema);
		break;
	case WHC_ETH_CTRL_STOP:
		/* no eth_deinit available: stop forwarding; host takes carrier down */
		whc_eth_running = 0;
		break;
	default:
		break;
	}
}

/* ── host→dev data frame (ETH_XMIT) → inject into EMAC (raw, no lwIP) ── */
void whc_dev_eth_xmit_raw(u8 *pdata, u32 rx_len)
{
	struct whc_eth_msg_info *hdr = (struct whc_eth_msg_info *)pdata;
	u32 off;

	/* The header comes from the host: bound it by the bytes actually received before trusting it.
	 * pad_len is only 4-byte alignment slack, so it is 0~3: checking it first keeps off from wrapping,
	 * and off <= rx_len keeps rx_len - off from wrapping. A malformed frame is dropped silently, it may
	 * repeat. A frame shorter than the ethernet header is useless on the wire, so it is dropped too. */
	if (!whc_eth_running || rx_len < sizeof(*hdr) || hdr->pad_len > 3) {
		return;
	}
	off = sizeof(*hdr) + hdr->pad_len;
	if (off > rx_len || hdr->data_len < ETH_HEADER_LEN || hdr->data_len > rx_len - off) {
		return;
	}
	eth_send_raw(pdata + off, hdr->data_len);
}

/* ── one-time core init: create the ctrl sema + task (called from transport init) ── */
void whc_dev_eth_core_init(void)
{
	rtos_sema_create(&whc_eth_ctrl_sema, 0, 0xFFFFFFFF);
	if (rtos_task_create(NULL, (const char *const)"whc_eth_ctrl_task",
						 (rtos_task_function_t)whc_dev_eth_ctrl_task, NULL, 1024, 1) != RTK_SUCCESS) {
		RTK_LOGS(NOTAG, RTK_LOG_ERROR, "create whc_eth_ctrl_task fail!\n");
	}
}
