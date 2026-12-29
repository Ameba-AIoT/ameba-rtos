/*
 *******************************************************************************
 * Copyright(c) 2025, Realtek Semiconductor Corporation. All rights reserved.
 *******************************************************************************
 */

#include <stdio.h>
#include <string.h>
#include <osif.h>

#include <rtk_bt_def.h>
#include <rtk_bt_common.h>
#include <rtk_bt_le_gap.h>
#include <rtk_service_config.h>
#include <rtk_bt_att_defs.h>
#include <rtk_bt_gatts.h>
#include <rtk_ras.h>
#include <bt_utils.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT)
/*
 * Real-time and On-demand Ranging Data shall not be enabled at the same time, and an unsupported mode shall be rejected
 * (RAS v1.0 section 2.7). The CCC descriptors of this service are declared with RTK_BT_GATT_CCCD_WRITE_APP, so the adapter forwards
 * each CCC write to ras_cccd_handle() by RTK_BT_GATTS_EVT_WRITE_IND and rejects it with the ATT error returned in
 * rtk_bt_gatts_write_rsp(); when the write is rejected the stack keeps the old CCC value.
 */

#define RTK_BT_UUID_RAS                     BT_UUID_DECLARE_16(RAS_UUID_SRV)                  /*!< Service: Ranging Service. */
#define RTK_BT_UUID_RAS_FEATURES            BT_UUID_DECLARE_16(RAS_UUID_CHAR_FEATURES)        /*!< Characteristic: RAS Features. */
#define RTK_BT_UUID_RAS_REALTIME_RD         BT_UUID_DECLARE_16(RAS_UUID_CHAR_REALTIME_RD)     /*!< Characteristic: Real-time Ranging Data. */
#define RTK_BT_UUID_RAS_ONDEMAND_RD         BT_UUID_DECLARE_16(RAS_UUID_CHAR_ONDEMAND_RD)     /*!< Characteristic: On-demand Ranging Data. */
#define RTK_BT_UUID_RAS_CONTROL_POINT       BT_UUID_DECLARE_16(RAS_UUID_CHAR_CONTROL_POINT)   /*!< Characteristic: RAS Control Point. */
#define RTK_BT_UUID_RAS_RD_READY            BT_UUID_DECLARE_16(RAS_UUID_CHAR_RD_READY)        /*!< Characteristic: Ranging Data Ready. */
#define RTK_BT_UUID_RAS_RD_OVERWRITTEN      BT_UUID_DECLARE_16(RAS_UUID_CHAR_RD_OVERWRITTEN)  /*!< Characteristic: Ranging Data Overwritten. */

/* Attribute indexes in ras_attrs[], the order of the table below must be kept. */
#define RAS_FEATURES_INDEX                  2         /*!< RAS Features characteristic value index. */
#define RAS_REALTIME_RD_VAL_INDEX           4         /*!< Real-time Ranging Data value index. */
#define RAS_REALTIME_RD_CCCD_INDEX          5         /*!< Real-time Ranging Data characteristic CCCD index. */
#define RAS_ONDEMAND_RD_VAL_INDEX           7         /*!< On-demand Ranging Data characteristic value index. */
#define RAS_ONDEMAND_RD_CCCD_INDEX          8         /*!< On-demand Ranging Data characteristic CCCD index. */
#define RAS_CP_VAL_INDEX                    10        /*!< RAS Control Point characteristic value index. */
#define RAS_CP_CCCD_INDEX                   11        /*!< RAS Control Point characteristic CCCD index. */
#define RAS_RD_READY_VAL_INDEX              13        /*!< Ranging Data Ready characteristic value index. */
#define RAS_RD_READY_CCCD_INDEX             14        /*!< Ranging Data Ready characteristic CCCD index. */
#define RAS_RD_OVERWRITTEN_VAL_INDEX        16        /*!< Ranging Data Overwritten characteristic value index. */
#define RAS_RD_OVERWRITTEN_CCCD_INDEX       17        /*!< Ranging Data Overwritten characteristic CCCD index. */

/* Get_Ranging_Data length: Op code(uint8_t) + Ranging Counter(uint16_t) = 3 byte.
 * Ack_Ranging_Data length: Op code(uint8_t) + Ranging Counter(uint16_t) = 3 byte.
 * Abort_Operation length: Op code(uint8_t) = 1 byte.
 * Set_filter length: Op code(uint8_t) + Filter Configuration(uint16_t) = 3 byte.
 * Retrieve_Lost_Ranging_Data length: Op code(uint8_t) + Ranging Counter(uint16_t) + First Segment Index(uint8_t) + FLast Segment Index(uint8_t) = 5 byte. */
#define RAS_CP_WRITE_MAX_LEN                5

/* Number of connections the per connection state is kept for, see RTK_BLE_GAP_MAX_LINKS. */
#define RAS_MAX_CONN                        RTK_BLE_GAP_MAX_LINKS

/* The features this server supports (RAS Table 3.3). */
static const uint32_t ras_features = RAS_FEAT_REALTIME_RD | RAS_FEAT_RETRIEVE_LOST_RD_SEGMENTS | RAS_FEAT_ABORT_OPERATION;

/* Ranging Data buffers, RAS_RD_BUFFERS_PER_CONN for each of the RAS_MAX_ACTIVE_CONN connections. */
static ras_rd_buffer_t ras_bufs[RAS_MAX_ACTIVE_CONN * RAS_RD_BUFFERS_PER_CONN] = {0};
/* Transfer state of the RAS_MAX_ACTIVE_CONN connections that own buffers. */
static ras_conn_ctx_t ras_ctx[RAS_MAX_ACTIVE_CONN] = {0};
/* Sequence number of the last buffer allocation, see ras_buf_alloc(). */
static uint32_t ras_buf_seq = 0;

/* CCC value of each characteristic and connection, a bit mask of RTK_BT_GATT_CCC_NOTIFY and RTK_BT_GATT_CCC_INDICATE. */
static uint8_t ras_realtime_rd_ccc[RAS_MAX_CONN] = {0};
static uint8_t ras_ondemand_rd_ccc[RAS_MAX_CONN] = {0};
static uint8_t ras_cp_ccc[RAS_MAX_CONN] = {0};
static uint8_t ras_rd_ready_ccc[RAS_MAX_CONN] = {0};
static uint8_t ras_rd_overwritten_ccc[RAS_MAX_CONN] = {0};

static rtk_bt_gatt_attr_t ras_attrs[] = {
	/* Primary Service: Ranging Service */
	RTK_BT_GATT_PRIMARY_SERVICE(RTK_BT_UUID_RAS),

	/* Characteristic: RAS Features */
	RTK_BT_GATT_CHARACTERISTIC(RTK_BT_UUID_RAS_FEATURES,
							   RTK_BT_GATT_CHRC_READ,
							   RTK_BT_GATT_PERM_READ_ENCRYPT),

	/* Characteristic: Real-time Ranging Data */
	RTK_BT_GATT_CHARACTERISTIC(RTK_BT_UUID_RAS_REALTIME_RD,
							   RTK_BT_GATT_CHRC_INDICATE | RTK_BT_GATT_CHRC_NOTIFY,
							   RTK_BT_GATT_PERM_NONE),

	RTK_BT_GATT_ATTRIBUTE(BT_UUID_GATT_CCC, RTK_BT_GATT_PERM_READ_ENCRYPT | RTK_BT_GATT_PERM_WRITE_ENCRYPT, \
						  0, 0, RTK_BT_GATT_CCCD_WRITE_APP),

	/* Characteristic: On-demand Ranging Data */
	RTK_BT_GATT_CHARACTERISTIC(RTK_BT_UUID_RAS_ONDEMAND_RD, \
							   RTK_BT_GATT_CHRC_INDICATE | RTK_BT_GATT_CHRC_NOTIFY, \
							   RTK_BT_GATT_PERM_NONE),

	RTK_BT_GATT_ATTRIBUTE(BT_UUID_GATT_CCC, RTK_BT_GATT_PERM_READ_ENCRYPT | RTK_BT_GATT_PERM_WRITE_ENCRYPT, \
						  0, 0, RTK_BT_GATT_CCCD_WRITE_APP),

	/* Characteristic: RAS Control Point */
	RTK_BT_GATT_CHARACTERISTIC(RTK_BT_UUID_RAS_CONTROL_POINT,
							   RTK_BT_GATT_CHRC_WRITE_WITHOUT_RESP | RTK_BT_GATT_CHRC_INDICATE,
							   RTK_BT_GATT_PERM_WRITE_ENCRYPT),
	RTK_BT_GATT_ATTRIBUTE(BT_UUID_GATT_CCC, RTK_BT_GATT_PERM_READ_ENCRYPT | RTK_BT_GATT_PERM_WRITE_ENCRYPT, \
						  0, 0, RTK_BT_GATT_CCCD_WRITE_APP),

	/* Characteristic: Ranging Data Ready */
	RTK_BT_GATT_CHARACTERISTIC(RTK_BT_UUID_RAS_RD_READY,
							   RTK_BT_GATT_CHRC_INDICATE,
							   RTK_BT_GATT_PERM_NONE),
	RTK_BT_GATT_ATTRIBUTE(BT_UUID_GATT_CCC, RTK_BT_GATT_PERM_READ_ENCRYPT | RTK_BT_GATT_PERM_WRITE_ENCRYPT, \
						  0, 0, RTK_BT_GATT_CCCD_WRITE_APP),

	/* Characteristic: Ranging Data Overwritten */
	RTK_BT_GATT_CHARACTERISTIC(RTK_BT_UUID_RAS_RD_OVERWRITTEN,
							   RTK_BT_GATT_CHRC_INDICATE,
							   RTK_BT_GATT_PERM_NONE),
	RTK_BT_GATT_ATTRIBUTE(BT_UUID_GATT_CCC, RTK_BT_GATT_PERM_READ_ENCRYPT | RTK_BT_GATT_PERM_WRITE_ENCRYPT, \
						  0, 0, RTK_BT_GATT_CCCD_WRITE_APP),
};

static struct rtk_bt_gatt_service ras_srv = RTK_BT_GATT_SERVICE(ras_attrs, RAS_SRV_ID);

/* ---- Per connection state and Ranging Data buffers ---- */

static ras_conn_ctx_t *ras_ctx_find(uint16_t conn_handle)
{
	uint8_t i = 0;

	for (i = 0; i < RAS_MAX_ACTIVE_CONN; i++) {
		if (ras_ctx[i].conn_handle == conn_handle) {
			return &ras_ctx[i];
		}
	}
	return NULL;
}

/* Find the state of a connection, or take a free one. NULL means the connection has no buffers, see RAS_MAX_ACTIVE_CONN. */
static ras_conn_ctx_t *ras_ctx_get(uint16_t conn_handle)
{
	ras_conn_ctx_t *ctx = ras_ctx_find(conn_handle);
	uint8_t i = 0;

	if (ctx) {
		return ctx;
	}
	for (i = 0; i < RAS_MAX_ACTIVE_CONN; i++) {
		if (ras_ctx[i].conn_handle == RAS_CONN_FREE) {
			ctx = &ras_ctx[i];
			ctx->state = RAS_STATE_IDLE;
			ctx->active_buf = NULL;
			ctx->read_cursor = 0;
			ctx->lost_mode = false;
			ctx->realtime = false;
			ctx->tx_power_valid = 0;
			ctx->conn_handle = conn_handle;
			ctx->seg_counter = 0;
			ctx->ready_counter = RAS_STATUS_NONE;
			ctx->overwritten_counter = RAS_STATUS_NONE;
			ctx->dropped_counter = RAS_STATUS_NONE;
			if (rtk_bt_le_gap_get_conn_id(conn_handle, &ctx->conn_id) != RTK_BT_OK) {
				ctx->conn_handle = RAS_CONN_FREE;
				return NULL;
			}
			return ctx;
		}
	}
	return NULL;
}

/* Mark a buffer as free: the connection no longer owns it and its Ranging Data is gone. */
static void ras_buf_release(ras_rd_buffer_t *buf)
{
	buf->conn_handle = RAS_CONN_FREE;
	buf->ready = false;
	buf->busy = false;
	buf->len = 0;
}

/* Find the Ranging Data of a connection by Ranging Counter, only complete data. */
static ras_rd_buffer_t *ras_buf_find_ready(uint16_t conn_handle, uint16_t counter)
{
	uint8_t i = 0;

	for (i = 0; i < ARRAY_SIZE_RAS(ras_bufs); i++) {
		if (ras_bufs[i].conn_handle == conn_handle && ras_bufs[i].ready && ras_bufs[i].ranging_counter == counter) {
			return &ras_bufs[i];
		}
	}
	return NULL;
}

/* Return the buffer that is being written for the connection, NULL if there is none. */
static ras_rd_buffer_t *ras_buf_find_busy(uint16_t conn_handle)
{
	uint8_t i = 0;

	for (i = 0; i < ARRAY_SIZE_RAS(ras_bufs); i++) {
		if (ras_bufs[i].conn_handle == conn_handle && ras_bufs[i].busy) {
			return &ras_bufs[i];
		}
	}
	return NULL;
}

static void ras_cp_abort_transfer(ras_conn_ctx_t *ctx, uint8_t rsp_value);
static void ras_status_indicate(ras_conn_ctx_t *ctx, uint8_t index, uint16_t counter);

/* Take a buffer for a new procedure of the connection, see RAS_DESIGN_zh.md section 7.
 * 1. a free buffer while the connection owns fewer than RAS_RD_BUFFERS_PER_CONN;
 * 2. otherwise the oldest buffer of the connection, even if it is being sent. The transfer is interrupted first and answered with
 *    Procedure Not Completed (RAS 3.3.2.1), then Ranging Data Overwritten is indicated for its counter (RAS 2.7.2.2);
 * 3. NULL if there is nothing to reuse. A buffer that is still being written belongs to the current procedure and is never reused. */
static ras_rd_buffer_t *ras_buf_alloc(ras_conn_ctx_t *ctx)
{
	ras_rd_buffer_t *free_buf = NULL;
	ras_rd_buffer_t *oldest = NULL;
	uint8_t owned = 0;
	uint8_t i = 0;

	for (i = 0; i < ARRAY_SIZE_RAS(ras_bufs); i++) {
		ras_rd_buffer_t *buf = &ras_bufs[i];

		if (buf->conn_handle == RAS_CONN_FREE) {
			if (free_buf == NULL) {
				free_buf = buf;
			}
		} else if (buf->conn_handle == ctx->conn_handle) {
			owned++;
			if (!buf->busy && (oldest == NULL || buf->seq < oldest->seq)) {
				oldest = buf;
			}
		}
	}

	if (owned < RAS_RD_BUFFERS_PER_CONN && free_buf != NULL) {
		free_buf->conn_handle = ctx->conn_handle;
		free_buf->seq = ++ras_buf_seq;
		return free_buf;
	}

	if (oldest == NULL) {
		return NULL;
	}

	/* The old data was not acknowledged, otherwise its buffer would have been released. */
	if (ctx->active_buf == oldest) {
		ras_cp_abort_transfer(ctx, RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED);
	}
	ctx->overwritten_counter = oldest->ranging_counter;
	ras_status_indicate(ctx, RAS_RD_OVERWRITTEN_VAL_INDEX, oldest->ranging_counter);

	ras_buf_release(oldest);
	oldest->conn_handle = ctx->conn_handle;
	oldest->seq = ++ras_buf_seq;
	return oldest;
}

/* Return the CCC table of an attribute index, or NULL if the index is not a CCC descriptor of the service. */
static uint8_t *ras_ccc_table(uint16_t index)
{
	switch (index) {
	case RAS_REALTIME_RD_CCCD_INDEX:
		return ras_realtime_rd_ccc;
	case RAS_ONDEMAND_RD_CCCD_INDEX:
		return ras_ondemand_rd_ccc;
	case RAS_CP_CCCD_INDEX:
		return ras_cp_ccc;
	case RAS_RD_READY_CCCD_INDEX:
		return ras_rd_ready_ccc;
	case RAS_RD_OVERWRITTEN_CCCD_INDEX:
		return ras_rd_overwritten_ccc;
	default:
		return NULL;
	}
}

static void ras_cp_abort_transfer(ras_conn_ctx_t *ctx, uint8_t rsp_value);

/* CCC write of a characteristic of the service: store the value for the connection, drop it if it would enable the other Ranging Data
 * mode at the same time, and stop the transfer whose mode was disabled. */
static uint8_t ras_cccd_handle(rtk_bt_gatts_write_ind_t *p_cccd_ind)
{
	uint8_t conn_id = 0;
	uint8_t *table = ras_ccc_table(p_cccd_ind->index);
	uint16_t value = 0;

	if (table == NULL || rtk_bt_le_gap_get_conn_id(p_cccd_ind->conn_handle, &conn_id) != RTK_BT_OK ||
		conn_id >= RAS_MAX_CONN || p_cccd_ind->len != 2) {
		return RAS_ATT_ERR_WRITE_REQUEST_REJECTED;
	}

	value = p_cccd_ind->value[0] + (p_cccd_ind->value[1] << 8);
	BT_LOGA("[APP] RAS cccd, index: %d, value: 0x%x\r\n", p_cccd_ind->index, value);

	table[conn_id] = value & (RTK_BT_GATT_CCC_NOTIFY | RTK_BT_GATT_CCC_INDICATE);

	if (p_cccd_ind->index != RAS_REALTIME_RD_CCCD_INDEX && p_cccd_ind->index != RAS_ONDEMAND_RD_CCCD_INDEX) {
		return 0;
	}
	/* Real-time and On-demand Ranging Data shall not be enabled at the same time, see RAS v1.0 section 2.7.
	 * The write cannot be rejected, so the entry just written is cleared and the conflicting mode is not used. */
	if (ras_realtime_rd_ccc[conn_id] && ras_ondemand_rd_ccc[conn_id]) {
		table[conn_id] = 0;
		BT_LOGE("[APP] Error:RAS real-time and on-demand ranging data are both enabled\r\n");
		return RAS_ATT_ERR_CCC_IMPROPERLY_CONFIGURED;
	}

	/* A mode was disabled while its data is being sent or waits for the ACK: the rest is not sent. The client may enable the other mode
	 * next, which needs an idle connection. On-demand data stays ready, it can be requested again after On-demand is enabled. */
	if (table[conn_id] == 0) {
		ras_conn_ctx_t *ctx = ras_ctx_find(p_cccd_ind->conn_handle);

		if (ctx && ctx->state != RAS_STATE_IDLE && ctx->realtime == (p_cccd_ind->index == RAS_REALTIME_RD_CCCD_INDEX)) {
			ras_cp_abort_transfer(ctx, RAS_CP_RSP_VAL_SUCCESS);
		}
	}

	return 0;
}

/* Send an indication on a characteristic of the service. The data is copied by the stack. */
static uint16_t ras_indicate(uint16_t conn_handle, uint16_t index, const void *data, uint16_t len)
{
	rtk_bt_gatts_ntf_and_ind_param_t param = {0};

	param.app_id = RAS_SRV_ID;
	param.conn_handle = conn_handle;
	param.index = index;
	param.data = data;
	param.len = len;
	return rtk_bt_gatts_indicate(&param);
}

/* Send an indication of the RAS Control Point: Response Code Op Code (0x02) and the Response Code Value as its only Parameter
 * (RAS Table 3.11). The frame does not say which command it answers, the client relies on one command being active at a time.
 * Returns RTK_BT_OK if the indication was handed to the stack. */
static uint16_t ras_cp_send_response_code(uint16_t conn_handle, uint8_t conn_id, uint8_t rsp_value)
{
	uint8_t rsp[2] = {0};
	uint16_t ret = 0;

	if (!(ras_cp_ccc[conn_id] & RTK_BT_GATT_CCC_INDICATE)) {
		return RTK_BT_ERR_STATE_INVALID;
	}

	rsp[0] = RAS_CP_RSP_RESPONSE_CODE;
	rsp[1] = rsp_value;

	ret = ras_indicate(conn_handle, RAS_CP_VAL_INDEX, rsp, sizeof(rsp));
	if (ret != RTK_BT_OK) {
		BT_LOGE("[APP] RAS control point response indicate failed, err: 0x%x\r\n", ret);
	}
	return ret;
}

/* ---- Transfer of Ranging Data, see RAS_DESIGN_zh.md section 8 ---- */

/* Whether the client enabled notifications or indications of the On-demand Ranging Data characteristic. Both Ranging Data modes are off
 * until their CCC is written, and only one of them can be on (RAS v1.0 section 2.7). */
static bool ras_ondemand_enabled(const ras_conn_ctx_t *ctx)
{
	return ras_ondemand_rd_ccc[ctx->conn_id] != 0;
}

/* Indicate a Ranging Counter on Ranging Data Ready or Ranging Data Overwritten, only if the client enabled indications.
 * Both are On-demand only: not indicated in Real-time mode, where a Ranging Data Ready is forbidden and Overwritten must not be sent
 * (RAS 2.7.1, 3.2.3.1). They are not indicated unless On-demand is enabled. */
static void ras_status_indicate(ras_conn_ctx_t *ctx, uint8_t index, uint16_t counter)
{
	uint8_t ccc = (index == RAS_RD_READY_VAL_INDEX) ? ras_rd_ready_ccc[ctx->conn_id] : ras_rd_overwritten_ccc[ctx->conn_id];
	uint8_t le[2] = {(uint8_t)counter, (uint8_t)(counter >> 8)};

	if (!ras_ondemand_enabled(ctx) || !(ccc & RTK_BT_GATT_CCC_INDICATE)) {
		return;
	}
	if (ras_indicate(ctx->conn_handle, index, le, sizeof(le)) != RTK_BT_OK) {
		BT_LOGE("[APP] RAS status indicate failed, index %d\r\n", index);
	}
}

/* Indicate a Ranging Counter on Ranging Data Ready, nothing is sent unless the client enabled it. */
static void ras_ready_indicate(ras_conn_ctx_t *ctx, uint16_t counter)
{
	ras_status_indicate(ctx, RAS_RD_READY_VAL_INDEX, counter);
}

/* Send one segment of the active buffer. Notify is used if the client enabled it, else Indicate (RAS 3.2.4.1).
 * Returns RTK_BT_OK if the segment was handed to the stack; ctx->read_cursor is advanced only then. */
static uint16_t ras_send_segment(ras_conn_ctx_t *ctx, bool *last)
{
	rtk_bt_gatts_ntf_and_ind_param_t param = {0};
	ras_rd_buffer_t *buf = ctx->active_buf;
	uint8_t seg[RAS_SEG_MAX_LEN];
	uint16_t remain = buf->len - ctx->read_cursor;
	uint16_t n = remain < ctx->seg_payload ? remain : ctx->seg_payload;
	uint16_t ret = 0;
	/* Segment Header of each Ranging Data segment, not contaim in ctx->active_buf. */
	seg[0] = (uint8_t)((ctx->seg_counter & RAS_SEG_COUNTER_MASK) << 2);
	if (ctx->read_cursor == 0) {
		seg[0] |= RAS_SEG_FIRST;
	}
	*last = (n == remain);
	if (*last) {
		seg[0] |= RAS_SEG_LAST;
	}
	memcpy(&seg[RAS_SEG_HDR_LEN], &buf->body[ctx->read_cursor], n);

	param.app_id = RAS_SRV_ID;
	param.conn_handle = ctx->conn_handle;
	param.index = ctx->realtime ? RAS_REALTIME_RD_VAL_INDEX : RAS_ONDEMAND_RD_VAL_INDEX;
	param.data = seg;
	param.len = n + RAS_SEG_HDR_LEN;
	if ((ctx->realtime ? ras_realtime_rd_ccc[ctx->conn_id] : ras_ondemand_rd_ccc[ctx->conn_id]) & RTK_BT_GATT_CCC_NOTIFY) {
		ret = rtk_bt_gatts_notify(&param);
	} else {
		ret = rtk_bt_gatts_indicate(&param);
	}
	if (ret == RTK_BT_OK) {
		ctx->read_cursor += n;
		ctx->seg_counter = (ctx->seg_counter + 1) & RAS_SEG_COUNTER_MASK;
		ctx->inflight ++;
	}
	return ret;
}

/* Stop the ACK timer of the connection, if one is running. */
static void ras_ack_timer_stop(ras_conn_ctx_t *ctx)
{
	if (ctx->ack_timer) {
		osif_timer_stop(&ctx->ack_timer);
	}
}

/* The transfer failed or was interrupted: clear the transfer state, keep the data ready (RAS 3.3.4), and answer rsp_value on the
 * Control Point if it is not RAS_CP_RSP_VAL_SUCCESS. Failing to send the answer only logs, the link is probably gone. */
static void ras_cp_abort_transfer(ras_conn_ctx_t *ctx, uint8_t rsp_value)
{
	ras_ack_timer_stop(ctx);
	/* Real-time Ranging Data is deleted once sent or given up, nobody can ask for it again. */
	if (ctx->active_buf && ctx->realtime) {
		ras_buf_release(ctx->active_buf);
	}
	ctx->active_buf = NULL;
	ctx->read_cursor = 0;
	ctx->state = RAS_STATE_IDLE;
	/* Real-time mode has no Control Point procedure to answer. */
	if (rsp_value != RAS_CP_RSP_VAL_SUCCESS && !ctx->realtime) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, rsp_value);
	}
	ctx->lost_mode = false;
	ctx->realtime = false;
}

/* Send the next segment, or Complete_Ranging_Data after the last one. */
static void ras_transfer_next(ras_conn_ctx_t *ctx)
{
	bool last = false;
	uint16_t ret = 0;

	if (ctx->state != RAS_STATE_SENDING || ctx->active_buf == NULL) {
		return;
	}
	ret = ras_send_segment(ctx, &last);
	if (ret != RTK_BT_OK) {
		BT_LOGE("[APP] RAS segment send failed, err: 0x%x\r\n", ret);
		ras_cp_abort_transfer(ctx, RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED);
	} else if (last || (ctx->lost_mode && ctx->read_cursor >= ctx->lost_end)) {
		ctx->last_sent = true;
	}
}

/* The completion event of a segment: send the next one, or Complete_Ranging_Data after the last one, then start the ACK timer.
 * The timer starts after Complete, not before (RAS 3.3.4). */
static void ras_transfer_on_complete(ras_conn_ctx_t *ctx)
{
	uint8_t rsp[5] = {0};
	uint8_t rsp_len = 3;

	if (ctx->state != RAS_STATE_SENDING || ctx->active_buf == NULL) {
		return;
	}
	if (!ctx->last_sent) {
		ras_transfer_next(ctx);
		return;
	}
	if (ctx->realtime) {
		/* No Complete_Ranging_Data and no ACK: the data is deleted when the last segment is out (RAS 3.2.3.1). */
		ras_buf_release(ctx->active_buf);
		ctx->active_buf = NULL;
		ctx->read_cursor = 0;
		ctx->last_sent = false;
		ctx->realtime = false;
		ctx->state = RAS_STATE_IDLE;
		return;
	}

	rsp[0] = ctx->lost_mode ? RAS_CP_RSP_COMPLETE_LOST_SEGMENT : RAS_CP_RSP_COMPLETE_RANGING_DATA;
	rsp[1] = (uint8_t)ctx->active_buf->ranging_counter;
	rsp[2] = (uint8_t)(ctx->active_buf->ranging_counter >> 8);
	rsp_len = 3;
	if (ctx->lost_mode) {
		rsp[3] = ctx->lost_first;
		rsp[4] = ctx->lost_last;
		rsp_len += 2;
	}
	if (ras_indicate(ctx->conn_handle, RAS_CP_VAL_INDEX, rsp, rsp_len) != RTK_BT_OK) {
		BT_LOGE("[APP] RAS complete indicate failed\r\n");
		ras_cp_abort_transfer(ctx, RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED);
		return;
	}
	ctx->lost_mode = false;
	ctx->state = RAS_STATE_WAIT_ACK;
	if (ctx->ack_timer) {
		osif_timer_restart(&ctx->ack_timer, RAS_ACK_TIMEOUT_MS);
	}
}

/* ACK timer. It runs in the FreeRTOS timer service task, where nothing may block, and the state it would change is also changed by
 * the event task. So it only sets a flag, the event task acts on it in ras_ack_expired_check() (RAS_DESIGN_zh.md 8.3).
 * The callback argument is the handle of the timer that expired, which is the one stored in ctx->ack_timer. */
static void ras_ack_timeout_cb(void *timer)
{
	uint8_t i = 0;

	for (i = 0; i < RAS_MAX_ACTIVE_CONN; i++) {
		if (ras_ctx[i].ack_timer != NULL && ras_ctx[i].ack_timer == timer) {
			ras_ctx[i].ack_expired = true;
		}
	}
}

/* The ACK did not come in time: the transfer failed and the Ranging Data is deleted, nothing is sent to the client (RAS 3.3.4). Deleting
 * follows the reference implementation, and keeps the data no longer than the 10 s of RAP 3.2.1. No Overwritten is indicated. */
static void ras_ack_expired_check(ras_conn_ctx_t *ctx)
{
	if (!ctx->ack_expired) {
		return;
	}
	ctx->ack_expired = false;
	if (ctx->state != RAS_STATE_WAIT_ACK) {
		return;
	}
	BT_LOGE("[APP] RAS no ACK in %d ms, transfer failed\r\n", RAS_ACK_TIMEOUT_MS);
	if (ctx->active_buf) {
		ras_buf_release(ctx->active_buf);
	}
	ctx->active_buf = NULL;
	ctx->read_cursor = 0;
	ctx->last_sent = false;
	ctx->state = RAS_STATE_IDLE;
}

/* Data octets of a segment from the current ATT_MTU. It is read for every transfer, the MTU can change between two transfers.
 * A segment carries at most ATT_MTU - 4 data octets (RAS 3.2.2), plus the Segmentation Header they fill the ATT_MTU - 3 octets that
 * a notification or an indication can take (rtk_bt_gatts.h). */
static uint16_t ras_seg_payload(const ras_conn_ctx_t *ctx, uint16_t *mtu_out)
{
	uint16_t mtu = 0;

	if (rtk_bt_le_gap_get_mtu_size(ctx->conn_handle, &mtu) != RTK_BT_OK || mtu < 23) {
		mtu = 23;
	}
	*mtu_out = mtu;
	if (mtu > RAS_ATT_MTU_MAX) {
		mtu = RAS_ATT_MTU_MAX;
	}
	/* The ATT header of the notification or the indication and the Segmentation Header are not data. */
	return (uint16_t)(mtu - RAS_ATT_HDR_LEN - RAS_SEG_HDR_LEN);
}

/* Get_Ranging_Data, see RAS_DESIGN_zh.md 8.1. Returns after the first segment is handed to the stack. */
static void ras_cp_get_ranging_data(ras_conn_ctx_t *ctx, uint16_t counter)
{
	uint16_t mtu = 0;
	uint16_t payload = 0;
	ras_rd_buffer_t *buf = NULL;

	/* The data cannot be sent if the client did not enable On-demand Ranging Data. */
	if (!ras_ondemand_enabled(ctx)) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return;
	}
	buf = ras_buf_find_ready(ctx->conn_handle, counter);
	if (buf == NULL) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		return;
	}

	payload = ras_seg_payload(ctx, &mtu);
	if (mtu < 247) {
		BT_LOGE("[APP] RAS ATT_MTU %d is below 247, the transfer needs many segments\r\n", mtu);
	}

	/* Answer Get with Success before the first segment. The specification does not require it (RAS 3.3.2.1 only asks for
	 * Complete_Ranging_Data after the data), it follows the reference server (ncs ras_rrsp.c:755) for the Nordic client:
	 * - the client takes the first Response Code after its Get as the reply to that Get (ras_rreq.c:293). Without Success it stays in
	 *   GET_RD_WRITTEN, and a Procedure Not Completed during the transfer would be taken for the reply to Get and reported as a
	 *   failed Get (-ENOENT) and not as an interrupted transfer (-EACCES, ras_rreq.c:280).
	 * - the data segments are received without it, so the transfer would still work, but along a different client path.
	 * Cost: one more indication on the Control Point, which the client confirms, and one more ATT request while the first segment is
	 * sent. To send the data directly, remove this call. */
	if (ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_SUCCESS) != RTK_BT_OK) {
		return;
	}

	ctx->active_buf = buf;
	ctx->lost_mode = false;
	ctx->read_cursor = 0;
	ctx->last_sent = false;
	ctx->seg_counter = 0;
	ctx->seg_payload = payload;
	ctx->state = RAS_STATE_SENDING;
	/* A segment of an interrupted transfer may still be outstanding (inflight > 0 does not mean a transfer is running). The stack does
	 * not say which segment a completion event belongs to, so the first segment waits for that completion, see the completion event. */
	if (ctx->inflight == 0) {
		ras_transfer_next(ctx);
	}
}

/* Abort_Operation (RAS 3.3.2.5): stop the Get or Retrieve Lost transfer, also while it waits for the ACK, and flush the segments that
 * are still to be sent. The ACK timer is stopped and the state returns to idle. Success is indicated at once.
 * A segment that was handed to the stack already cannot be called back, and its completion event is not waited for: it is the stack's
 * to finish. Its completion event is still counted by inflight, so the first segment of a following Get waits for it.
 * Unlike an ACK timeout, which deletes the Ranging Data, the Ranging Data stays ready here: the client may ask for it again with Get,
 * which starts at the first segment.
 * Not reached in Real-time mode, the Control Point accepts only Set_Filter there. */
static void ras_cp_abort_operation(ras_conn_ctx_t *ctx)
{
	ras_ack_timer_stop(ctx);
	ctx->active_buf = NULL;
	ctx->read_cursor = 0;
	ctx->last_sent = false;
	ctx->lost_mode = false;
	ctx->state = RAS_STATE_IDLE;

	ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_SUCCESS);
}

/* Real-time Ranging Data (RAS 3.2.3.1): the data of a completed procedure is sent at once, without Ranging Data Ready or a Control Point
 * procedure. Data that is still being sent is dropped for the new data, without Ranging Data Overwritten. A segment of the dropped
 * data may still be outstanding: the first segment of the new data then waits for its completion, so that one segment is outstanding. */
static void ras_rt_start(ras_conn_ctx_t *ctx, ras_rd_buffer_t *buf)
{
	uint16_t mtu = 0;

	if (ctx->state == RAS_STATE_SENDING && ctx->realtime) {
		ras_cp_abort_transfer(ctx, RAS_CP_RSP_VAL_SUCCESS);
	}
	if (ctx->state != RAS_STATE_IDLE) {
		ras_buf_release(buf);
		return;
	}
	ctx->active_buf = buf;
	ctx->realtime = true;
	ctx->lost_mode = false;
	ctx->read_cursor = 0;
	ctx->last_sent = false;
	ctx->seg_counter = 0;
	ctx->seg_payload = ras_seg_payload(ctx, &mtu);
	ctx->state = RAS_STATE_SENDING;
	if (ctx->inflight == 0) {
		ras_transfer_next(ctx);
	}
}

/* Retrieve_Lost_Ranging_Data_Segments (RAS 3.3.2.3): send the segments First..Last of the transfer that just completed again, then
 * Complete Lost Ranging Data Segment. The segment boundaries follow from the body and the payload size of that transfer, which is
 * still in the context. Only the last 64 segments can be named, a Segment Index is a Rolling Segment Counter value (RAS_DESIGN_zh.md 8.2). */
static void ras_cp_retrieve_lost(ras_conn_ctx_t *ctx, uint16_t counter, uint8_t first, uint8_t last)
{
	ras_rd_buffer_t *buf = NULL;
	uint32_t total = 0, win = 0, first_k = 0, last_k = 0;

	if (first > RAS_SEG_COUNTER_MASK || (last != 0xFF && last > RAS_SEG_COUNTER_MASK)) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return;
	}
	buf = ras_buf_find_ready(ctx->conn_handle, counter);
	if (buf == NULL) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		return;
	}
	/* Allowed only after Get for this Ranging Counter and its Complete_Ranging_Data (or an earlier retransmission's Complete Lost). */
	if (!ras_ondemand_enabled(ctx) || ctx->state != RAS_STATE_WAIT_ACK || ctx->active_buf != buf) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return;
	}

	/* A Segment Index is a 6 bit Rolling Segment Counter value, so it names a segment only within 64 segments. If the Ranging Data is
	 * segmented to more than 64 segments, the client has no way to retrieve a lost segment with an index above 63 (RAP v1.0 4.1). Avoid
	 * it: a larger ATT_MTU needs fewer segments, the client is expected to update it (RAP 4.1), see the warning for ATT_MTU below 247.
	 * If it happens, only the last 64 segments can be requested, and a request is taken to name the segment in that window whose counter
	 * equals the index. The server cannot tell which round of the counter the client lost, so a request for an earlier segment is NOT
	 * refused: it is answered with the segment of the window that has the same counter value, and the Complete Lost Ranging Data Segment
	 * echoes the requested indexes. The client then holds a wrong segment and does not know it (RAS_DESIGN_zh.md 14.5). */
	total = ((uint32_t)buf->len + ctx->seg_payload - 1) / ctx->seg_payload;
	win = total > RAS_SEG_COUNTER_MASK + 1 ? total - (RAS_SEG_COUNTER_MASK + 1) : 0;
	first_k = win + (((uint32_t)first - (win & RAS_SEG_COUNTER_MASK)) & RAS_SEG_COUNTER_MASK);
	if (last == 0xFF) {
		last_k = total - 1;
	} else {
		last_k = first_k + (((uint32_t)last - first) & RAS_SEG_COUNTER_MASK);
	}
	if (first_k >= total || last_k >= total) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		return;
	}

	ras_ack_timer_stop(ctx);
	ctx->lost_mode = true;
	ctx->lost_first = first;
	ctx->lost_last = (uint8_t)(last_k & RAS_SEG_COUNTER_MASK);
	ctx->read_cursor = (uint16_t)(first_k * ctx->seg_payload);
	ctx->lost_end = (uint16_t)((last_k + 1) * ctx->seg_payload < buf->len ? (last_k + 1) * ctx->seg_payload : buf->len);
	ctx->seg_counter = (uint8_t)(first_k & RAS_SEG_COUNTER_MASK);
	ctx->last_sent = false;
	ctx->state = RAS_STATE_SENDING;
	ras_transfer_next(ctx);
}

/* ACK_Ranging_Data (RAS 3.3.2.2): the Ranging Data of the transfer that waits for its ACK is deleted. An ACK for another Ranging
 * Counter, or one that arrives while no transfer waits, is ignored: it must not end another transfer or stop its ACK timer. */
static void ras_cp_ack_ranging_data(ras_conn_ctx_t *ctx, uint16_t counter)
{
	ras_rd_buffer_t *buf = ras_buf_find_ready(ctx->conn_handle, counter);

	if (buf == NULL) {
		ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		return;
	}
	if (ctx->active_buf != buf) {
		BT_LOGE("[APP] RAS ACK for procedure %d, no transfer waits for it\r\n", counter);
		return;
	}

	ras_ack_timer_stop(ctx);
	ctx->active_buf = NULL;
	ctx->read_cursor = 0;
	ctx->last_sent = false;
	ctx->state = RAS_STATE_IDLE;
	ras_buf_release(buf);
	ras_cp_send_response_code(ctx->conn_handle, ctx->conn_id, RAS_CP_RSP_VAL_SUCCESS);
}

/* Dispatch a write of the RAS Control Point (RAS 3.3.2). The characteristic is Write Without Response, so an ATT error reaches only a
 * client that did not expect a response: a command that is rejected here is answered with a Response Code on the Control Point instead
 * (RAS 3.3.3). Returns the ATT error of the write, 0 once the command was accepted and its answer, if any, is sent. */
static uint8_t ras_cp_write_handle(rtk_bt_gatts_write_ind_t *p_write_ind)
{
	ras_conn_ctx_t *ctx = NULL;
	uint8_t conn_id = 0;
	uint8_t op_code = 0;
	uint16_t counter = 0;

	if (rtk_bt_le_gap_get_conn_id(p_write_ind->conn_handle, &conn_id) != RTK_BT_OK || conn_id >= RAS_MAX_CONN) {
		return RAS_ATT_ERR_WRITE_REQUEST_REJECTED;
	}

	/* The client shall have enabled the indication of the RAS Control Point, see RAS v1.0 section 2.4. */
	if (!(ras_cp_ccc[conn_id] & RTK_BT_GATT_CCC_INDICATE)) {
		return RAS_ATT_ERR_CCC_IMPROPERLY_CONFIGURED;
	}

	op_code = p_write_ind->value[0];
	BT_LOGA("[APP] RAS control point write, op code: 0x%02x, len: %d\r\n", op_code, p_write_ind->len);

	/* The characteristic is Write Without Response, an ATT error never reaches the client, so answer on the Control Point (3.3.3). */
	if (p_write_ind->len > RAS_CP_WRITE_MAX_LEN) {
		ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return 0;
	}

	/* A connection that has no buffers can still be answered. */
	ctx = ras_ctx_get(p_write_ind->conn_handle);
	if (ctx) {
		ras_ack_expired_check(ctx);
	}

	/* With Real-time Ranging Data enabled the Control Point is limited to the Ranging Data filtering configuration (RAS 3.2.3.1). The
	 * specification gives no Response Code for the others, Invalid Parameter follows the reference implementation. */
	if (ras_realtime_rd_ccc[conn_id] && op_code != RAS_CP_OP_SET_FILTER) {
		ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return 0;
	}

	/* Order of the checks: length of the parameters, then busy, then supported Op Code (RAS_DESIGN_zh.md 8.1). */
	if ((op_code == RAS_CP_OP_GET_RANGING_DATA || op_code == RAS_CP_OP_ACK_RANGING_DATA) && p_write_ind->len != 3) {
		ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return 0;
	}
	if (op_code == RAS_CP_OP_RETRIEVE_LOST_SEGMENTS && p_write_ind->len != 5) {
		ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_INVALID_PARAMETER);
		return 0;
	}
	/* A new Retrieve_Lost request while a retransmission runs is ignored, not answered (RAS 3.3.2.3). */
	if (ctx && ctx->state == RAS_STATE_SENDING && ctx->lost_mode && op_code == RAS_CP_OP_RETRIEVE_LOST_SEGMENTS) {
		return 0;
	}
	/* While a transfer runs every command except Abort is answered with Server Busy (RAS 3.3.2.1). ACK_Ranging_Data is the end of the
	 * transfer after Complete_Ranging_Data was sent, so it is accepted in that state. */
	if (ctx && ctx->state != RAS_STATE_IDLE && op_code != RAS_CP_OP_ABORT_OPERATION &&
		!(ctx->state == RAS_STATE_WAIT_ACK && (op_code == RAS_CP_OP_ACK_RANGING_DATA || op_code == RAS_CP_OP_RETRIEVE_LOST_SEGMENTS))) {
		ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_SERVER_BUSY);
		return 0;
	}

	counter = (p_write_ind->len >= 3) ? (uint16_t)(p_write_ind->value[1] | (p_write_ind->value[2] << 8)) : 0;
	switch (op_code) {
	case RAS_CP_OP_GET_RANGING_DATA:
		if (ctx == NULL) {
			ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		} else {
			ras_cp_get_ranging_data(ctx, counter);
		}
		break;
	case RAS_CP_OP_ACK_RANGING_DATA:
		if (ctx == NULL) {
			ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		} else {
			ras_cp_ack_ranging_data(ctx, counter);
		}
		break;
	case RAS_CP_OP_RETRIEVE_LOST_SEGMENTS:
		if (ctx == NULL) {
			ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_NO_RECORDS_FOUND);
		} else if (ctx->inflight > 0) {
			ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_SERVER_BUSY);
		} else {
			ras_cp_retrieve_lost(ctx, counter, p_write_ind->value[3], p_write_ind->value[4]);
		}
		break;
	case RAS_CP_OP_ABORT_OPERATION:
		if (ctx == NULL) {
			/* nothing is running for a connection without buffers */
			ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_SUCCESS);
		} else {
			ras_cp_abort_operation(ctx);
		}
		break;
	default:
		/* Set_Filter is not supported yet. */
		ras_cp_send_response_code(p_write_ind->conn_handle, conn_id, RAS_CP_RSP_VAL_OP_CODE_NOT_SUPPORTED);
		break;
	}
	return 0;
}

/* GATT server event callback of the service, see rtk_ras.h. */
void ras_service_callback(uint8_t event, void *data)
{
	uint16_t ret = 0;

	switch (event) {
	case RTK_BT_GATTS_EVT_REGISTER_SERVICE: {
		rtk_bt_gatts_reg_ind_t *p_gatts_reg_ind = (rtk_bt_gatts_reg_ind_t *)data;
		if (p_gatts_reg_ind->reg_status == RTK_BT_OK) {
			BT_LOGA("[APP] RAS service register succeed!\r\n");
		} else {
			BT_LOGE("[APP] RAS service register failed, err: 0x%x\r\n", p_gatts_reg_ind->reg_status);
		}
		break;
	}
	case RTK_BT_GATTS_EVT_READ_IND: {
		rtk_bt_gatts_read_ind_t *p_read_ind = (rtk_bt_gatts_read_ind_t *)data;
		rtk_bt_gatts_read_resp_param_t read_resp = {0};
		uint16_t offset = p_read_ind->offset;
		read_resp.app_id = p_read_ind->app_id;
		read_resp.conn_handle = p_read_ind->conn_handle;
		read_resp.cid = p_read_ind->cid;
		read_resp.index = p_read_ind->index;
		if (RAS_FEATURES_INDEX == p_read_ind->index) {
			if (offset > sizeof(ras_features)) {
				read_resp.err_code = RTK_BT_ATT_ERR_INVALID_OFFSET;
			} else {
				read_resp.data = (uint8_t *)&ras_features + offset;
				read_resp.len = sizeof(ras_features) - offset;
			}
		} else {
			BT_LOGE("[APP] RAS read event unknown index: %d\r\n", p_read_ind->index);
			read_resp.err_code = RTK_BT_ATT_ERR_ATTR_NOT_FOUND;
		}

		ret = rtk_bt_gatts_read_resp(&read_resp);
		if (RTK_BT_OK != ret) {
			BT_LOGE("[APP] RAS respond for client read failed, err: 0x%x\r\n", ret);
		}
		break;
	}
	case RTK_BT_GATTS_EVT_WRITE_IND: {
		rtk_bt_gatts_write_ind_t *p_write_ind = (rtk_bt_gatts_write_ind_t *)data;
		rtk_bt_gatts_write_resp_param_t write_resp = {0};

		write_resp.app_id = p_write_ind->app_id;
		write_resp.conn_handle = p_write_ind->conn_handle;
		write_resp.cid = p_write_ind->cid;
		write_resp.index = p_write_ind->index;
		write_resp.type = p_write_ind->type;

		if (!p_write_ind->len || !p_write_ind->value) {
			write_resp.err_code = RTK_BT_ATT_ERR_INVALID_VALUE_SIZE;
		} else if (RAS_CP_VAL_INDEX == p_write_ind->index) {
			write_resp.err_code = ras_cp_write_handle(p_write_ind);
		} else {
			write_resp.err_code = ras_cccd_handle(p_write_ind);
		}

		ret = rtk_bt_gatts_write_resp(&write_resp);
		if (RTK_BT_OK != ret) {
			BT_LOGE("[APP] RAS response for client write failed, err: 0x%x\r\n", ret);
		}
		break;
	}
	case RTK_BT_GATTS_EVT_CCCD_IND:
		//ras_cccd_handle((rtk_bt_gatts_cccd_ind_t *)data);
		break;
	case RTK_BT_GATTS_EVT_NOTIFY_COMPLETE_IND:
	case RTK_BT_GATTS_EVT_INDICATE_COMPLETE_IND: {
		rtk_bt_gatts_ntf_and_ind_ind_t *p_ind_ind = (rtk_bt_gatts_ntf_and_ind_ind_t *)data;
		ras_conn_ctx_t *ctx = ras_ctx_find(p_ind_ind->conn_handle);

		/* err_code is always 0 for a notification, only an indication reports a failure here. */
		if (RTK_BT_OK != p_ind_ind->err_code) {
			BT_LOGE("[APP] RAS indicate failed, index: %d, err: 0x%x\r\n", p_ind_ind->index, p_ind_ind->err_code);
		}
		/* Only the completion of a segment of Real-time or On-demand Ranging Data drives the transfer. The indications of the Control Point,
		 * Ranging Data Ready and Overwritten also complete here and are ignored. The stack gives no way to tell which segment a
		 * completion belongs to (seq is always 0), so every completion is counted, also one that arrives after the transfer was
		 * interrupted. A transfer that started while such a segment was outstanding has sent nothing yet (read_cursor is 0 and one
		 * segment is outstanding, segments are sent one at a time): this completion is the old segment's, its result says nothing about
		 * the new transfer, and it is the trigger to send the first segment. */
		bool rd_index = p_ind_ind->index == RAS_ONDEMAND_RD_VAL_INDEX || p_ind_ind->index == RAS_REALTIME_RD_VAL_INDEX;
		bool waiting_first = ctx && rd_index && ctx->state == RAS_STATE_SENDING && ctx->read_cursor == 0 && ctx->inflight == 1;

		if (ctx && rd_index && ctx->inflight > 0) {
			ctx->inflight--;
		}
		if (ctx && rd_index && ctx->state == RAS_STATE_SENDING) {
			ras_ack_expired_check(ctx);
			if (waiting_first) {
				ras_transfer_next(ctx);
			} else if (RTK_BT_OK != p_ind_ind->err_code) {
				ras_cp_abort_transfer(ctx, RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED);
			} else {
				ras_transfer_on_complete(ctx);
			}
		}
		break;
	}
	default:
		break;
	}
}

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT

/* Free a buffer that is still being written because the procedure did not complete. */
static void ras_buf_drop(ras_conn_ctx_t *ctx, ras_rd_buffer_t *buf)
{
	if (ctx->active_buf == buf) {
		ctx->active_buf = NULL;
	}
	ras_buf_release(buf);
}

/* Copy the steps of a subevent into the Ranging Data Body.
 * The HCI step stream is mode(1) | channel(1) | data_len(1) | data(data_len) repeated, the body keeps Step_Mode(1) | Step_Data only.
 * A step with data_len == 0 was aborted: Step_Mode bit 7 is set and no data follows (RAS Table 3.8). It is kept, the following steps
 * are still copied, the initiator walks its own step stream and expects the same steps. Returns false if the data does not fit
 * or is malformed. */
static bool ras_repack_steps(ras_rd_buffer_t *buf, const uint8_t *data, uint16_t data_len, uint8_t num_steps)
{
	uint8_t i = 0;

	/* A subevent of no steps carries no step data, so data may be NULL only then. */
	if (buf == NULL || (data == NULL && num_steps > 0)) {
		return false;
	}

	for (i = 0; i < num_steps; i++) {
		uint8_t mode = 0;
		uint8_t len = 0;

		if (data_len < 3) {
			BT_LOGE("[APP]RAS invalid data_len 0x%x\n\r", data_len);
			return false;
		}
		mode = data[0];
		len = data[2];
		data += 3;
		data_len -= 3;

		if (len > data_len || buf->len + 1 + len > RAS_PROCEDURE_MEM) {
			BT_LOGE("[APP]RAS invalid len 0x%x 0x%x 0x%x\n\r", data_len, len, buf->len);
			return false;
		}

		if (len == 0) {   /* no step data */
			buf->body[buf->len++] = mode | 0x80;    /* bit7 == 1 means Aborted the length of step_data is 0. */
		} else {
			buf->body[buf->len++] = mode;
			memcpy(&buf->body[buf->len], data, len);
			buf->len += len;
			data += len;
			data_len -= len;
		}
		buf->steps++;
	}

	return true;
}

/* Add the steps of a CS subevent to the Ranging Data Body of the procedure, see rtk_ras.h. */
void ras_srv_cs_subevent_result(uint16_t conn_handle, const rtk_bt_le_cs_subevent_result_t *p_result)
{
	ras_conn_ctx_t *ctx = NULL;
	ras_rd_buffer_t *buf = NULL;
	ras_ranging_header_t *rh = NULL;
	ras_subevent_header_t sh = {0};
	uint16_t counter = 0;
	uint8_t num_steps = 0;

	if (p_result == NULL) {
		return;
	}

	ctx = ras_ctx_get(conn_handle);
	if (ctx == NULL) {
		/* Only RAS_MAX_ACTIVE_CONN connections have a context, the CS data of the others cannot be kept. */
		BT_LOGE("[APP] RAS no state for conn %d, subevent result dropped\r\n", conn_handle);
		return;
	}
	/* An expired ACK timer must be handled before a buffer is taken, else the data of the failed transfer would be taken for an
	 * unacknowledged one and be answered with Procedure Not Completed and Overwritten. */
	ras_ack_expired_check(ctx);

	counter = p_result->procedure_counter & 0xFFF;

	/* The previous procedure was not completed, e.g. its last subevent was lost: give its buffer up. */
	buf = ras_buf_find_busy(conn_handle);
	if (buf && buf->ranging_counter != counter) {
		BT_LOGE("[APP] RAS procedure %d not completed, dropped\r\n", buf->ranging_counter);
		ras_buf_drop(ctx, buf);
		buf = NULL;
	}

	/* Ranging Done Status 0xF means all subsequent procedures were aborted. The specification does not say whether such a procedure is
	 * reported, this follows the reference implementation and drops it. It is decided before a buffer is taken, so an aborted procedure
	 * neither overwrites stored Ranging Data nor produces Ranging Data Overwritten. */
	if (p_result->procedure_done_status == RAS_DONE_STATUS_ABORTED) {
		if (buf) {
			ras_buf_drop(ctx, buf);
		}
		ctx->dropped_counter = counter;
		return;
	}

	if (ctx->dropped_counter == counter) {
		return;
	}
	ctx->dropped_counter = RAS_STATUS_NONE;

	if (buf == NULL) {
		buf = ras_buf_alloc(ctx);
		if (buf == NULL) {
			BT_LOGE("[APP] RAS no buffer for procedure %d\r\n", counter);
			ctx->dropped_counter = counter;
			return;
		}
		buf->ranging_counter = counter;
		buf->busy = true;
		buf->ready = false;
		buf->len = sizeof(ras_ranging_header_t);
		buf->subevents = 0;
		buf->steps = 0;

		rh = (ras_ranging_header_t *)buf->body;
		memset(rh, 0, sizeof(*rh));
		rh->ranging_counter = counter;
		rh->config_id = p_result->config_id & 0xF;
		if (p_result->config_id < RAS_CONFIG_ID_MAX && (ctx->tx_power_valid & (1U << p_result->config_id))) {
			rh->selected_tx_power = ctx->tx_power[p_result->config_id];
		} else {
			/* There is no "unknown" value for Selected TX power (-127 to 20 dBm), 0 dBm is reported. */
			BT_LOGE("[APP] RAS no tx power cached for config %d\r\n", p_result->config_id);
		}
	}

	rh = (ras_ranging_header_t *)buf->body;
	/* The mask comes from the first subevent that reports antenna paths. A subevent of 0 paths carries no path information and is
	 * skipped, so is a count above the 4 paths the field can name (RAS Table 3.7). */
	if (rh->antenna_paths_mask == 0 && p_result->num_antenna_paths != 0 && p_result->num_antenna_paths <= 4) {
		rh->antenna_paths_mask = (uint8_t)((1U << p_result->num_antenna_paths) - 1);
	}

	/* The specification allows Number Of Steps Reported to be zero for an aborted subevent (RAS Table 3.8). This follows the reference
	 * implementation: the steps of an aborted subevent are not kept. A step that was aborted inside a subevent that completed is still
	 * reported, see ras_repack_steps(). */
	num_steps = (p_result->subevent_done_status == RAS_DONE_STATUS_ABORTED) ? 0 : p_result->num_steps_reported;

	if (buf->subevents >= RAS_MAX_SUBEVENT_NUM || buf->len + sizeof(sh) > RAS_PROCEDURE_MEM || buf->steps + num_steps > RAS_MAX_STEP_NUM) {
		BT_LOGE("[APP] RAS procedure %d does not fit\r\n", counter);
		ctx->dropped_counter = counter;
		ras_buf_drop(ctx, buf);
		return;
	}

	memset(&sh, 0, sizeof(sh));
	sh.start_acl_conn_event = p_result->start_acl_conn_event;
	sh.freq_compensation = p_result->frequency_compensation;
	sh.ranging_done_status = p_result->procedure_done_status & 0xF;
	sh.subevent_done_status = p_result->subevent_done_status & 0xF;
	sh.ranging_abort_reason = p_result->procedure_abort_reason & 0xF;
	sh.subevent_abort_reason = p_result->subevent_abort_reason & 0xF;
	sh.ref_power_level = p_result->reference_power_level;
	sh.num_steps_reported = num_steps;

	/* Keep the position of the header, the steps are appended after it and the whole subevent is rolled back on error. */
	uint16_t sh_pos = buf->len;
	uint16_t steps_before = buf->steps;

	memcpy(&buf->body[sh_pos], &sh, sizeof(sh));
	/* buf len = Ranging Header length + Subevent x st Subevent Header */
	buf->len += sizeof(sh);

	if (!ras_repack_steps(buf, p_result->step_data, p_result->step_data_len, num_steps)) {
		BT_LOGE("[APP] RAS procedure %d step data malformed\r\n", counter);
		buf->len = sh_pos;
		buf->steps = steps_before;
		ctx->dropped_counter = counter;
		ras_buf_drop(ctx, buf);
		return;
	}
	buf->subevents++;

	if (p_result->procedure_done_status == RAS_DONE_STATUS_COMPLETE) {
		buf->busy = false;
		buf->ready = true;
		ctx->ready_counter = counter;
		if (ras_realtime_rd_ccc[ctx->conn_id]) {
			ras_rt_start(ctx, buf);
		} else {
			ras_ready_indicate(ctx, counter);
		}
	}
}

/* Cache the Selected TX power of a CS procedure enable, see rtk_ras.h. */
void ras_srv_cs_procedure_enable(const rtk_bt_le_cs_proc_enable_complete_ind_t *p_ind)
{
	ras_conn_ctx_t *ctx = NULL;
	ras_rd_buffer_t *buf = NULL;

	if (p_ind == NULL || p_ind->status != 0) {
		return;
	}

	ctx = ras_ctx_get(p_ind->conn_handle);
	if (ctx == NULL) {
		BT_LOGE("[APP] RAS no state for conn %d, tx power not cached\r\n", p_ind->conn_handle);
		return;
	}

	if (p_ind->state == RTK_BT_LE_CS_PROC_ENABLE) {
		if (p_ind->config_id < RAS_CONFIG_ID_MAX) {
			ctx->tx_power[p_ind->config_id] = p_ind->selected_tx_power;
			ctx->tx_power_valid |= (1U << p_ind->config_id);
		} else {
			BT_LOGE("[APP] RAS config id %d out of range\r\n", p_ind->config_id);
		}
		return;
	}

	/* The procedure was disabled, a procedure that is still being written will not get more subevents. */
	buf = ras_buf_find_busy(p_ind->conn_handle);
	if (buf) {
		ras_buf_drop(ctx, buf);
	}
}

#endif /* RTK_BLE_6_0_CS_SUPPORT */

/* Clear the state of a connection and release its buffers. The ACK timer is stopped but kept, it is created once in ras_srv_add(). */
static void ras_ctx_reset(ras_conn_ctx_t *ctx)
{
	uint8_t i = 0;

	if (ctx->ack_timer) {
		osif_timer_stop(&ctx->ack_timer);
	}
	for (i = 0; i < ARRAY_SIZE_RAS(ras_bufs); i++) {
		if (ras_bufs[i].conn_handle == ctx->conn_handle) {
			ras_buf_release(&ras_bufs[i]);
		}
	}
	ctx->conn_handle = RAS_CONN_FREE;
	ctx->state = RAS_STATE_IDLE;
	ctx->active_buf = NULL;
	ctx->read_cursor = 0;
	ctx->last_sent = false;
	ctx->inflight = 0;
	ctx->lost_mode = false;
	ctx->realtime = false;
	ctx->ack_expired = false;
	ctx->tx_power_valid = 0;
	ctx->ready_counter = RAS_STATUS_NONE;
	ctx->overwritten_counter = RAS_STATUS_NONE;
	ctx->dropped_counter = RAS_STATUS_NONE;
}

/* Create the ACK timer of every connection and register the service, see rtk_ras.h. */
uint16_t ras_srv_add(void)
{
	uint8_t i = 0;

	for (i = 0; i < ARRAY_SIZE_RAS(ras_bufs); i++) {
		ras_buf_release(&ras_bufs[i]);
	}
	for (i = 0; i < RAS_MAX_ACTIVE_CONN; i++) {
		ras_ctx[i].conn_handle = RAS_CONN_FREE;
		if (ras_ctx[i].ack_timer == NULL &&
			!osif_timer_create(&ras_ctx[i].ack_timer, "ras_ack", i, RAS_ACK_TIMEOUT_MS, false, ras_ack_timeout_cb)) {
			BT_LOGE("[APP] RAS ack timer create failed\r\n");
			ras_ctx[i].ack_timer = NULL;
			return RTK_BT_ERR_NO_MEMORY;
		}
		ras_ctx_reset(&ras_ctx[i]);
	}

	ras_srv.type = GATT_SERVICE_OVER_BLE;
	ras_srv.server_info = 0;
	ras_srv.user_data = NULL;
	ras_srv.register_status = 0;

	return rtk_bt_gatts_register_service(&ras_srv);
}

/* Clear the CCC values and the state of a connection, see rtk_ras.h. */
void ras_srv_disconnect(uint16_t conn_handle)
{
	ras_conn_ctx_t *ctx = NULL;
	uint8_t conn_id = 0;

	if (rtk_bt_le_gap_get_conn_id(conn_handle, &conn_id) != RTK_BT_OK || conn_id >= RAS_MAX_CONN) {
		return;
	}

	ras_realtime_rd_ccc[conn_id] = 0;
	ras_ondemand_rd_ccc[conn_id] = 0;
	ras_cp_ccc[conn_id] = 0;
	ras_rd_ready_ccc[conn_id] = 0;
	ras_rd_overwritten_ccc[conn_id] = 0;

	/* The transfer fails and does not resume (RAS 3.3.4), the buffers of the connection are released. */
	ctx = ras_ctx_find(conn_handle);
	if (ctx) {
		ras_ctx_reset(ctx);
	}
}

/* Clear the state of all connections and the CCC tables, see rtk_ras.h. */
void ras_srv_status_deinit(void)
{
	uint8_t i = 0;

	for (i = 0; i < RAS_MAX_ACTIVE_CONN; i++) {
		ras_ctx_reset(&ras_ctx[i]);
		/* ras_ctx_reset() only stops the timer. Delete it here so that ras_srv_add() creates it again, the service may come back. */
		if (ras_ctx[i].ack_timer) {
			osif_timer_delete(&ras_ctx[i].ack_timer);
		}
	}
	memset(ras_realtime_rd_ccc, 0, sizeof(ras_realtime_rd_ccc));
	memset(ras_ondemand_rd_ccc, 0, sizeof(ras_ondemand_rd_ccc));
	memset(ras_cp_ccc, 0, sizeof(ras_cp_ccc));
	memset(ras_rd_ready_ccc, 0, sizeof(ras_rd_ready_ccc));
	memset(ras_rd_overwritten_ccc, 0, sizeof(ras_rd_overwritten_ccc));
}
#endif
