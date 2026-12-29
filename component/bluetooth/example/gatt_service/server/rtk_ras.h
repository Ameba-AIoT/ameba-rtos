/**
 * @file      rtk_ras.h
 * @brief     Ranging Service (RAS) server, the RRSP role of the Ranging Profile (RAP).
 * @copyright Copyright (c) 2025. Realtek Semiconductor Corporation. All rights reserved.
 */

#ifndef __RTK_RAS_H__
#define __RTK_RAS_H__

#ifdef __cplusplus
extern "C"  {
#endif

#include <rtk_bt_def.h>
#include <bt_api_config.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT
#include <rtk_bt_le_cs.h>
#endif

/* Build time configuration, see RAS_DESIGN_zh.md section 7. */

#ifndef RAS_MAX_ANTENNA_PATHS
#define RAS_MAX_ANTENNA_PATHS               1          /*!< Antenna paths per step that can be stored, 1 to 4. */
#endif

#ifndef RAS_MODE_3_SUPPORTED
#define RAS_MODE_3_SUPPORTED                0          /*!< Store mode 3 steps, 0 or 1. */
#endif

#ifndef RAS_MAX_ACTIVE_CONN
#define RAS_MAX_ACTIVE_CONN                 1          /*!< Number of connections that own Ranging Data buffers. */
#endif

#ifndef RAS_RD_BUFFERS_PER_CONN
#define RAS_RD_BUFFERS_PER_CONN             2          /*!< Ranging Data buffers per connection. */
#endif

/* UUIDs of the Ranging Service, checked against the Bluetooth Assigned Numbers document (version date 2026-11-04):
 * Service UUIDs table for the service, Characteristic UUIDs table for the characteristics. */
#define RAS_UUID_SRV                        0x185B     /*!< Ranging Service. */
#define RAS_UUID_CHAR_FEATURES              0x2C14     /*!< RAS Features. */
#define RAS_UUID_CHAR_REALTIME_RD           0x2C15     /*!< Real-time Ranging Data. */
#define RAS_UUID_CHAR_ONDEMAND_RD           0x2C16     /*!< On-demand Ranging Data. */
#define RAS_UUID_CHAR_CONTROL_POINT         0x2C17     /*!< RAS Control Point. */
#define RAS_UUID_CHAR_RD_READY              0x2C18     /*!< Ranging Data Ready. */
#define RAS_UUID_CHAR_RD_OVERWRITTEN        0x2C19     /*!< Ranging Data Overwritten. */

/* RAS Features bits, see RAS Specification Table 3.3. */
#define RAS_FEAT_REALTIME_RD                (1U << 0)  /*!< Real-time Ranging Data. */
#define RAS_FEAT_RETRIEVE_LOST_RD_SEGMENTS  (1U << 1)  /*!< Retrieve Lost Ranging Data Segments. */
#define RAS_FEAT_ABORT_OPERATION            (1U << 2)  /*!< Abort Operation. */
#define RAS_FEAT_FILTER_RD                  (1U << 3)  /*!< Filter Ranging Data. */

/* ATT application error codes of the Ranging Service, see RAS Specification Table 2.1. */
#define RAS_ATT_ERR_CCC_IMPROPERLY_CONFIGURED   0xFD   /*!< Client Characteristic Configuration Descriptor Improperly Configured. */
#define RAS_ATT_ERR_WRITE_REQUEST_REJECTED      0xFC   /*!< Write Request Rejected. */

/* RAS Control Point Op Codes, see RAS Specification Table 3.10. */
#define RAS_CP_OP_GET_RANGING_DATA              0x00   /*!< Get_Ranging_Data, with a Ranging Counter. */
#define RAS_CP_OP_ACK_RANGING_DATA              0x01   /*!< ACK_Ranging_Data, with a Ranging Counter. */
#define RAS_CP_OP_RETRIEVE_LOST_SEGMENTS        0x02   /*!< Retrieve_Lost_Ranging_Data_Segments, with a Ranging Counter and the First/Last Segment Index. */
#define RAS_CP_OP_ABORT_OPERATION               0x03   /*!< Abort_Operation, no Parameter. */
#define RAS_CP_OP_SET_FILTER                    0x04   /*!< Set_Filter, with a Filter Configuration. */

/* RAS Control Point response Op Codes, see RAS Specification Table 3.11. */
#define RAS_CP_RSP_COMPLETE_RANGING_DATA        0x00   /*!< Complete Ranging Data Response, with a Ranging Counter. */
#define RAS_CP_RSP_COMPLETE_LOST_SEGMENT        0x01   /*!< Complete Lost Ranging Data Segment Response, with a Ranging Counter and First/Last Index. */
#define RAS_CP_RSP_RESPONSE_CODE                0x02   /*!< Response Code, with a Response Code Value. */

/* RAS Control Point Response Code Values, see RAS Specification Table 3.12. */
#define RAS_CP_RSP_VAL_SUCCESS                  0x01   /*!< Success. */
#define RAS_CP_RSP_VAL_OP_CODE_NOT_SUPPORTED    0x02   /*!< Op Code Not Supported. Normal response if an unsupported Op Code is received. */
#define RAS_CP_RSP_VAL_INVALID_PARAMETER        0x03   /*!< Invalid Parameter. Normal response if the Parameter does not meet the service requirements. */
#define RAS_CP_RSP_VAL_SUCCESS_PERSISTED        0x04   /*!< Success/Persisted. Normal response for a successful write operation whose values are persisted. */
#define RAS_CP_RSP_VAL_ABORT_UNSUCCESSFUL       0x05   /*!< Abort Unsuccessful. Normal response if a request for Abort is unsuccessful. */
#define RAS_CP_RSP_VAL_PROCEDURE_NOT_COMPLETED  0x06   /*!< Procedure Not Completed. Normal response if unable to complete a procedure for any reason. */
#define RAS_CP_RSP_VAL_SERVER_BUSY              0x07   /*!< Server Busy. Normal response if the Server is still busy with other requests. */
#define RAS_CP_RSP_VAL_NO_RECORDS_FOUND         0x08   /*!< No Records Found. Normal response if the requested Ranging Counter is not found. */

/* Done status values of a CS procedure and subevent, same in the HCI event and in the RAS Subevent Header (RAS Table 3.8). */
#define RAS_DONE_STATUS_COMPLETE            0x0        /*!< Complete. */
#define RAS_DONE_STATUS_PARTIAL             0x1        /*!< Partial. */
#define RAS_DONE_STATUS_ABORTED             0xF         /*!< Aborted. */

/* Longest Step_Data of a step, in octets (Core v6.3 Vol 4 Part E 7.7.65.44), P is the number of antenna paths.
 * mode 0: 5, mode 1: 14 with PCT, mode 2: 1 + (P + 1) * 4, mode 3: 15 + (P + 1) * 4 with PCT. */
#define RAS_STEP_DATA_MODE_2                (1 + (RAS_MAX_ANTENNA_PATHS + 1) * 4)   /*!< Mode 2, no PCT. */
#define RAS_STEP_DATA_MODE_3                (15 + (RAS_MAX_ANTENNA_PATHS + 1) * 4)  /*!< Mode 3, with PCT. */

#if defined(RAS_MODE_3_SUPPORTED) && RAS_MODE_3_SUPPORTED
#define RAS_MAX_STEP_DATA                   RAS_STEP_DATA_MODE_3   /*!< Largest Step_Data of a step that is kept. */
#else
#define RAS_MAX_STEP_DATA                   (RAS_STEP_DATA_MODE_2 > 14 ? RAS_STEP_DATA_MODE_2 : 14)   /*!< Largest of mode 0 to 2. */
#endif

/* One Ranging Data Body holds up to 32 subevents and 256 steps (RAS 2.7.2.1):
 * Ranging Header 4, Subevent Header 8 each, then 1 Step_Mode octet and the Step_Data of every step. */
#define RAS_MAX_STEP_NUM                    256     /*!< Maximum number of steps in each procedure. */
#define RAS_MAX_SUBEVENT_NUM                32      /*!< Maximum number of subevents in each procedure. */
#define RAS_SUBEVENT_HD_LEN                 8       /*!< Subevent Headter Length */
#define RAS_RANGING_HD_LEN                  4       /*!< Ranging Headter Length */
#define RAS_PROCEDURE_MEM                   (RAS_RANGING_HD_LEN + RAS_MAX_SUBEVENT_NUM * RAS_SUBEVENT_HD_LEN +  \
                                             RAS_MAX_STEP_NUM * 1 + RAS_MAX_STEP_NUM * RAS_MAX_STEP_DATA)

#define RAS_CONN_FREE                       0xFFFF  /*!< A context or a buffer that is not used. */
#define RAS_STATUS_NONE                     0xFFFF  /*!< No Ranging Counter stored in a status field. */
#define RAS_SEG_HDR_LEN                     1       /*!< Segmentation Header, a 1-byte scheme: bit 0 First, bit 1 Last, bit 2-7 Segment Index (RAS 3.2.1.1). */
#define RAS_SEG_FIRST                       0x01    /*!< Segmentation Header bit 0: First Segment of the Ranging Data Body. */
#define RAS_SEG_LAST                        0x02    /*!< Segmentation Header bit 1: Last Segment of the Ranging Data Body. */
#define RAS_SEG_COUNTER_MASK                0x3F    /*!< Rolling Segment Counter, the lower 6 bits of the Segmentation Header bit 2 - bit 7. */

/* Largest ATT_MTU of the Core specification: the 512-octet limit of an attribute value plus the 5-octet header of a Prepare Write
 * Request, the longest ATT PDU that carries a full attribute value (Core v6.3 Vol 3 Part F 3.2.9). It is the protocol ceiling, not
 * what this port negotiates: the Zephyr host caps ATT_MTU at MIN(BT_L2CAP_RX_MTU, BT_L2CAP_TX_MTU), 262 with the current
 * zephyr_config.h, and the CS examples ask for 247. ras_seg_payload() clamps the segment size to it, so a port that negotiates more
 * than the buffer holds still sends valid segments, just more of them. */
#define RAS_ATT_MTU_MAX                     517
/* Octets of the ATT_MTU a segment cannot use: the ATT header of a notification or an indication (opcode 1, handle 2). */
#define RAS_ATT_HDR_LEN                     3
/* Largest segment that can be built, at the protocol ceiling ATT_MTU. A segment, the characteristic value of Real-time and On-demand
 * Ranging Data, can carry ATT_MTU - 3 octets in a notification or an indication (rtk_bt_gatts.h): the 1-octet Segmentation Header
 * plus at most ATT_MTU - 4 data octets (RAS 3.2.2 step 4, "up to ATT_MTU - 4 octets of the data to be transported"). */
#define RAS_SEG_MAX_LEN                     (RAS_ATT_MTU_MAX - RAS_ATT_HDR_LEN)
#define RAS_ACK_TIMEOUT_MS                  5000    /*!< Wait for ACK_Ranging_Data after Complete Ranging Data, else the procedure failed (RAS 3.3.4). */
#define RAS_CONFIG_ID_MAX                   4       /*!< CS configuration IDs, 0 to 3, the size of the per configuration tables. */
#define ARRAY_SIZE_RAS(a)                   (sizeof(a) / sizeof((a)[0]))  /*!< Number of elements of an array. */

/* Ranging Header, RAS v1.0 Table 3.7. */
typedef struct {
	uint16_t ranging_counter : 12;      /*!< Lower 12 bits of the CS Procedure_Counter. */
	uint16_t config_id : 4;             /*!< CS configuration identifier, 0 to 3. */
	int8_t selected_tx_power;           /*!< TX power of the CS procedure(HCI_LE_CS_Procedure_Enable_Complete event), in dBm. */
	uint8_t antenna_paths_mask;         /*!< Antenna paths reported, bit 0 is Antenna Path_1. */
} __attribute__((packed)) ras_ranging_header_t;

/* Ranging Subevent Header, RAS v1.0 Table 3.8. */
typedef struct {
	uint16_t start_acl_conn_event;      /*!< ACL connection event count the results start at. */
	uint16_t freq_compensation;         /*!< Frequency compensation, 15-bit signed, in 0.01 ppm. */
	uint8_t ranging_done_status : 4;    /*!< Ranging Done Status, see RAS_DONE_STATUS_*. */
	uint8_t subevent_done_status : 4;   /*!< Subevent Done Status, see RAS_DONE_STATUS_*. */
	uint8_t ranging_abort_reason : 4;   /*!< Abort reason of the procedure, 0 when nothing was aborted. */
	uint8_t subevent_abort_reason : 4;  /*!< Abort reason of the subevent, 0 when nothing was aborted. */
	int8_t ref_power_level;             /*!< Reference power level, in dBm. */
	uint8_t num_steps_reported;         /*!< Number of steps of the subevent. */
} __attribute__((packed)) ras_subevent_header_t;

/* One Ranging Data Body, see RAS_DESIGN_zh.md section 7. */
typedef struct {
	uint16_t conn_handle;               /*!< Owner of the buffer, RAS_CONN_FREE when the buffer is unused. */
	uint16_t ranging_counter;           /*!< Ranging Counter of the procedure, reported in the Ranging Header. */
	uint16_t len;                       /*!< Octets of body[] in use. */
	uint32_t seq;                       /*!< Allocation order, the smallest is the oldest. */
	uint8_t subevents;                  /*!< Number of Subevent Headers written to body[]. */
	uint16_t steps;                     /*!< Number of steps written to body[]. A Ranging Data Body holds up to 256, so uint8_t would wrap. */
	bool ready;                         /*!< Whether the body is complete and may be sent. */
	bool busy;                          /*!< Whether the body is being written by the CS subevent results. */
	uint8_t body[RAS_PROCEDURE_MEM];    /*!< Ranging Data Body: Ranging Header, Subevent Headers and steps (RAS Table 3.7, 3.8). */
} ras_rd_buffer_t;

/* Transfer state of a connection. */
typedef enum {
	RAS_STATE_IDLE = 0,                 /*!< No transfer, the connection accepts a Control Point command. */
	RAS_STATE_SENDING,                  /*!< From Get_Ranging_Data until the last segment is completed. */
	RAS_STATE_WAIT_ACK,                 /*!< From Complete_Ranging_Data until ACK, timeout or abort. */
} ras_state_t;

/* Per connection state. */
typedef struct {
	uint16_t conn_handle;               /*!< Connection handle of the ACL connection that owns this context.
                                         *   RAS_CONN_FREE when the context is unused. */
	uint8_t conn_id;                    /*!< Connection ID of conn_handle, the index into the CCC tables. */
	ras_state_t state;                  /*!< Transfer state of the connection. */
	ras_rd_buffer_t *active_buf;        /*!< Ranging Data buffer that is being sent or waits for the ACK.
                                         *   NULL when no transfer is active. */
	uint16_t read_cursor;               /*!< Offset in the Ranging Data Body of the next octet to send. */
	bool last_sent;                     /*!< Whether the last segment of the transfer was handed to the stack.
                                         *   true: the last segment is out, Complete is sent when its completion event arrives.
                                         *   false: segments remain to be sent, or no transfer is active. */
	uint8_t inflight;                   /*!< Number of Ranging Data segments handed to the stack whose completion event has not arrived.
                                         *   Segments of the Real-time and On-demand characteristics are counted, indications of the
                                         *   Control Point, Ready and Overwritten are not. Not 0 does not mean a transfer is running: an interrupted
                                         *   transfer leaves its outstanding segment, and the first segment of the next transfer waits for it. */
	uint16_t seg_payload;               /*!< Data octets per segment of the current transfer, taken from the ATT_MTU when it started.
                                         *   Retrieve_Lost_Ranging_Data_Segments uses it to find the segment boundaries again. */
	uint8_t seg_counter;                /*!< Rolling Segment Counter of the next segment to send.
                                         *   Range: 0 to 63, rolls over from 63 to 0. */
	bool lost_mode;                     /*!< Whether the current RAS_STATE_SENDING is a Retrieve_Lost_Ranging_Data_Segments retransmission.
                                         *   true: set when the command is accepted, cleared when Complete Lost Ranging Data Segment
                                         *   is sent, and when the transfer is aborted or fails.
                                         *   false: a Get_Ranging_Data transfer, a Real-time transfer, or no transfer. */
	bool realtime;                      /*!< Whether the current RAS_STATE_SENDING is Real-time Ranging Data.
                                         *   true: no Control Point response is sent, and the buffer is released after the last segment.
                                         *   false: an On-demand transfer, or no transfer. */
	uint16_t lost_end;                  /*!< Retransmission only: read cursor in the Ranging Data Body after the last requested segment.
                                         *   The retransmission ends once read_cursor reaches it. */
	uint8_t lost_first;                 /*!< Retransmission only: First Segment Index of the request, returned in Complete Lost Ranging Data Segment.
                                         *   Range: 0 to 63. */
	uint8_t lost_last;                  /*!< Retransmission only: Last Segment Index sent, returned in Complete Lost Ranging Data Segment.
                                         *   Range: 0 to 63. A request of 0xFF is replaced by the index of the final segment. */
	uint16_t ready_counter;             /*!< Ranging Counter of the last procedure that was stored completely.
                                         *   RAS_STATUS_NONE until one is completed. Written only, not read by the service. */
	uint16_t overwritten_counter;       /*!< Ranging Counter of the last Ranging Data that was overwritten by a newer procedure.
                                         *   RAS_STATUS_NONE until one is overwritten. Written only, not read by the service. */
	int8_t tx_power[RAS_CONFIG_ID_MAX]; /*!< Selected TX power in dBm per CS configuration, reported in the Ranging Header.
                                         *   An entry is valid only if its bit is set in tx_power_valid. */
	uint8_t tx_power_valid;             /*!< Bit mask over config_id, bit n is set when tx_power[n] was cached from a procedure enable. */
	uint16_t dropped_counter;           /*!< Ranging Counter of the procedure that could not be stored, its later subevents are ignored.
                                         *   RAS_STATUS_NONE if no procedure is being dropped. */
	void *ack_timer;                    /*!< osif timer of the 5 s wait for ACK_Ranging_Data, created in ras_srv_add(). */
	volatile bool ack_expired;          /*!< Whether the ACK timer expired and the expiry is not handled yet.
                                         *   true: set by the timer callback in the timer service task, the event task handles it in
                                         *   ras_ack_expired_check() and clears it.
                                         *   false: no expiry is pending. */
} ras_conn_ctx_t;
/*
 * The state of the service is kept without a lock. Call every function below from the Bluetooth event callback
 * (RTK_BT_LE_GP_GATTS and RTK_BT_LE_GP_GAP), never from another task: the callbacks of both groups run in the Bluetooth event
 * task, one after the other, and the 5 s ACK timer only raises a flag that the event task handles.
 */

/**
 * @brief     Add the Ranging Service. Call it before the GATT server is started.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t ras_srv_add(void);

/**
 * @brief     GATT server event callback of the Ranging Service, route the events whose app_id is
 *            @ref RAS_SRV_ID to it.
 * @param[in] event: GATT server event, see @ref rtk_bt_gatts_evt_t.
 * @param[in] data: Event message.
 */
void ras_service_callback(uint8_t event, void *data);

/**
 * @brief     Clear the state of a connection, call it when the connection is lost.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 */
void ras_srv_disconnect(uint16_t conn_handle);

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT
/**
 * @brief     Forward a CS procedure enable or disable result to the service, call it for every
 *            @ref RTK_BT_LE_GAP_EVT_CS_PROCEDURE_ENABLE_IND.
 *            The service caches the Selected TX power per connection and configuration, and drops a Ranging Data
 *            buffer that is still being written when the procedure is disabled.
 * @param[in] p_ind: Event message.
 */
void ras_srv_cs_procedure_enable(const rtk_bt_le_cs_proc_enable_complete_ind_t *p_ind);

/**
 * @brief     Forward a CS subevent result to the service, call it for every @ref RTK_BT_LE_GAP_EVT_CS_SUBEVENT_RESULT_IND,
 *            never from another task. The service copies what it needs, the step data is not kept after the call returns.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 * @param[in] p_result: Subevent result.
 */
void ras_srv_cs_subevent_result(uint16_t conn_handle, const rtk_bt_le_cs_subevent_result_t *p_result);
#endif /* RTK_BLE_6_0_CS_SUPPORT */

/**
 * @brief     Clear the state of all connections and delete the ACK timers, call it when the GATT server is
 *            deinitialized. The timers are created again by @ref ras_srv_add.
 */
void ras_srv_status_deinit(void);

#ifdef __cplusplus
}
#endif

#endif  /* __RTK_RAS_H__ */
