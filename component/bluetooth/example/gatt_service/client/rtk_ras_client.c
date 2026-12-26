/*
 *******************************************************************************
 * Copyright(c) 2025, Realtek Semiconductor Corporation. All rights reserved.
 *******************************************************************************
 */

#include <stdio.h>
#include <string.h>
#include <osif.h>

#include <bt_api_config.h>
#include <rtk_bt_common.h>
#include <rtk_bt_le_gap.h>
#include <rtk_bt_att_defs.h>
#include <rtk_bt_gattc.h>
#include <rtk_bt_gatts.h>
#include <rtk_client_config.h>
#include <rtk_ras.h>
#include <rtk_ras_client.h>
#include <bt_utils.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT && (!defined(RTK_BLE_MGR_LIB) || !RTK_BLE_MGR_LIB)

/* Connections that can use the client at the same time. */
#ifndef RAS_CLIENT_MAX_CONN
#define RAS_CLIENT_MAX_CONN                 1
#endif

#define RAS_CLIENT_WORKER_STACK             4096    /*!< Stack of the worker task that runs the timeouts and the delivery, in bytes. */
#define RAS_CLIENT_WORKER_PRIO              5       /*!< Priority of the worker task. */

static ras_ctx_t ras_ctx[RAS_CLIENT_MAX_CONN];                                  /*!< One state per connection that can use the client. */
static ras_client_peer_steps_cb_t ras_cb = NULL;                                /*!< Application callback of a finished procedure. */
static ras_client_ready_cb_t ras_ready_cb = NULL;                               /*!< Application callback of the setup result. */
static void *ras_mutex = NULL;                                                  /*!< Guards ras_ctx and the timers between the two tasks. */
static void *ras_worker_sem = NULL;                                             /*!< Wakes the worker task when a timer fires. */
static void *ras_worker_exit_sem = NULL;                                        /*!< Given by the worker just before it deletes itself. */
static void *ras_worker_task = NULL;                                            /*!< Runs the timeouts and the delivery out of the timer callback. */
static volatile bool ras_worker_stop = false;                                   /*!< Tells the worker to leave its loop and delete itself. */
static bool ras_inited = false;                                                 /*!< ras_client_add() has run. */

/* Characteristic UUIDs in the order of ras_ch_idx_t, used by the discovery and by rtk_bt_gattc_find. */
static const uint16_t ras_ch_uuid[RAS_CH_NUM] = {
	RAS_UUID_CHAR_FEATURES,
	RAS_UUID_CHAR_REALTIME_RD,
	RAS_UUID_CHAR_ONDEMAND_RD,
	RAS_UUID_CHAR_CONTROL_POINT,
	RAS_UUID_CHAR_RD_READY,
	RAS_UUID_CHAR_RD_OVERWRITTEN,
};

/* Characteristics that get a CCC, in the order ras_subscribe_next() walks them (RAS_CLIENT_DESIGN_zh.md section 4). Real-time
 * and On-demand exclude each other (RAS 2.7), Ready and Overwritten only exist in On-demand mode (RAS 2.7.1).
 * Both data characteristics carry a CCC and it has to be enabled, otherwise the server sends nothing: the On-demand one is
 * enabled by ras_subscribe_next() during the setup, the Real-time one per procedure by ras_rt_enable(). */
static const uint8_t ras_sub_ondemand[] = {RAS_CH_OVERWRITTEN, RAS_CH_READY, RAS_CH_ONDEMAND, RAS_CH_CP};
static const uint8_t ras_sub_realtime[] = {RAS_CH_REALTIME, RAS_CH_CP};
static bool ras_want_realtime = false;        /*!< Set by ras_client_set_realtime(), applied on the next attach. */
static rtk_bt_le_cs_role_t ras_want_role = RTK_BT_LE_CS_ROLE_INITIATOR;   /*!< Set by ras_client_set_cs_role(), applied
                                                                          *   on the next attach. Sizes a mode 0 peer step. */

static ras_ctx_t *ras_ctx_find(uint16_t conn_handle)
{
	uint8_t i = 0;

	for (i = 0; i < RAS_CLIENT_MAX_CONN; i++) {
		if (ras_ctx[i].used && ras_ctx[i].conn_handle == conn_handle) {
			return &ras_ctx[i];
		}
	}
	return NULL;
}

/* ==================== Watchdog (RAP 4.4.3.1, 4.5.4.1) ==================== */

/* Runs in the timer service task, nothing may block here. Only flag the context and wake the worker task. */
static void ras_timer_cb(void *timer)
{
	uint8_t i = 0;

	for (i = 0; i < RAS_CLIENT_MAX_CONN; i++) {
		if (ras_ctx[i].timer != NULL && ras_ctx[i].timer == timer) {
			ras_ctx[i].expired = true;
			osif_sem_give(ras_worker_sem);
		}
	}
}

static void ras_wait_arm(ras_ctx_t *ctx, ras_wait_t kind, uint32_t ms)
{
	osif_timer_stop(&ctx->timer);
	ctx->expired = false;
	ctx->wait = kind;
	osif_timer_restart(&ctx->timer, ms);
}

/* Arm the wait for Ranging Data. RAP 4.4.1.1 and 4.4.3.1 give 5 s counted from the start of the CS procedure, and the
 * wait only begins here, once the local steps are complete, so only the remainder of those 5 s may be armed. Without the
 * correction the deadline would drift by the length of the procedure. */
static void ras_wait_arm_ready(ras_ctx_t *ctx)
{
	uint32_t left = RAS_CLIENT_READY_TIMEOUT_MS;

	if (ctx->proc_start_ms != 0) {
		uint32_t elapsed = osif_sys_time_get() - ctx->proc_start_ms;

		left = (elapsed < RAS_CLIENT_READY_TIMEOUT_MS) ? (RAS_CLIENT_READY_TIMEOUT_MS - elapsed) : 1;
	}
	ras_wait_arm(ctx, RAS_WAIT_READY, left);
}

static void ras_wait_disarm(ras_ctx_t *ctx)
{
	osif_timer_stop(&ctx->timer);
	ctx->expired = false;
	ctx->wait = RAS_WAIT_NONE;
}

/* ==================== Buffers and transfer state ==================== */

static void ras_xfer_reset(ras_ctx_t *ctx)
{
	ctx->xfer = RAS_XFER_IDLE;
	ctx->xfer_counter = RAS_NO_COUNTER;
	ctx->rd_len = 0;
	ctx->next_k = 0;
	ctx->max_k = 0;
	ctx->last_k = 0;
	ctx->seg_size = 0;
	ctx->seg_map[0] = 0;
	ctx->seg_map[1] = 0;
	ctx->lost_tries = 0;
	ctx->rx_error = false;
	ctx->rx_last = false;
	ctx->rt_done = false;
}

static void ras_local_reset(ras_ctx_t *ctx)
{
	ctx->local_state = RAS_LOCAL_NONE;
	ctx->local_len = 0;
	ctx->proc_start_ms = 0;         /* No procedure in progress, a later one takes a new start time. */
}

static void ras_report_error(ras_ctx_t *ctx, uint16_t counter, int err)
{
	if (ras_cb) {
		ras_cb(ctx->conn_handle, counter, err, NULL, 0, NULL, 0, 0);
	}
}

/* ==================== Pairing with the local steps (RAS_CLIENT_DESIGN_zh.md section 8) ==================== */

/**
 * @brief     Count the set bits among the lower 4 bits of @p v.
 *
 * Used on the Antenna Paths Mask of the Ranging Header (RAS Table 3.7), which has one bit per antenna path in bits 0 to 3
 * (bit 0 = Antenna_Path_1 ... bit 3 = Antenna_Path_4) and RFU above, so the number of set bits is the number of antenna
 * paths the peer reported. ras_pair() compares it with the local num_antenna_paths: the steps of the two sides can only be
 * matched one to one when both used the same number of paths (RAS_CLIENT_DESIGN_zh.md decision C7).
 *
 * @param[in] v Byte holding the antenna paths mask, bits 4 to 7 are ignored.
 * @return    Number of antenna paths, 0 to 4.
 */
static uint8_t ras_popcount4(uint8_t v)
{
	uint8_t n = 0;

	v &= 0x0F;              /* Bits 4 to 7 are RFU in the mask (RAS Table 3.7). */
	while (v) {
		n += v & 1;         /* Add the lowest bit while the value is not zero yet. */
		v >>= 1;
	}
	return n;
}

/* Walk the Ranging Data Body and the local HCI step stream together and write the peer steps in HCI format into out.
 * Steps aborted on either side are dropped from both streams, the local stream is compacted in place.
 * Returns false when the two sides cannot be matched one to one. */
static bool ras_pair(ras_ctx_t *ctx, uint8_t *out, uint16_t out_size, uint16_t *out_len)
{
	const uint8_t *range_data = ctx->rd_buf;
	uint16_t range_data_len = ctx->rd_len;
	uint16_t rd_pos = 0;        /* read position in the peer body */
	uint16_t lr = 0;            /* local read position */
	uint16_t lw = 0;            /* local write position */
	uint16_t output = 0;
	uint8_t *local_data = ctx->local_buf;
	uint8_t peer_mode0_len = (ctx->cs_role == RTK_BT_LE_CS_ROLE_INITIATOR) ? RAS_MODE_0_REFLECTOR_LEN : RAS_MODE_0_INITIATOR_LEN;

	if (range_data_len < RAS_RANGING_HEADER_LEN) {
		BT_LOGE("[APP] RAS client peer body %u octets, no Ranging Header\r\n", range_data_len);
		return false;
	}
	/* Ranging Header: counter(12 bit) | config_id(4 bit), selected tx power(8 bit), antenna paths mask(8 bit). */
	if (ras_popcount4(range_data[3]) != ctx->n_ap) {
		BT_LOGE("[APP] RAS client antenna paths differ, peer mask 0x%02x local %u\r\n", range_data[3], ctx->n_ap);
		return false;
	}
	rd_pos = RAS_RANGING_HEADER_LEN;

	while (range_data_len - rd_pos >= RAS_SUBEVENT_HEADER_LEN) {
		uint8_t steps_num = range_data[rd_pos + 7];  /* Number Of Steps Reported */
		uint8_t i = 0;

		rd_pos += RAS_SUBEVENT_HEADER_LEN;
		for (i = 0; i < steps_num; i++) {
			uint8_t peer_mode = 0;
			uint8_t local_mode = 0;
			uint8_t local_channel = 0;
			uint8_t local_len = 0;
			uint8_t peer_len = 0;
			bool aborted = false;

			if (rd_pos >= range_data_len) {
				BT_LOGE("[APP] RAS client peer body ends inside subevent, pos %u of %u\r\n", rd_pos, range_data_len);
				return false;
			}
			if (ctx->local_len - lr < RAS_STEP_HDR_LEN) {
				BT_LOGE("[APP] RAS client local stream ends inside step, pos %u of %u\r\n", lr, ctx->local_len);
				return false;
			}
			peer_mode = range_data[rd_pos++];
			local_mode = local_data[lr];
			local_channel = local_data[lr + 1];
			local_len = local_data[lr + 2];       /* Step_Data_Length */
			if ((peer_mode & 0x03) != (local_mode & 0x03)) {
				BT_LOGE("[APP] RAS client step mode differs, peer %u local %u\r\n", peer_mode, local_mode);
				return false;
			}
			if (ctx->local_len - lr - RAS_STEP_HDR_LEN < local_len) {
				BT_LOGE("[APP] RAS client local step %u octets, only %u left\r\n", local_len,
						ctx->local_len - lr - RAS_STEP_HDR_LEN);
				return false;
			}
			aborted = (peer_mode & RAS_STEP_MODE_ABORTED) != 0;
			if (aborted) {
				/* Step_Mode bit 7 set: the peer step was aborted and carries no Step_Data (RAS Table 3.8). Drop the
				 * local step as well, it stays out of the compacted stream because lw does not move. */
				lr += RAS_STEP_HDR_LEN + local_len;
				continue;
			}
			if (local_len == 0) {
				/* The local step has no Step_Data, so it was aborted, but the peer did not mark its own as aborted.
				 * How many octets its Step_Data takes is unknown, the two streams cannot be walked together. */
				BT_LOGE("[APP] RAS client local step %u aborted, peer step not\r\n", i);
				return false;
			}

			/* Mode 0 is the only step whose data length is not the same on both sides (RAS_CLIENT_DESIGN_zh.md 8.1): the
			 * Step_Data of a mode 0 step depends on the role that sent it, 3 octets from the reflector and 5 from the
			 * initiator, so the length of the peer step follows from the local role rather than from local_len. For every
			 * other mode the two sides carry the same Step_Data and local_len can be used directly. */
			peer_len = (local_mode == 0) ? peer_mode0_len : local_len;
			if (range_data_len - rd_pos < peer_len) {
				BT_LOGE("[APP] RAS client peer step needs %u octets, %u left\r\n", peer_len, range_data_len - rd_pos);
				return false;
			}
			if (out_size - output < (uint16_t)(RAS_STEP_HDR_LEN + peer_len)) {
				BT_LOGE("[APP] RAS client peer stream needs %u octets, %u left\r\n",
						RAS_STEP_HDR_LEN + peer_len, out_size - output);
				return false;
			}
			out[output++] = local_mode;
			out[output++] = local_channel;
			out[output++] = peer_len;
			memcpy(&out[output], &range_data[rd_pos], peer_len);
			output += peer_len;
			rd_pos += peer_len;
			memmove(&local_data[lw], &local_data[lr], RAS_STEP_HDR_LEN + local_len);
			lw += RAS_STEP_HDR_LEN + local_len;
			lr += RAS_STEP_HDR_LEN + local_len;
		}
	}

	if (lr != ctx->local_len || rd_pos != range_data_len) {
		BT_LOGE("[APP] RAS client pairing not drained, local %u/%u peer %u/%u\r\n", lr, ctx->local_len, rd_pos, range_data_len);
		return false;
	}
	ctx->local_len = lw;
	*out_len = output;
	return true;
}

static void ras_xfer_fail(ras_ctx_t *ctx, int err);

/* A complete Ranging Data Body is in rd_buf. Pair it and hand both streams to the application. */
static void ras_deliver(ras_ctx_t *ctx)
{
	uint16_t counter = ctx->xfer_counter;
	uint8_t *peer = NULL;
	uint16_t peer_len = 0;
	bool ok = false;

	peer = (uint8_t *)osif_mem_alloc(RAM_TYPE_DATA_ON, RAS_CLIENT_LOCAL_BUF_SIZE);
	if (!peer) {
		/* Without the peer buffer nothing can be paired. Leaving through the normal failure path is required here: a
		 * plain return would keep xfer in the middle of a transfer that never ends, and the lockout that follows
		 * (Ready ignored while busy, local steps dropped as unpaired) cannot recover on its own. */
		BT_LOGE("[APP] RAS client procedure %u, no memory for the peer stream\r\n", counter);
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_NO_MEM);
		return;
	}
	ok = ras_pair(ctx, peer, RAS_CLIENT_LOCAL_BUF_SIZE, &peer_len);
	if (ok) {
		if (ras_cb) {
			ras_cb(ctx->conn_handle, counter, 0, ctx->local_buf, ctx->local_len, peer, peer_len, ctx->n_ap);
		} else {
			/* Paired, but nobody to hand it to. Not an error of the pairing, do not report it as one. */
			BT_LOGE("[APP] RAS client procedure %u paired, no callback registered\r\n", counter);
		}
	} else {
		ras_report_error(ctx, counter, RAS_CLIENT_ERR_PAIR);
	}
	if (peer) {
		osif_mem_free(peer);
	}
	ras_xfer_reset(ctx);
	ras_local_reset(ctx);
}

/* ==================== Control Point and Ranging Data (sections 5 to 7) ==================== */

/* Control Point only has Write Without Response, so the server answers on the Control Point indication. */
static uint16_t ras_cp_send(ras_ctx_t *ctx, uint8_t *cmd, uint16_t len)
{
	rtk_bt_gattc_write_param_t wr = {0};

	wr.profile_id = RAS_CLIENT_PROFILE_ID;
	wr.conn_handle = ctx->conn_handle;
	wr.type = RTK_BT_GATT_CHAR_WRITE_NO_RSP;
	wr.handle = ctx->ch[RAS_CH_CP].value_handle;
	wr.length = len;
	wr.data = cmd;
	return rtk_bt_gattc_write(&wr);
}

static uint16_t ras_cp_write(ras_ctx_t *ctx, uint8_t opcode, uint16_t counter, uint16_t len)
{
	uint8_t cmd[RAS_CP_GET_LEN] = {opcode, (uint8_t)counter, (uint8_t)(counter >> 8)};

	return ras_cp_send(ctx, cmd, len);
}

static uint16_t ras_cp_lost(ras_ctx_t *ctx, uint16_t counter, uint8_t first, uint8_t last)
{
	uint8_t cmd[RAS_CP_LOST_LEN] = {RAS_CP_OP_RETRIEVE_LOST_SEGMENTS, (uint8_t)counter, (uint8_t)(counter >> 8), first, last};

	return ras_cp_send(ctx, cmd, sizeof(cmd));
}

/* Give up the transfer in progress and tell the application. The server drops the data itself after its own timeout. */
static void ras_xfer_fail(ras_ctx_t *ctx, int err)
{
	uint16_t counter = ctx->xfer_counter;

	ras_wait_disarm(ctx);
	ras_xfer_reset(ctx);
	if (ctx->local_state != RAS_LOCAL_NONE) {
		/* The rest of this local procedure cannot be paired any more. */
		ctx->drop_proc = ctx->local_proc;
		/* In Real-time the body of the next procedure can arrive while the steps of the previous one still wait for
		 * their own body. If the transfer that failed belongs to a different procedure, resetting the local stream
		 * below would lose that result silently: report it as well, the application is told about both. */
		if (ctx->local_state == RAS_LOCAL_READY && ctx->local_counter != counter) {
			BT_LOGE("[APP] RAS client local procedure %u dropped with the transfer of %u\r\n",
					ctx->local_counter, counter);
			ras_report_error(ctx, ctx->local_counter, err);
		}
	}
	ras_local_reset(ctx);
	ras_report_error(ctx, counter, err);
}

/* Ranging Data Ready: the server finished the procedure, fetch it when it is the one the local side finished. */
static void ras_on_ready(ras_ctx_t *ctx, uint16_t counter)
{
	if (ctx->realtime) {
		/* RAS 2.7.1: the server does not send Ranging Data Ready in Real-time mode, the data is pushed by itself.
		 * RAS 3.2.3.1: the Control Point may only be used for the filter there, so a Get must never be written. The
		 * Ready is not subscribed either (ras_sub_realtime), but it can still turn up when the server restored the
		 * CCC of a bonded peer while this side did not subscribe it. */
		BT_LOGE("[APP] RAS client ignore Ready %u in Real-time mode\r\n", counter);
		return;
	}
	if (ctx->xfer != RAS_XFER_IDLE) {
		BT_LOGE("[APP] RAS client ignore Ready %u while busy\r\n", counter);
		return;
	}
	if (ctx->local_state != RAS_LOCAL_READY) {
		/* The server can finish before the local results are complete, fetch when they are. */
		ctx->pending_ready = counter;
		return;
	}
	if (counter != ctx->local_counter) {
		BT_LOGE("[APP] RAS client ignore Ready %u, local %u\r\n", counter, ctx->local_counter);
		return;
	}
	ras_wait_disarm(ctx);
	/* The state is set before the write, the answer can come before the write call returns. */
	ctx->xfer_counter = counter;
	ctx->xfer = RAS_XFER_GET_WRITTEN;
	ras_wait_arm(ctx, RAS_WAIT_FIRST, RAS_CLIENT_FIRST_SEG_TIMEOUT_MS);
	if (ras_cp_write(ctx, RAS_CP_OP_GET_RANGING_DATA, counter, RAS_CP_GET_LEN) != RTK_BT_OK) {
		BT_LOGE("[APP] RAS client write Get failed\r\n");
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_RESPONSE);
	}
}

static void ras_on_overwritten(ras_ctx_t *ctx, uint16_t counter)
{
	if ((ctx->xfer == RAS_XFER_RECEIVING || ctx->xfer == RAS_XFER_LOST_WRITTEN) && counter == ctx->xfer_counter) {
		BT_LOGE("[APP] RAS client counter %u overwritten\r\n", counter);
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_OVERWRITTEN);
		return;
	}
	BT_LOGE("[APP] RAS client Overwritten %u\r\n", counter);
}

/* ==================== Segment storage (RAS 3.2.2) ==================== */

/**
 * @brief     Tell whether segment @p k of the Ranging Data Body has been stored.
 *
 * Reads the bitmap seg_map, two 32 bit words, which covers the first 64 segments only: a Segment Index is 6 bits, so only
 * these can be named in a Retrieve_Lost request and only these need to be tracked (RAP 4.1). Segments above 63 are stored
 * in order only, their presence is implied by max_k (see ras_rd_missing).
 *
 * @param[in] ctx State of the connection.
 * @param[in] k   Segment index, 0 to RAS_SEG_COUNT_MAX - 1. Larger values would address outside the bitmap, the callers
 *                check the range before calling.
 * @return    true when the segment is in rd_buf, false when it is still missing.
 */
static bool ras_seg_has(const ras_ctx_t *ctx, uint8_t k)
{
	return ((ctx->seg_map[k >> 5] >> (k & 31)) & 1U) != 0;
}

/**
 * @brief     Mark segment @p k of the Ranging Data Body as stored.
 *
 * Sets bit k of seg_map, in word k / 32 at position k % 32, matching how ras_seg_has() reads it. Written by ras_store_seg()
 * once the payload is in rd_buf, and read by ras_rd_missing() to find the holes a Retrieve_Lost request has to name.
 *
 * @param[in,out] ctx State of the connection, its seg_map is updated.
 * @param[in]     k   Segment index, 0 to RAS_SEG_COUNT_MAX - 1. Larger values would address outside the bitmap, the caller
 *                    checks the range before calling.
 */
static void ras_seg_set(ras_ctx_t *ctx, uint8_t k)
{
	ctx->seg_map[k >> 5] |= 1UL << (k & 31);
}

/**
 * @brief     Store one segment of a Ranging Data Body at its place in rd_buf.
 *
 * Stores the buffer that @p val points to, which is Segmentation Header (1 octet, RAS Table 3.5) followed by the Ranging
 * Data Segment. The header carries First (bit 0), Last (bit 1) and the Segment Index (bits 2 to 7).
 *
 * The body is laid out at a fixed stride: every segment but the last one is filled up to ATT_MTU - 4 octets (RAS 3.2.2),
 * so segment k belongs at k * seg_size and does not have to be shifted when the segments arrive out of order or when a
 * lost one is written later. The length of the whole body, ctx->rd_len, is only known once the Last segment is in.
 *
 * The Segment Index is only the lower 6 bits of the absolute index, so it repeats every 64 segments. The absolute index k
 * is rebuilt from the index of the next segment expected (next_k), which maps the received index into [next_k, next_k + 63].
 * For a retransmission the Segment Index already is the absolute index.
 *
 * @param[in,out] ctx       State of the connection, updated with the segment bookkeeping.
 * @param[in]     val       Segmentation Header followed by the Ranging Data Segment, at least 2 octets.
 * @param[in]     len       Length of @p val in octets, including the header.
 * @param[in]     allow_gap Accept a segment that arrives ahead of the next expected one, leaving a hole. Set for On-demand,
 *                          where a lost segment can be asked again with Retrieve_Lost. Cleared for Real-time, where a
 *                          missing segment cannot be repaired. A hole may only be left among the first 64 segments, an index
 *                          above cannot be named in a request (RAP 4.1).
 * @param[in]     retrans   The segment answers a Retrieve_Lost request. Its Segment Index is the absolute index and next_k
 *                          must not move, a retransmission fills a hole in the past and does not advance the stream.
 *
 * On an error that cannot be repaired (bad order, a segment size that differs from the first one, a body larger than
 * rd_buf) rx_error is set: the rest of the body is ignored, it is not ACKed and the application is told through
 * RAS_CLIENT_ERR_SEGMENT. Single ATT bearer only, with EATT the segments can be reordered (RAS_CLIENT_DESIGN_zh.md 6.1).
 */
static void ras_store_seg(ras_ctx_t *ctx, const uint8_t *val, uint16_t len, bool allow_gap, bool retrans)
{
	uint8_t seg_hdr = val[0];
	uint8_t segment_index = seg_hdr >> 2;
	bool last_seg = (seg_hdr & RAS_SEG_HDR_LAST) != 0;
	uint16_t seg_rd_len = len - 1;    /* Payload of this segment, the header octet(Segment Header:1 bye) is not counted. */
	/* translate segment index to absolute number */
	uint16_t abs_number = retrans ? segment_index : ctx->next_k + ((segment_index - ctx->next_k) & 0x3F);
	uint32_t off = 0;

	if (((seg_hdr & RAS_SEG_HDR_FIRST) && abs_number != 0) ||
		(!retrans && abs_number != ctx->next_k && (!allow_gap || abs_number >= RAS_SEG_COUNT_MAX))) {
		BT_LOGE("[APP] RAS client segment %u (index %u) expect index %u\r\n", segment_index, abs_number, ctx->next_k);
		ctx->rx_error = true;
		return;
	}

	/* non-last segments,the segment size must = ATT_MTU_SIZE - 4 */
	if (!last_seg) {
		if (ctx->seg_size == 0) {
			ctx->seg_size = seg_rd_len;
		} else if (seg_rd_len != ctx->seg_size) {
			BT_LOGE("[APP] RAS client segment size %u differs from %u\r\n", seg_rd_len, ctx->seg_size);
			ctx->rx_error = true;
			return;
		}
	} else if (abs_number > 0 && ctx->seg_size == 0) {
		/* The Last segment cannot be located: no non-last one was seen, so seg_size (the stride) is still unknown. */
		BT_LOGE("[APP] RAS client last segment %u without a previous one\r\n", abs_number);
		ctx->rx_error = true;
		return;
	}

	/* Where this segment starts: the abs_number segments in front of it take abs_number * seg_size octets, the payload of
	 * this one (seg_rd_len) is not part of that sum, it occupies [off, off + seg_rd_len). The stride is the length of a non-last
	 * segment, recorded above, so the place follows from the absolute index alone: a segment that arrives out of order, or
	 * a lost one written later, lands in its hole without anything being shifted. */
	off = (uint32_t)abs_number * ctx->seg_size;
	if (off + seg_rd_len > RAS_CLIENT_RD_BUF_SIZE) {
		BT_LOGE("[APP] RAS client Ranging Data too large\r\n");
		ctx->rx_error = true;
		return;
	}
	memcpy(&ctx->rd_buf[off], &val[1], seg_rd_len);
	if (abs_number < RAS_SEG_COUNT_MAX) {
		ras_seg_set(ctx, (uint8_t)abs_number);
	}
	if (!retrans) {
		ctx->next_k = abs_number + 1;
	}
	if (abs_number > ctx->max_k) {
		ctx->max_k = abs_number;
	}
	if (last_seg) {
		ctx->rx_last = true;
		ctx->last_k = abs_number;
		ctx->rd_len = (uint16_t)(off + seg_rd_len);
	}
}

/* What is missing in the body. Returns 0 if it is complete, 1 if the missing segments can be asked again (first and last are the
 * Segment Indexes of the request, last is 0xFF if the end is unknown), -1 if they cannot be named. A Segment Index is only 6 bits, so
 * only the first 64 segments can be named (RAP 4.1): a gap among them is repaired, a gap above is not. A segment above 63 is stored
 * only when it arrives in order, so the first gap above 63 is always the end of the stored data. A body of more than 64 segments is
 * given up entirely: the index of a gap in its first 64 segments names a later segment as well, and the server answers from the most
 * recent round (RAS_DESIGN_zh.md 14.5). */
static int ras_rd_missing(const ras_ctx_t *ctx, uint8_t *first, uint8_t *last)
{
	uint16_t j = 0;
	uint16_t e = 0;

	if (ctx->seg_map[0] == 0 && ctx->seg_map[1] == 0) {
		return -1;
	}
	/* Both indexes count the whole body: one above 63 means it has more than 64 segments. */
	if (ctx->max_k >= RAS_SEG_COUNT_MAX || ctx->last_k >= RAS_SEG_COUNT_MAX) {
		return -1;
	}
	while (j < RAS_SEG_COUNT_MAX && j <= ctx->max_k && ras_seg_has(ctx, (uint8_t)j)) {
		j++;
	}
	if (j < RAS_SEG_COUNT_MAX && j <= ctx->max_k) {
		/* a gap among the first 64: ask up to the next stored segment */
		for (e = j; e + 1 < RAS_SEG_COUNT_MAX && e + 1 <= ctx->max_k && !ras_seg_has(ctx, (uint8_t)(e + 1)); e++) {
		}
		*first = (uint8_t)j;
		*last = (uint8_t)e;
		return 1;
	}
	if (ctx->rx_last) {
		/* Everything up to the last segment is stored, a segment above 63 is only stored in order (ras_store_seg). */
		return 0;
	}
	if (ctx->max_k >= RAS_SEG_COUNT_MAX - 1) {
		return -1;
	}
	*first = (uint8_t)(ctx->max_k + 1);
	*last = RAS_LOST_LAST_ALL;
	return 1;
}

/* One On-demand Ranging Data notification. Segments come after Get, or after Retrieve_Lost. */
static void ras_on_ondemand(ras_ctx_t *ctx, const uint8_t *val, uint16_t len)
{
	bool retrans = (ctx->xfer == RAS_XFER_LOST_WRITTEN);

	/* RAS 3.3.2.1 only asks the server for a Response Code on error, it does not say that the Get is answered with a
	 * Success before the first segment, and RAP 4.5.3 does not fix the order of the two either. A peer that streams the
	 * data first would otherwise be dropped here and the transfer would end in the 5 s watchdog. The first segment of the
	 * body is taken as the acceptance of the Get instead. Nothing is lost on the failure side: an error code that arrives
	 * after the data is still handled, in RAS_XFER_RECEIVING it is reported as an interrupted transfer.
	 * Our server and Nordic's both answer the Get first, so this path is only taken with a server that does not. */
	if (ctx->xfer == RAS_XFER_GET_WRITTEN) {
		BT_LOGE("[APP] RAS client segment before the Get response, take the Get as accepted.\r\n");
		ctx->xfer = RAS_XFER_RECEIVING;
	}
	if ((ctx->xfer != RAS_XFER_RECEIVING && !retrans) || ctx->rx_error) {
		BT_LOGE("[APP] RAS client status wrong. ctx->xfer 0x%x ctx->rx_error 0x%x retrans %d\r\n", ctx->xfer, ctx->rx_error, retrans);
		return;
	}
	if (len < 2) {
		BT_LOGE("[APP] RAS client len 0x%x is wrong\r\n", len);
		ctx->rx_error = true;
		return;
	}
	ras_store_seg(ctx, val, len, true, retrans);
	ras_wait_arm(ctx, RAS_WAIT_NEXT, RAS_CLIENT_NEXT_SEG_TIMEOUT_MS);
}

/* ==================== Real-time Ranging Data (RAS 3.2.3, RAP 4.4.1) ==================== */

/* Notify is used where a characteristic supports it, it does not need a confirmation per segment (decision C3). */
static void ras_cccd_param(const ras_ctx_t *ctx, uint8_t idx, rtk_bt_gattc_update_cccd_param_t *cp)
{
	const ras_ch_t *c = &ctx->ch[idx];

	memset(cp, 0, sizeof(*cp));
	cp->profile_id = RAS_CLIENT_PROFILE_ID;
	cp->conn_handle = ctx->conn_handle;
	cp->char_val_handle = c->value_handle;
	cp->cccd_handle = c->ccc_handle;
	cp->bnotify = (idx == RAS_CH_ONDEMAND || idx == RAS_CH_REALTIME) && (c->props & RTK_BT_GATT_CHRC_NOTIFY);
	cp->bindicate = !cp->bnotify;
}

/* RAP 4.4.1.1: after a timeout the Real-time notifications must be disabled. */
static void ras_rt_disable(ras_ctx_t *ctx)
{
	rtk_bt_gattc_update_cccd_param_t cp;

	if (ctx->rt_sub != RAS_RT_SUB_ON) {
		return;
	}
	ras_cccd_param(ctx, RAS_CH_REALTIME, &cp);
	ctx->rt_sub = RAS_RT_SUB_DISABLING;
	if (rtk_bt_gattc_disable_notify_or_indicate(&cp) != RTK_BT_OK) {
		BT_LOGE("[APP] RAS client disable Real-time failed\r\n");
		ctx->rt_sub = RAS_RT_SUB_ON;
	}
}

/* Writes the Real-time Ranging Data CCC. This is where that CCC is enabled, not in the setup: RAP 4.4.1.1 wants it disabled
 * after a timeout and enabled again for the next procedure, so it is written on the first local subevent result of each
 * procedure (ras_client_cs_subevent_result()). */
static void ras_rt_enable(ras_ctx_t *ctx)
{
	rtk_bt_gattc_update_cccd_param_t cp;

	ras_cccd_param(ctx, RAS_CH_REALTIME, &cp);
	ctx->rt_sub = RAS_RT_SUB_ENABLING;
	if (rtk_bt_gattc_enable_notify_or_indicate(&cp) != RTK_BT_OK) {
		BT_LOGE("[APP] RAS client enable Real-time failed\r\n");
		ctx->rt_sub = RAS_RT_SUB_OFF;
	}
}

/* The local steps of the procedure are complete. If the peer body is already here, pair them, else start the wait for it. */
static void ras_rt_local_done(ras_ctx_t *ctx)
{
	if (ctx->rt_done) {   /* ctx->local_state = RAS_LOCAL_READY  */
		ras_wait_disarm(ctx);
		if (ctx->xfer_counter == ctx->local_counter) {
			ras_deliver(ctx);
		} else {
			BT_LOGE("[APP] RAS client Real-time counter %u, local %u\r\n", ctx->xfer_counter, ctx->local_counter);
			ras_xfer_fail(ctx, RAS_CLIENT_ERR_PAIR);
		}
	} else if (ctx->xfer == RAS_XFER_IDLE) {
		/* No body yet, wait for it: RAP 4.4.1.1 allows 5s when no data has arrived since the procedure started. */
		ras_wait_arm_ready(ctx);
	} else {
		/* A body is being received right now. Its watchdog is already running: ras_on_realtime() arms the 1 s
		 * inter-segment timer after every segment, which is what RAP 4.4.1.1 asks for once the data started flowing.
		 * Arming the 5 s one here would replace it and make a stalled body look healthy for longer than allowed. */
	}
}

/* A whole body is stored, the local steps may still be missing. */
static void ras_rt_body_done(ras_ctx_t *ctx)
{
	ctx->xfer = RAS_XFER_IDLE;
	ctx->rt_done = true;
	if (ctx->local_state != RAS_LOCAL_READY) {
		/* The wait ends when the local steps complete (ras_rt_local_done) or when the next body replaces this
		 * one, and a local procedure of a different counter is reported as a pairing error there. */
		return;
	}
	ras_rt_local_done(ctx);
}

/* One Real-time Ranging Data notification. A First segment starts a body and drops one that was not finished (RAS 3.2.3.1). No segment
 * can be asked again in this mode (RAS 3.3.2.3), a lost one drops the body. */
static void ras_on_realtime(ras_ctx_t *ctx, const uint8_t *val, uint16_t len)
{
	/* segment header(1 byte) + data(>=1 byte) */
	if (len < 2) {
		BT_LOGE("[APP] RAS client Real-time notification %u octets, no segment\r\n", len);
		return;
	}
	if (val[0] & RAS_SEG_HDR_FIRST) {
		if (len < 3) {
			/* The first segment carries the Ranging Header, without it the counter of the body is unknown. */
			BT_LOGE("[APP] RAS client first segment %u octets, no Ranging Header\r\n", len);
			return;
		}
		ras_wait_disarm(ctx);
		ras_xfer_reset(ctx);
		/* The Ranging Header sits at the start of the body, so only the segment with the First bit carries it: the counter
		 * is bits 0 to 11 of the first two octets, config ID, TX power and the antenna paths mask follow (RAS Table 3.7). */
		ctx->xfer_counter = (uint16_t)(val[1] | (val[2] << 8)) & RAS_COUNTER_MASK;
		ctx->xfer = RAS_XFER_RECEIVING;
	} else if (ctx->xfer != RAS_XFER_RECEIVING) {
		return;
	}
	ras_store_seg(ctx, val, len, false, false);
	if (ctx->rx_error) {
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_SEGMENT);
	} else if (ctx->rx_last) {
		ras_wait_disarm(ctx);
		ras_rt_body_done(ctx);
	} else {
		ras_wait_arm(ctx, RAS_WAIT_NEXT, RAS_CLIENT_NEXT_SEG_TIMEOUT_MS);
	}
}

/* ==================== Control Point responses (sections 5 to 7) ==================== */

/* Everything of the body that the server sent is in, ACK it, or ask again for what is missing (RAP 4.4.2, 4.4.2.1). Without ACK the
 * server keeps the data, with ACK it deletes it, so ACK is only written for a complete body. */
static void ras_complete_check(ras_ctx_t *ctx)
{
	uint8_t first = 0;
	uint8_t last = 0;
	int m = 0;

	if (ctx->rx_error) {
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_SEGMENT);
		return;
	}
	m = ras_rd_missing(ctx, &first, &last);
	if (m == 0) {
		ctx->xfer = RAS_XFER_ACK_WRITTEN;
		ras_wait_arm(ctx, RAS_WAIT_ACK, RAS_CLIENT_NEXT_SEG_TIMEOUT_MS * 5);
		if (ras_cp_write(ctx, RAS_CP_OP_ACK_RANGING_DATA, ctx->xfer_counter, RAS_CP_GET_LEN) != RTK_BT_OK) {
			BT_LOGE("[APP] RAS client write ACK failed\r\n");
			ras_xfer_fail(ctx, RAS_CLIENT_ERR_RESPONSE);
		}
		return;
	}
	if (m < 0 || !(ctx->features & RAS_FEAT_RETRIEVE_LOST_RD_SEGMENTS) || ctx->lost_tries >= RAS_LOST_MAX_TRIES) {
		BT_LOGE("[APP] RAS client segments missing, cannot ask again\r\n");
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_SEGMENT);
		return;
	}
	BT_LOGA("[APP] RAS client ask segments %u to %u again\r\n", first, last);
	ctx->lost_tries++;
	ctx->xfer = RAS_XFER_LOST_WRITTEN;
	ras_wait_arm(ctx, RAS_WAIT_FIRST, RAS_CLIENT_FIRST_SEG_TIMEOUT_MS);
	if (ras_cp_lost(ctx, ctx->xfer_counter, first, last) != RTK_BT_OK) {
		BT_LOGE("[APP] RAS client write Retrieve Lost failed\r\n");
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_RESPONSE);
	}
}

/* How a Response Code from the peer has to be taken, RAP 4.5.4.2 and RAS Table 3.12. Returns one of the error codes to
 * report, or 0 for an RFU value, which the profile asks the RREQ to ignore. */
static int ras_cp_rsp_err(uint8_t code)
{
	switch (code) {
	case RAS_CP_RSP_VAL_ABORT_UNSUCCESSFUL:
	case RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED:
		/* The operation did not complete, the link itself is fine: the application may retry. */
		return RAS_CLIENT_ERR_ABORTED;
	case RAS_CP_RSP_VAL_OP_CODE_NOT_SUPPORTED:
	case RAS_CP_RSP_VAL_INVALID_PARAMETER:
	case RAS_CP_RSP_VAL_SERVER_BUSY:
	case RAS_CP_RSP_VAL_NO_RECORDS_FOUND:
		/* RAP 4.5.4.2 takes these for an implementation error on either side and asks for the link to be closed. */
		return RAS_CLIENT_ERR_FATAL;
	default:
		/* RFU: 0x00 and 0x09 to 0xFF, by the profile they have to be ignored. */
		return 0;
	}
}

static void ras_on_cp_response_code(ras_ctx_t *ctx, uint8_t code)
{
	int err = 0;

	if (ctx->xfer == RAS_XFER_GET_WRITTEN) {
		/* Compatible with the following scenario: The peer responds with a success Response Code(Op Code = 0x02) after
		   receiving the Get Ranging Data command. */
		if (code == RAS_CP_RSP_VAL_SUCCESS) {
			ctx->xfer = RAS_XFER_RECEIVING;
			ras_wait_arm(ctx, RAS_WAIT_FIRST, RAS_CLIENT_FIRST_SEG_TIMEOUT_MS);
			return;
		}
		err = ras_cp_rsp_err(code);
		if (err == 0) {
			/* Ignored, the transfer is not given up: if the data never comes the 5 s watchdog ends it. */
			BT_LOGE("[APP] RAS client Get reply %u is RFU, ignored\r\n", code);
			return;
		}
		BT_LOGE("[APP] RAS client Get rejected, code %u\r\n", code);
		ras_xfer_fail(ctx, err);
		return;
	}
	if (ctx->xfer == RAS_XFER_ACK_WRITTEN) {
		if (code != RAS_CP_RSP_VAL_SUCCESS) {
			/* The data is complete, RAP 4.5.3 gives a non-Success here no impact. */
			BT_LOGE("[APP] RAS client ACK response code %u\r\n", code);
		}
		ras_wait_disarm(ctx);
		ras_deliver(ctx);
		return;
	}
	if (ctx->xfer == RAS_XFER_LOST_WRITTEN) {
		/* Like the Get, RAS 3.3.2.3 does not say whether the request is answered with a Success first, only the error codes
		 * and the Complete Lost Segment are defined, so a peer may send one. It only says the request was accepted. The state
		 * stays LOST_WRITTEN, unlike the Get: the retransmitted segments are taken in this state (ras_on_ondemand) and the
		 * Complete Lost Segment is only accepted in it (ras_on_cp). The wait for the first segment starts again, as for the
		 * Get, so the time the server took to answer does not count against it. That is only done while no segment has come
		 * yet: once one has, the wait is the 1 s one between segments, and the Success arriving late must not replace it with
		 * the 5 s one. The kind of the wait tells the two apart, the state does not. */
		if (code == RAS_CP_RSP_VAL_SUCCESS) {
			BT_LOGA("[APP] RAS client Retrieve Lost accepted\r\n");
			if (ctx->wait == RAS_WAIT_FIRST) {
				ras_wait_arm(ctx, RAS_WAIT_FIRST, RAS_CLIENT_FIRST_SEG_TIMEOUT_MS);
			}
			return;
		}
		err = ras_cp_rsp_err(code);
		if (err == 0) {
			BT_LOGE("[APP] RAS client Retrieve Lost reply %u is RFU, ignored\r\n", code);
			return;
		}
		BT_LOGE("[APP] RAS client Retrieve Lost rejected, code %u\r\n", code);
		ras_xfer_fail(ctx, err);
		return;
	}
	if (ctx->xfer == RAS_XFER_RECEIVING && code == RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED) {
		/* The server stopped the transfer (RAS 3.3.2.1), the data is gone but the link still works. */
		BT_LOGE("[APP] RAS client transfer stopped by the server, code %u\r\n", code);
		ras_xfer_fail(ctx, RAS_CLIENT_ERR_ABORTED);
		return;
	}
	if (ctx->xfer == RAS_XFER_RECEIVING && code == RAS_CP_RSP_VAL_SUCCESS) {
		/* The reply to the Get, later than the data it accepts (see ras_on_ondemand). */
		BT_LOGA("[APP] RAS client Get response after the first segment\r\n");
		return;
	}
	BT_LOGE("[APP] RAS client unexpected response code %u\r\n", code);
}

static void ras_on_cp(ras_ctx_t *ctx, const uint8_t *val, uint16_t len)
{
	uint16_t counter = 0;

	if (len < 2) {
		BT_LOGE("[APP] RAS client Control Point value %u octets, no opcode\r\n", len);
		return;
	}
	if (val[0] == RAS_CP_RSP_RESPONSE_CODE) {
		ras_on_cp_response_code(ctx, val[1]);
		return;
	}
	if (len < 3) {
		BT_LOGE("[APP] RAS client Control Point opcode %u needs a counter, %u octets\r\n", val[0], len);
		return;
	}
	counter = (uint16_t)(val[1] | (val[2] << 8));
	/* Complete Ranging Data Response(Op Code:0x00) */
	if (val[0] == RAS_CP_RSP_COMPLETE_RANGING_DATA && len == 3) {
		if (ctx->xfer == RAS_XFER_RECEIVING && counter == ctx->xfer_counter) {
			ras_complete_check(ctx);
		} else {
			BT_LOGE("[APP] RAS client unexpected Complete %u\r\n", counter);
		}
		/* Complete Lost Ranging Segment Response(Op Code:0x01) */
	} else if (val[0] == RAS_CP_RSP_COMPLETE_LOST_SEGMENT && len == 5) {
		if (ctx->xfer == RAS_XFER_LOST_WRITTEN && counter == ctx->xfer_counter) {
			ras_complete_check(ctx);
		} else {
			BT_LOGE("[APP] RAS client unexpected Complete Lost %u\r\n", counter);
		}
	} else {
		BT_LOGE("[APP] RAS client unknown CP opcode %u len %u\r\n", val[0], len);
	}
}

/* ==================== Local step collection ==================== */

void ras_client_cs_subevent_result(uint16_t conn_handle, const rtk_bt_le_cs_subevent_result_t *p_result)
{
	ras_ctx_t *ctx = NULL;
	uint16_t proc = p_result->procedure_counter;

	osif_mutex_take(ras_mutex, BT_TIMEOUT_FOREVER);
	ctx = ras_ctx_find(conn_handle);
	if (ctx == NULL || ctx->step != RAS_STEP_READY || ctx->local_buf == NULL) {
		BT_LOGE("[APP] RAS client drop procedure %u, client not ready (step %u)\r\n", proc, ctx ? ctx->step : 0xFF);
		goto out;
	}
	/* The previous procedure is still waiting for its Ranging Data, drop the new one like the reference sample. In Real-time mode the
	 * body of the finished procedure arrives while the next local steps do, so only a pending local result blocks. */
	if (!ctx->realtime && ctx->xfer != RAS_XFER_IDLE) {
		/* On-demand holds one procedure at a time, a second one cannot be buffered here. Drop the WHOLE procedure, not
		 * only this subevent: the transfer can end halfway through it, and the subevents accepted after that would build
		 * a stream whose first steps are missing, which can never be paired with the peer body. A dropped procedure is
		 * skipped in the same way the reference sample skips it, its Ranging Data stays on the server until overwritten. */
		if (proc != ctx->local_proc) {
			BT_LOGE("[APP] RAS client drop procedure %u, previous data still being fetched\r\n", proc);
			ctx->drop_proc = proc;
		}
		goto out;
	}
	/* A completed but unpaired procedure holds the local buffer. A result of a DIFFERENT procedure is dropped here,
	 * before the Real-time CCC is touched: the server would push the body of a procedure whose local steps were just
	 * discarded, and pairing it against the stored one can only end in a counter mismatch. */
	if (ctx->local_state == RAS_LOCAL_READY && proc != ctx->local_proc) {
		BT_LOGE("[APP] RAS client drop procedure %u, procedure %u not paired yet\r\n", proc, ctx->local_proc);
		goto out;
	}
	/* Enable the Real-time CCC as soon as a result of the procedure being collected comes in: the body is pushed by the
	 * server, without the CCC it never arrives. Only the same procedure reaches this point, which is exactly the case
	 * where its body is still wanted. */
	if (ctx->realtime && ctx->rt_sub == RAS_RT_SUB_OFF) {
		ras_rt_enable(ctx);
	}
	/* Trailing result of a procedure that is already complete: the buffer is not free for it. */
	if (ctx->local_state == RAS_LOCAL_READY) {
		BT_LOGE("[APP] RAS client drop procedure %u, procedure %u complete\r\n", proc, ctx->local_proc);
		goto out;
	}
	if (proc == ctx->drop_proc) {
		BT_LOGE("[APP] RAS client drop procedure %u, already discarded\r\n", proc);
		goto out;
	}
	/* the first result of new procedure. The previous procedure already paired.  */
	if (ctx->local_state == RAS_LOCAL_NONE || proc != ctx->local_proc) {
		ras_local_reset(ctx);
		ctx->local_state = RAS_LOCAL_COLLECTING;
		ctx->local_proc = proc;
		ctx->pending_ready = RAS_NO_COUNTER;
		/* The first result of the procedure is the closest the client gets to its start, the timeouts of RAP 4.4.1.1
		 * and 4.4.3.1 are counted from there. It is a little late by the length of the first subevent. */
		ctx->proc_start_ms = osif_sys_time_get();
	}
	ctx->n_ap = p_result->num_antenna_paths;

	/* Checked before the copy below: an aborted procedure is dropped as a whole, its steps would be freed again right
	 * after they were appended. */
	if (p_result->procedure_done_status == RAS_DONE_STATUS_ABORTED) {
		BT_LOGE("[APP] RAS client procedure %u aborted\r\n", proc);
		ras_local_reset(ctx);
		ctx->drop_proc = proc;
		goto out;
	}

	if (p_result->subevent_done_status != RAS_DONE_STATUS_ABORTED && p_result->step_data_len > 0) {
		if (p_result->step_data_len > RAS_CLIENT_LOCAL_BUF_SIZE - ctx->local_len) {
			BT_LOGE("[APP] RAS client local steps do not fit, drop procedure %u\r\n", proc);
			ras_local_reset(ctx);
			ctx->drop_proc = proc;
			goto out;
		}
		memcpy(&ctx->local_buf[ctx->local_len], p_result->step_data, p_result->step_data_len);
		ctx->local_len += p_result->step_data_len;
	}

	if (p_result->procedure_done_status == RAS_DONE_STATUS_COMPLETE) {
		ctx->local_state = RAS_LOCAL_READY;
		ctx->local_counter = proc & RAS_COUNTER_MASK;
		if (ctx->realtime) {
			ras_rt_local_done(ctx);
		} else if (ctx->pending_ready == ctx->local_counter) {
			uint16_t counter = ctx->pending_ready;

			/* The Ready arrived before the local steps were complete, it can be served now. */
			ctx->pending_ready = RAS_NO_COUNTER;
			ras_on_ready(ctx, counter);
		} else {
			/* No Ready for this procedure yet, wait for Range data ready (RAP 4.4.3.1). */
			ras_wait_arm_ready(ctx);
		}
	}
out:
	osif_mutex_give(ras_mutex);
}

/* ==================== Timeout worker ==================== */

static void ras_setup_fail(ras_ctx_t *ctx, const char *why);

static void ras_timeout_handle(ras_ctx_t *ctx)
{
	ras_wait_t kind = ctx->wait;

	if (!ctx->expired) {
		return;
	}
	ctx->expired = false;
	ctx->wait = RAS_WAIT_NONE;
	if (kind == RAS_WAIT_NONE) {
		return;
	}
	if (kind == RAS_WAIT_READY) {
		/* Only armed while the local procedure waits for its body (ras_rt_local_done, ras_client_cs_subevent_result),
		 * a stored body clears the timer before it can expire, so the counter of the local procedure is the one that
		 * is lost here. */
		uint16_t counter = ctx->local_counter;

		BT_LOGE("[APP] RAS client no Ranging Data in time\r\n");
		ras_xfer_reset(ctx);
		if (ctx->local_state != RAS_LOCAL_NONE) {
			ctx->drop_proc = ctx->local_proc;
		}
		ras_local_reset(ctx);
		ras_rt_disable(ctx);
		ras_report_error(ctx, counter, RAS_CLIENT_ERR_TIMEOUT);
		return;
	}
	if (kind == RAS_WAIT_SETUP) {
		/* RAS defines no timeout for the discovery and subscription flow, this one only ends a setup that stopped. */
		BT_LOGE("[APP] RAS client setup did not finish in time\r\n");
		ras_setup_fail(ctx, "timeout");
		return;
	}
	BT_LOGE("[APP] RAS client transfer timeout, wait %u\r\n", kind);
	if (ctx->realtime) {
		ras_rt_disable(ctx);
	} else if (kind != RAS_WAIT_ACK && (ctx->features & RAS_FEAT_ABORT_OPERATION)) {
		/* The server answers on the Control Point, nothing waits for it here, the server also frees the data by its own timeout. */
		ras_cp_write(ctx, RAS_CP_OP_ABORT_OPERATION, 0, 1);
	}
	ras_xfer_fail(ctx, RAS_CLIENT_ERR_TIMEOUT);
}

/* Runs the timeouts out of the timer callback. It leaves the loop when ras_worker_stop is set and deletes itself, so that
 * nobody deletes a task that might be holding ras_mutex or touching ras_ctx. The exit semaphore tells the caller that the
 * task is gone and ras_ctx may be cleared. */
static void ras_worker(void *param)
{
	uint8_t i = 0;

	(void)param;
	while (!ras_worker_stop) {
		if (!osif_sem_take(ras_worker_sem, BT_TIMEOUT_FOREVER)) {
			continue;
		}
		/* Checked again: the stop may have been asked for while this task waited on the semaphore. */
		if (ras_worker_stop) {
			break;
		}
		osif_mutex_take(ras_mutex, BT_TIMEOUT_FOREVER);
		for (i = 0; i < RAS_CLIENT_MAX_CONN; i++) {
			if (ras_ctx[i].used) {
				ras_timeout_handle(&ras_ctx[i]);
			}
		}
		osif_mutex_give(ras_mutex);
	}

	ras_worker_task = NULL;
	if (ras_worker_exit_sem) {
		osif_sem_give(ras_worker_exit_sem);
	}
	osif_task_delete(NULL);
}

/* ==================== Discovery and subscription (section 4) ==================== */

static void ras_setup_fail(ras_ctx_t *ctx, const char *why)
{
	BT_LOGE("[APP] RAS client setup failed: %s\r\n", why);
	ras_wait_disarm(ctx);
	ctx->step = RAS_STEP_FAILED;
	if (ras_ready_cb) {
		ras_ready_cb(ctx->conn_handle, -1);
	}
}
#if 0
static void ras_discover_srv(ras_ctx_t *ctx)
{
	rtk_bt_gattc_discover_param_t dp = {0};
	uint16_t uuid = RAS_UUID_SRV;

	dp.profile_id = RAS_CLIENT_PROFILE_ID;
	dp.conn_handle = ctx->conn_handle;
	dp.type = RTK_BT_GATT_DISCOVER_PRIMARY_BY_UUID;
	dp.disc_primary_by_uuid.uuid_type = BT_UUID_TYPE_16;
	memcpy(dp.disc_primary_by_uuid.uuid, &uuid, BT_UUID_SIZE_16);
	ctx->step = RAS_STEP_SRV;
	if (rtk_bt_gattc_discover(&dp) != RTK_BT_OK) {
		ras_setup_fail(ctx, "discover service");
	}
}
#endif
static void ras_discover_char(ras_ctx_t *ctx)
{
	rtk_bt_gattc_discover_param_t dp = {0};

	dp.profile_id = RAS_CLIENT_PROFILE_ID;
	dp.conn_handle = ctx->conn_handle;
	dp.type = RTK_BT_GATT_DISCOVER_CHARACTERISTIC_ALL;
	dp.disc_char_all.start_handle = ctx->start_handle;
	dp.disc_char_all.end_handle = ctx->end_handle;
	ctx->step = RAS_STEP_CHAR;
	if (rtk_bt_gattc_discover(&dp) != RTK_BT_OK) {
		ras_setup_fail(ctx, "discover characteristics");
	}
}

/* One pass over the service range, a CCC belongs to the characteristic with the highest value handle below it. */
static void ras_discover_desc(ras_ctx_t *ctx)
{
	rtk_bt_gattc_discover_param_t dp = {0};

	dp.profile_id = RAS_CLIENT_PROFILE_ID;
	dp.conn_handle = ctx->conn_handle;
	dp.type = RTK_BT_GATT_DISCOVER_DESCRIPTORS_ALL;
	dp.disc_descriptor.start_handle = ctx->start_handle;
	dp.disc_descriptor.end_handle = ctx->end_handle;
	ctx->step = RAS_STEP_DESC;
	if (rtk_bt_gattc_discover(&dp) != RTK_BT_OK) {
		ras_setup_fail(ctx, "discover descriptors");
	}
}

static void ras_read_features(ras_ctx_t *ctx)
{
	rtk_bt_gattc_read_param_t rp = {0};

	rp.profile_id = RAS_CLIENT_PROFILE_ID;
	rp.conn_handle = ctx->conn_handle;
	rp.type = RTK_BT_GATT_CHAR_READ_BY_HANDLE;
	rp.by_handle.handle = ctx->ch[RAS_CH_FEATURES].value_handle;
	ctx->step = RAS_STEP_FEAT;
	if (rtk_bt_gattc_read(&rp) != RTK_BT_OK) {
		ras_setup_fail(ctx, "read features");
	}
}

/* Enables the CCCs of one mode, one per call: the next entry is taken when ras_on_cccd() sees the CCCD_ENABLE_IND of the
 * previous one. The mode was chosen once Features was read, only the characteristics of that mode are in sub_list:
 *   On-demand : Overwritten, Ready, On-demand Ranging Data, Control Point. The On-demand Ranging Data CCC is written here,
 *               it only has to be enabled once, the data itself is fetched with Get on the Control Point.
 *   Real-time : Control Point only. The Real-time Ranging Data CCC is NOT written here, see the branch below. */
static void ras_subscribe_next(ras_ctx_t *ctx)
{
	rtk_bt_gattc_update_cccd_param_t cp;

	/* Every entry of the list is enabled, the setup is usable. */
	if (ctx->cursor >= ctx->sub_cnt) {
		ras_wait_disarm(ctx);                  /* the setup watchdog is not needed any more */
		ctx->step = RAS_STEP_READY;
		BT_LOGA("[APP] RAS client ready on conn %u, features 0x%x, %s\r\n", ctx->conn_handle, ctx->features,
				ctx->realtime ? "Real-time" : "On-demand");
		if (ras_ready_cb) {
			ras_ready_cb(ctx->conn_handle, 0);
		}
		return;
	}
	/* Only ras_sub_realtime contains this entry, On-demand never reaches this branch. The Real-time Ranging Data CCC is
	 * deferred on purpose: RAP 4.4.1.1 requires it to be disabled when the data does not arrive in time, so it is written
	 * per procedure by ras_rt_enable() on the first local subevent result, and not once here. */
	if (ctx->sub_list[ctx->cursor] == RAS_CH_REALTIME) {
		ctx->cursor++;
		ras_subscribe_next(ctx);
		return;
	}
	ras_cccd_param(ctx, ctx->sub_list[ctx->cursor], &cp);
	ctx->step = RAS_STEP_SUB;
	if (rtk_bt_gattc_enable_notify_or_indicate(&cp) != RTK_BT_OK) {
		ras_setup_fail(ctx, "subscribe");
	}
}

static void ras_chars_done(ras_ctx_t *ctx)
{
	uint8_t i = 0;

	/* Real-time is optional, the other five are required (RAP Table 4.1). */
	for (i = 0; i < RAS_CH_NUM; i++) {
		if (i != RAS_CH_REALTIME && ctx->ch[i].value_handle == 0) {
			ras_setup_fail(ctx, "characteristic missing");
			return;
		}
	}
	/* The last declaration seen has no successor inside the service, its descriptors run to the service end. */
	if (ctx->last_decl >= 0) {
		ctx->ch[ctx->last_decl].end_handle = ctx->end_handle;
	}
	ras_discover_desc(ctx);
}

static void ras_descs_done(ras_ctx_t *ctx)
{
	uint8_t i = 0;

	for (i = 0; i < sizeof(ras_sub_ondemand); i++) {
		if (ctx->ch[ras_sub_ondemand[i]].ccc_handle == 0) {
			ras_setup_fail(ctx, "CCC missing");
			return;
		}
	}
	ras_read_features(ctx);
}

/* A discovery result belongs to the step that asked for it. A late result of a finished or failed setup, or a result of
 * a different discovery type, is dropped: the three types write different fields of the context and would otherwise move
 * the state machine on from a state it is not in. */
static bool ras_discover_matches(const ras_ctx_t *ctx, rtk_bt_gattc_discover_type_t type)
{
	switch (type) {
	case RTK_BT_GATT_DISCOVER_PRIMARY_BY_UUID:
		return ctx->step == RAS_STEP_SRV;
	case RTK_BT_GATT_DISCOVER_CHARACTERISTIC_ALL:
		return ctx->step == RAS_STEP_CHAR;
	case RTK_BT_GATT_DISCOVER_DESCRIPTORS_ALL:
		return ctx->step == RAS_STEP_DESC;
	default:
		return false;
	}
}

/* Print one discover result that ends in a UUID, 16 bit or 128 bit, in one call so the line cannot be split by another
 * task's log. @p fmt is the text before the UUID, the arguments follow it. */
#define RAS_LOG_DISC_UUID(fmt, type, uuid, ...)                                                                        \
    do {                                                                                                               \
        if ((type) == BT_UUID_TYPE_16) {                                                                               \
            BT_LOGA(fmt "%04x\r\n", ##__VA_ARGS__, LE_TO_U16(uuid));                                                   \
        } else if ((type) == BT_UUID_TYPE_128) {                                                                       \
            BT_LOGA(fmt "%08x-%04x-%04x-%04x-%04x%08x\r\n", ##__VA_ARGS__, LE_TO_U32((uuid) + 12),                     \
                    LE_TO_U16((uuid) + 10), LE_TO_U16((uuid) + 8), LE_TO_U16((uuid) + 6), LE_TO_U16((uuid) + 4),       \
                    LE_TO_U32(uuid));                                                                                  \
        }                                                                                                              \
    } while (0)

static void ras_on_discover(ras_ctx_t *ctx, rtk_bt_gattc_discover_ind_t *d)
{
	uint16_t uuid = 0;
	uint8_t i = 0;

	if (!ras_discover_matches(ctx, d->type)) {
		BT_LOGE("[APP] RAS client drop discover type %u in step %u\r\n", d->type, ctx->step);
		return;
	}
	if (d->status == RTK_BT_STATUS_FAIL) {
		BT_LOGE("[APP] RAS client discover failed! profile_id: %d, conn_handle: %d, type: %d, err: 0x%x\r\n",
				d->profile_id, d->conn_handle, d->type, d->err_code);
		ras_setup_fail(ctx, "discover");
		return;
	}
	if (d->status == RTK_BT_STATUS_DONE) {
		BT_LOGA("[APP] RAS client discover completed. profile_id: %d, conn_handle: %d, type: %d\r\n",
				d->profile_id, d->conn_handle, d->type);
	}
	if (d->status == RTK_BT_STATUS_CONTINUE) {
		switch (d->type) {
		case RTK_BT_GATT_DISCOVER_PRIMARY_BY_UUID:
			BT_LOGA("[APP] RAS client discover primary by uuid result: start_handle: 0x%04x, end_handle: 0x%04x\r\n",
					d->disc_primary_by_uuid_per.start_handle, d->disc_primary_by_uuid_per.end_handle);
			ctx->start_handle = d->disc_primary_by_uuid_per.start_handle;
			ctx->end_handle = d->disc_primary_by_uuid_per.end_handle;
			break;
		case RTK_BT_GATT_DISCOVER_CHARACTERISTIC_ALL: {
			int8_t known = -1;
			uint16_t dh = d->disc_char_all_per.handle;

			RAS_LOG_DISC_UUID("[APP] RAS client discover characteristic result: handle: 0x%04x, properties: 0x%02x, "
							  "value_handle: 0x%04x, UUID: ",
							  d->disc_char_all_per.uuid_type, d->disc_char_all_per.uuid,
							  d->disc_char_all_per.handle, d->disc_char_all_per.properties,
							  d->disc_char_all_per.value_handle);

			/* Every declaration, ours or not, ends the range of the one before it (RAP 4.3.1 lets the server put
			 * additional or vendor specific characteristics into the service). */
			if (ctx->last_decl >= 0) {
				ctx->ch[ctx->last_decl].end_handle = (uint16_t)(dh - 1);
			}
			ctx->last_decl = -1;

			if (d->disc_char_all_per.uuid_type == BT_UUID_TYPE_16) {
				memcpy(&uuid, d->disc_char_all_per.uuid, sizeof(uuid));
				for (i = 0; i < RAS_CH_NUM; i++) {
					if (ras_ch_uuid[i] == uuid) {
						ctx->ch[i].decl_handle = dh;
						ctx->ch[i].value_handle = d->disc_char_all_per.value_handle;
						ctx->ch[i].props = d->disc_char_all_per.properties;
						known = (int8_t)i;
					}
				}
			}
			ctx->last_decl = known;
			break;
		}
		case RTK_BT_GATT_DISCOVER_DESCRIPTORS_ALL: {
			uint16_t h = d->disc_descriptor_per.handle;
			int8_t owner = -1;

			RAS_LOG_DISC_UUID("[APP] RAS client discover descriptor result: handle: 0x%04x, UUID: ",
							  d->disc_descriptor_per.uuid_type, d->disc_descriptor_per.uuid, d->disc_descriptor_per.handle);
			if (d->disc_descriptor_per.uuid_type != BT_UUID_TYPE_16) {
				break;
			}
			memcpy(&uuid, d->disc_descriptor_per.uuid, sizeof(uuid));
			if (uuid != BT_UUID_GATT_CCC_VAL) {
				break;
			}
			/* A CCC belongs to the characteristic it sits in, not to whichever RAS characteristic happens to be
			 * below it: a vendor characteristic between two of ours has a CCC of its own. */
			for (i = 0; i < RAS_CH_NUM; i++) {
				uint16_t vh = ctx->ch[i].value_handle;

				if (vh != 0 && vh < h && h <= ctx->ch[i].end_handle) {
					owner = (int8_t)i;
					break;
				}
			}
			if (owner >= 0) {
				ctx->ch[owner].ccc_handle = h;
			}
			break;
		}
		default:
			break;
		}
		return;
	}

	/* RTK_BT_STATUS_DONE */
	switch (d->type) {
	case RTK_BT_GATT_DISCOVER_PRIMARY_BY_UUID:
		if (ctx->start_handle == 0 && ctx->end_handle == 0) {
			ras_setup_fail(ctx, "service not found");
		} else {
			ras_discover_char(ctx);
		}
		break;
	case RTK_BT_GATT_DISCOVER_CHARACTERISTIC_ALL:
		ras_chars_done(ctx);
		break;
	case RTK_BT_GATT_DISCOVER_DESCRIPTORS_ALL:
		ras_descs_done(ctx);
		break;
	default:
		break;
	}
}

/* One read produces a CONTINUE with the value and then a DONE that closes the read (see gatt_read_rsp(): the host only sends
 * the DONE when the callback asked to continue). The value is kept on the CONTINUE and the next step starts on the DONE, so
 * a read that ends without a value is not mistaken for a finished one. */
static void ras_on_read(ras_ctx_t *ctx, rtk_bt_gattc_read_ind_t *r)
{
	if (ctx->step != RAS_STEP_FEAT) {
		/* Late result of a setup that already moved on or failed. */
		return;
	}
	if (r->status == RTK_BT_STATUS_FAIL) {
		BT_LOGE("[APP] RAS client read failed, profile_id: %d, conn_handle: %d, type: %d, err: 0x%x\r\n",
				r->profile_id, r->conn_handle, r->type, r->err_code);
	} else if (r->status == RTK_BT_STATUS_DONE) {
		BT_LOGA("[APP] RAS client read completed, profile_id: %d, conn_handle: %d, type: %d\r\n",
				r->profile_id, r->conn_handle, r->type);
	} else if (r->status == RTK_BT_STATUS_CONTINUE && r->by_handle.len && r->by_handle.value) {
		BT_LOGA("[APP] RAS client read result, profile_id: %d, conn_handle: %d, type: %d, status: %d, handle: 0x%04x\r\n",
				r->profile_id, r->conn_handle, r->type, r->status, r->by_handle.handle);
		BT_DUMPA("[APP] RAS client read result:\r\n", r->by_handle.value, r->by_handle.len);
	}
	if (r->status == RTK_BT_STATUS_CONTINUE) {
		if (r->by_handle.len < 4 || r->by_handle.value == NULL) {
			BT_LOGE("[APP] RAS client features length %u, expected 4\r\n", r->by_handle.len);
			ras_setup_fail(ctx, "features length");
			return;
		}
		memcpy(&ctx->features, r->by_handle.value, sizeof(uint32_t));
		ctx->feat_read = true;
		return;
	}
	if (r->status != RTK_BT_STATUS_DONE || !ctx->feat_read) {
		/* FAIL is an ATT error, a DONE without a value means the read ended empty. Either way there is no
		 * RAS Features, and the setup has no watchdog that would end it later. */
		ras_setup_fail(ctx, "features read");
		return;
	}

	/* The read is complete, choose the mode from the Features value. */
	ctx->realtime = ras_want_realtime && (ctx->features & RAS_FEAT_REALTIME_RD) && ctx->ch[RAS_CH_REALTIME].ccc_handle != 0;
	if (ras_want_realtime && !ctx->realtime) {
		BT_LOGE("[APP] RAS client Real-time not available, use On-demand\r\n");
	}
	ctx->sub_list = ctx->realtime ? ras_sub_realtime : ras_sub_ondemand;
	ctx->sub_cnt = ctx->realtime ? sizeof(ras_sub_realtime) : sizeof(ras_sub_ondemand);
	ctx->cursor = 0;
	ras_subscribe_next(ctx);
}

static void ras_on_cccd(ras_ctx_t *ctx, rtk_bt_gattc_cccd_update_ind_t *c, bool enable)
{
	/* Reported first, the Real-time branch below returns early. */
	if (c->status == RTK_BT_STATUS_DONE) {
		BT_LOGA("[APP] RAS client %s cccd succeed, profile_id: %d, conn_handle: %d, handle: 0x%x\r\n",
				enable ? "enable" : "disable", c->profile_id, c->conn_handle, c->cccd_handle);
	} else {
		BT_LOGE("[APP] RAS client %s cccd failed, profile_id: %d, conn_handle: %d, handle: 0x%x, err: 0x%x\r\n",
				enable ? "enable" : "disable", c->profile_id, c->conn_handle, c->cccd_handle, c->err_code);
	}
	/* A write the peer rejects is reported as CCCD_DISABLE_IND with status FAIL (zephyr_stack_gattc.c, the stack only
	 * sends an ENABLE_IND when the CCC ends up enabled), so every branch below treats "not enabled" as a failure. */
	if (c->cccd_handle == ctx->ch[RAS_CH_REALTIME].ccc_handle && ctx->ch[RAS_CH_REALTIME].ccc_handle != 0) {
		if (ctx->rt_sub == RAS_RT_SUB_ENABLING) {
			/* Only leaving ENABLING matters here: staying in it would keep ras_rt_enable() from ever running again
			 * (it needs OFF) and ras_rt_disable() from doing anything (it needs ON), Real-time would be dead. */
			ctx->rt_sub = (enable && c->status == RTK_BT_STATUS_DONE) ? RAS_RT_SUB_ON : RAS_RT_SUB_OFF;
			if (!enable || c->status != RTK_BT_STATUS_DONE) {
				BT_LOGE("[APP] RAS client Real-time CCC enable failed, ATT err 0x%x\r\n", c->err_code);
			}
		} else if (!enable && ctx->rt_sub == RAS_RT_SUB_DISABLING) {
			ctx->rt_sub = RAS_RT_SUB_OFF;
			if (c->status != RTK_BT_STATUS_DONE) {
				BT_LOGE("[APP] RAS client Real-time CCC disable failed, ATT err 0x%x\r\n", c->err_code);
			}
		}
		return;
	}
	/* Setup: the CCC of sub_list[cursor] was written, anything else is not the answer that step waits for. */
	if (ctx->step != RAS_STEP_SUB || c->cccd_handle != ctx->ch[ctx->sub_list[ctx->cursor]].ccc_handle) {
		return;
	}
	if (!enable || c->status != RTK_BT_STATUS_DONE) {
		/* The setup has no watchdog of its own, so a rejected write is ended here instead of leaving the client in
		 * RAS_STEP_SUB for good (design note 14.1). */
		BT_LOGE("[APP] RAS client CCC %u write failed, ATT err 0x%x\r\n", c->cccd_handle, c->err_code);
		ras_setup_fail(ctx, "CCC write");
		return;
	}
	/* for On-demand cccds enable or disable */
	ctx->cursor++;
	ras_subscribe_next(ctx);
}

/* Only reports the result. The Control Point is written without response, so the answer of the server comes as an indication
 * (ras_on_cp), this result only says whether the write itself was accepted by the stack. */
static void ras_on_write(rtk_bt_gattc_write_ind_t *w)
{
	if (w->status == RTK_BT_STATUS_FAIL) {
		BT_LOGE("[APP] RAS client write failed, profile_id: %d, conn_handle: %d, type: %d, err: 0x%x\r\n",
				w->profile_id, w->conn_handle, w->type, w->err_code);
	} else if (w->status == RTK_BT_STATUS_DONE) {
		BT_LOGA("[APP] RAS client write completed, profile_id: %d, conn_handle: %d, type: %d, handle: 0x%x\r\n",
				w->profile_id, w->conn_handle, w->type, w->handle);
	}
}

static void ras_on_value(ras_ctx_t *ctx, rtk_bt_gattc_cccd_value_ind_t *v)
{
	if (ctx->step != RAS_STEP_READY || v->value == NULL) {
		BT_LOGE("[APP] RAS client drop value on handle %u in step %u\r\n", v->value_handle, ctx->step);
		return;
	}
	if (ctx->realtime && v->value_handle == ctx->ch[RAS_CH_REALTIME].value_handle) {
		ras_on_realtime(ctx, v->value, v->len);
	} else if (!ctx->realtime && v->value_handle == ctx->ch[RAS_CH_ONDEMAND].value_handle) {
		ras_on_ondemand(ctx, v->value, v->len);
	} else if (v->value_handle == ctx->ch[RAS_CH_CP].value_handle) {
		ras_on_cp(ctx, v->value, v->len);
	} else if (v->value_handle == ctx->ch[RAS_CH_READY].value_handle && v->len == 2) {
		ras_on_ready(ctx, (uint16_t)(v->value[0] | (v->value[1] << 8)) & RAS_COUNTER_MASK);
	} else if (v->value_handle == ctx->ch[RAS_CH_OVERWRITTEN].value_handle && v->len == 2) {
		ras_on_overwritten(ctx, (uint16_t)(v->value[0] | (v->value[1] << 8)) & RAS_COUNTER_MASK);
	}
}

/* ==================== Public interface ==================== */

static void ras_ctx_free(ras_ctx_t *ctx);

/* Create the task, the semaphore, the mutex and the per slot timers. Whatever was created before a failure is released
 * by ras_client_remove(), which is safe to call on a half initialised client: every handle it touches is checked first. */
static uint16_t ras_client_init(void)
{
	uint8_t i = 0;

	if (ras_inited) {
		return RTK_BT_OK;
	}
	if (!osif_mutex_create(&ras_mutex)) {
		BT_LOGE("[APP] RAS client create mutex failed\r\n");
		goto fail;
	}
	if (!osif_sem_create(&ras_worker_sem, 0, 1)) {
		BT_LOGE("[APP] RAS client create worker semaphore failed\r\n");
		goto fail;
	}
	if (!osif_sem_create(&ras_worker_exit_sem, 0, 1)) {
		BT_LOGE("[APP] RAS client create worker exit semaphore failed\r\n");
		goto fail;
	}
	for (i = 0; i < RAS_CLIENT_MAX_CONN; i++) {
		if (!osif_timer_create(&ras_ctx[i].timer, "ras_cli", i, RAS_CLIENT_FIRST_SEG_TIMEOUT_MS, false, ras_timer_cb)) {
			BT_LOGE("[APP] RAS client create timer %u failed\r\n", i);
			goto fail;
		}
	}
	/* The task is created last: everything it needs is in place before it can run. */
	ras_worker_stop = false;
	if (!osif_task_create(&ras_worker_task, "ras_cli_task", ras_worker, NULL, RAS_CLIENT_WORKER_STACK, RAS_CLIENT_WORKER_PRIO)) {
		BT_LOGE("[APP] RAS client create worker task failed\r\n");
		ras_worker_task = NULL;
		goto fail;
	}
	ras_inited = true;
	return RTK_BT_OK;

fail:
	ras_client_remove();
	return RTK_BT_ERR_NO_MEMORY;
}

uint16_t ras_client_add(void)
{
	uint16_t ret = ras_client_init();

	if (ret != RTK_BT_OK) {
		return ret;
	}
	ret = rtk_bt_gattc_register_profile(RAS_CLIENT_PROFILE_ID);
	if (ret != RTK_BT_OK) {
		/* The client is fully created but unusable without the profile, do not leak it. */
		ras_client_remove();
	}
	return ret;
}

void ras_client_remove(void)
{
	uint8_t i = 0;

	/* No ras_inited guard: ras_client_init() calls this to roll back a half initialised client, where the flag is still
	 * false. Every handle below is NULL checked, so calling it twice or before any creation is harmless. */

	/* Ask the worker to leave its loop and wait until it has deleted itself. Only then is nobody left that could hold
	 * ras_mutex or walk ras_ctx, so the state below can be cleared without a lock. Deleting the task from here instead
	 * would risk deleting a task that waits on ras_mutex, which can never finish while this task holds it. */
	if (ras_worker_task) {
		ras_worker_stop = true;
		osif_sem_give(ras_worker_sem);
		osif_sem_take(ras_worker_exit_sem, BT_TIMEOUT_FOREVER);
	}

	for (i = 0; i < RAS_CLIENT_MAX_CONN; i++) {
		/* Timer and buffers are per slot and were created once by ras_client_init(), they outlive a single connection. */
		ras_ctx_free(&ras_ctx[i]);
		osif_timer_delete(&ras_ctx[i].timer);
	}

	if (ras_worker_sem) {
		osif_sem_delete(ras_worker_sem);
		ras_worker_sem = NULL;
	}
	if (ras_worker_exit_sem) {
		osif_sem_delete(ras_worker_exit_sem);
		ras_worker_exit_sem = NULL;
	}
	if (ras_mutex) {
		osif_mutex_delete(ras_mutex);
		ras_mutex = NULL;
	}
	ras_worker_stop = false;

	ras_cb = NULL;
	ras_ready_cb = NULL;
	ras_want_realtime = false;
	ras_want_role = RTK_BT_LE_CS_ROLE_INITIATOR;
	ras_inited = false;
}

void ras_client_register_cb(ras_client_peer_steps_cb_t cb)
{
	ras_cb = cb;
}

void ras_client_register_ready_cb(ras_client_ready_cb_t cb)
{
	ras_ready_cb = cb;
}

void ras_client_set_realtime(bool enable)
{
	ras_want_realtime = enable;
}

void ras_client_set_cs_role(rtk_bt_le_cs_role_t role)
{
	ras_want_role = role;
}

static void ras_ctx_free(ras_ctx_t *ctx)
{
	void *timer = ctx->timer;

	/* The timer is per slot and outlives the connection, keep the handle across the memset. It is NULL when the client
	 * is being rolled back before the timers were created. */
	if (timer) {
		osif_timer_stop(&timer);
	}
	if (ctx->local_buf) {
		osif_mem_free(ctx->local_buf);
	}
	if (ctx->rd_buf) {
		osif_mem_free(ctx->rd_buf);
	}
	memset(ctx, 0, sizeof(*ctx));
	ctx->timer = timer;
}

uint16_t ras_client_attach_conn(uint16_t conn_handle)
{
	ras_ctx_t *ctx = NULL;
	uint8_t i = 0;
	uint16_t ret = RTK_BT_OK;

	osif_mutex_take(ras_mutex, BT_TIMEOUT_FOREVER);
	if (ras_ctx_find(conn_handle) != NULL) {
		BT_LOGE("[APP] RAS client attach conn %u, already attached\r\n", conn_handle);
		ret = RTK_BT_ERR_ALREADY_IN_PROGRESS;
		goto out;
	}
	for (i = 0; i < RAS_CLIENT_MAX_CONN && ras_ctx[i].used; i++) {
	}
	if (i == RAS_CLIENT_MAX_CONN) {
		BT_LOGE("[APP] RAS client attach conn %u, no free slot\r\n", conn_handle);
		ret = RTK_BT_ERR_NO_RESOURCE;
		goto out;
	}
	ctx = &ras_ctx[i];
	ras_ctx_free(ctx);
	ctx->local_buf = (uint8_t *)osif_mem_alloc(RAM_TYPE_DATA_ON, RAS_CLIENT_LOCAL_BUF_SIZE);
	ctx->rd_buf = (uint8_t *)osif_mem_alloc(RAM_TYPE_DATA_ON, RAS_CLIENT_RD_BUF_SIZE);
	if (ctx->local_buf == NULL || ctx->rd_buf == NULL) {
		BT_LOGE("[APP] RAS client attach conn %u, no memory\r\n", conn_handle);
		ras_ctx_free(ctx);
		ret = RTK_BT_ERR_NO_MEMORY;
		goto out;
	}
	ctx->used = true;
	ctx->conn_handle = conn_handle;
	ctx->cs_role = ras_want_role;
	ctx->xfer_counter = RAS_NO_COUNTER;
	ctx->pending_ready = RAS_NO_COUNTER;
	ctx->drop_proc = RAS_NO_COUNTER;
	ctx->last_decl = -1;
	ctx->step = RAS_STEP_MTU;
	/* A lost result would otherwise leave the client in one of the setup steps for good, there is no timeout in RAS. */
	ras_wait_arm(ctx, RAS_WAIT_SETUP, RAS_CLIENT_SETUP_TIMEOUT_MS);
	/* The MTU result arrives as RTK_BT_GATTC_EVT_MTU_EXCHANGE and starts the discovery. */
	ret = rtk_bt_gattc_exchange_mtu(conn_handle);
	if (ret != RTK_BT_OK) {
		BT_LOGE("[APP] RAS client MTU exchange request failed 0x%x\r\n", ret);
		ras_ctx_free(ctx);
	}
out:
	osif_mutex_give(ras_mutex);
	return ret;
}

uint16_t ras_client_detach_conn(uint16_t conn_handle)
{
	ras_ctx_t *ctx = NULL;

	osif_mutex_take(ras_mutex, BT_TIMEOUT_FOREVER);
	ctx = ras_ctx_find(conn_handle);
	if (ctx != NULL) {
		if (ctx->xfer != RAS_XFER_IDLE) {
			ras_report_error(ctx, ctx->xfer_counter, RAS_CLIENT_ERR_DISCONNECT);
		}
		ras_ctx_free(ctx);
	}
	osif_mutex_give(ras_mutex);
	return RTK_BT_OK;
}

static void ras_on_mtu(rtk_bt_gatt_mtu_exchange_ind_t *m)
{
	ras_ctx_t *ctx = ras_ctx_find(m->conn_handle);

	if (ctx == NULL || ctx->step != RAS_STEP_MTU) {
		BT_LOGE("[APP] RAS client drop MTU result on conn %u in step %u\r\n", m->conn_handle,
				ctx ? ctx->step : 0xFF);
		return;
	}
	if (m->result != RTK_BT_OK) {
		ras_setup_fail(ctx, "MTU exchange");
		return;
	}
	BT_LOGA("[APP] RAS client MTU %u\r\n", m->mtu_size);
	//ras_discover_srv(ctx);
}

rtk_bt_evt_cb_ret_t ras_client_app_callback(uint8_t event, void *data)
{
	ras_ctx_t *ctx = NULL;
	uint16_t conn_handle = 0;

	if (!ras_inited || data == NULL) {
		return RTK_BT_EVT_CB_OK;
	}

	osif_mutex_take(ras_mutex, BT_TIMEOUT_FOREVER);
	switch (event) {
	case RTK_BT_GATTC_EVT_MTU_EXCHANGE:
		ras_on_mtu((rtk_bt_gatt_mtu_exchange_ind_t *)data);
		break;
	case RTK_BT_GATTC_EVT_DISCOVER_RESULT_IND:
		conn_handle = ((rtk_bt_gattc_discover_ind_t *)data)->conn_handle;
		ctx = ras_ctx_find(conn_handle);
		if (ctx) {
			ras_on_discover(ctx, (rtk_bt_gattc_discover_ind_t *)data);
		}
		break;
	case RTK_BT_GATTC_EVT_READ_RESULT_IND:
		conn_handle = ((rtk_bt_gattc_read_ind_t *)data)->conn_handle;
		ctx = ras_ctx_find(conn_handle);
		if (ctx) {
			ras_on_read(ctx, (rtk_bt_gattc_read_ind_t *)data);
		}
		break;
	case RTK_BT_GATTC_EVT_WRITE_RESULT_IND:
		conn_handle = ((rtk_bt_gattc_write_ind_t *)data)->conn_handle;
		if (ras_ctx_find(conn_handle)) {
			ras_on_write((rtk_bt_gattc_write_ind_t *)data);
		}
		break;
	case RTK_BT_GATTC_EVT_CCCD_ENABLE_IND:
	case RTK_BT_GATTC_EVT_CCCD_DISABLE_IND:
		conn_handle = ((rtk_bt_gattc_cccd_update_ind_t *)data)->conn_handle;
		ctx = ras_ctx_find(conn_handle);
		if (ctx) {
			ras_on_cccd(ctx, (rtk_bt_gattc_cccd_update_ind_t *)data, event == RTK_BT_GATTC_EVT_CCCD_ENABLE_IND);
		}
		break;
	case RTK_BT_GATTC_EVT_NOTIFY_IND:
	case RTK_BT_GATTC_EVT_INDICATE_IND:
		conn_handle = ((rtk_bt_gattc_cccd_value_ind_t *)data)->conn_handle;
		ctx = ras_ctx_find(conn_handle);
		if (ctx) {
			ras_on_value(ctx, (rtk_bt_gattc_cccd_value_ind_t *)data);
		}
		break;
	default:
		break;
	}
	osif_mutex_give(ras_mutex);

	return RTK_BT_EVT_CB_OK;
}

#endif /* RTK_BLE_6_0_CS_SUPPORT && !RTK_BLE_MGR_LIB */
