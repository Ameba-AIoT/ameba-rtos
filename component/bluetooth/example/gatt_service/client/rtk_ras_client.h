/**
 * @file      rtk_ras_client.h
 * @brief     Ranging Service (RAS) client, the RREQ role of the Ranging Profile (RAP).
 * @copyright Copyright (c) 2025. Realtek Semiconductor Corporation. All rights reserved.
 */

#ifndef __RTK_RAS_CLIENT_H__
#define __RTK_RAS_CLIENT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <rtk_bt_def.h>
#include <bt_api_config.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT
#include <rtk_bt_le_cs.h>

/* Largest local step stream of one procedure kept for pairing, in octets. A step is mode, channel and length octets plus Step_Data.
 * Must be at least RAS_PROCEDURE_MEM of the peer, see RAS_CLIENT_DESIGN_zh.md section 10. */
#ifndef RAS_CLIENT_LOCAL_BUF_SIZE
#define RAS_CLIENT_LOCAL_BUF_SIZE           2048    /*!< Buffer for the local step stream of one procedure, in octets. */
#endif

/* Largest Ranging Data Body that can be reassembled, in octets. */
#ifndef RAS_CLIENT_RD_BUF_SIZE
#define RAS_CLIENT_RD_BUF_SIZE              2048    /*!< Buffer for the peer Ranging Data Body of one procedure, in octets. */
#endif

/* Timeouts of RAP 4.5.4.1 (Get to first segment, between segments) and of 4.4.1.1 and 4.4.3.1 (local steps done to the
 * first Real-time Ranging Data, or to the On-demand Ranging Data Ready), in ms. The last two are counted from the start
 * of the CS procedure, not from the moment the client happens to wait for them. */
#define RAS_CLIENT_FIRST_SEG_TIMEOUT_MS     5000    /*!< Get_Ranging_Data written to the first segment (RAP 4.5.4.1). */
#define RAS_CLIENT_NEXT_SEG_TIMEOUT_MS      1000    /*!< Between two segments of a body, the timer restarts on every segment (RAP 4.5.4.1). */
/* Whole discovery and subscription flow. RAS defines no timeout for it, and the host already fails an ATT transaction
 * that stays unanswered for 30 s (BT_ATT_TIMEOUT), which covers a peer that does not answer. This one is deliberately
 * longer so it only catches what the ATT layer cannot: a result that was lost after the request succeeded. Keeping it
 * below 30 s would fire on a peer that is merely slow, before the host itself gives up. */
#define RAS_CLIENT_SETUP_TIMEOUT_MS         35000   /*!< Longer than the 30 s ATT transaction timeout, see above. */
#define RAS_CLIENT_READY_TIMEOUT_MS         5000    /*!< Local steps done to the peer data (RAP 4.4.1.1, 4.4.3.1). */

/* Error codes reported through ras_client_peer_steps_cb_t, 0 is success. */
#define RAS_CLIENT_ERR_TIMEOUT              (-1)    /*!< No segment or no Ranging Data Ready in time. */
#define RAS_CLIENT_ERR_OVERWRITTEN          (-2)    /*!< The server overwrote the data being received. */
#define RAS_CLIENT_ERR_RESPONSE             (-3)    /*!< Control Point returned an error, response code in the log. */
#define RAS_CLIENT_ERR_SEGMENT              (-4)    /*!< Segment out of order, buffer too small or data incomplete. */
#define RAS_CLIENT_ERR_PAIR                 (-5)    /*!< Peer data cannot be paired with the local steps. */
#define RAS_CLIENT_ERR_DISCONNECT           (-6)    /*!< The connection was lost. */
#define RAS_CLIENT_ERR_NO_MEM               (-7)    /*!< No memory for the buffer a finished procedure needs. */
#define RAS_CLIENT_ERR_ABORTED              (-8)    /*!< The operation failed and may be retried, the link is usable:
                                                    *   Control Point 0x05 and 0x06, a transfer the server stopped. */
#define RAS_CLIENT_ERR_FATAL                (-9)    /*!< RAP 4.5.4.2 treats this as an implementation error and asks for
                                                    *   the link to be closed: Control Point 0x02, 0x03, 0x07 and 0x08.
                                                    *   Whether to disconnect is up to the application. */
#define RAS_COUNTER_MASK                    0x0FFF  /*!< Ranging Counter is the lower 12 bits of CS Procedure_Counter (RAS Table 3.7). */
#define RAS_NO_COUNTER                      0xFFFF  /*!< No counter stored in a field. */
#define RAS_CP_GET_LEN                      3       /*!< Get_Ranging_Data: Op Code + uint16 Ranging Counter. */
#define RAS_CP_LOST_LEN                     5       /*!< Retrieve_Lost_Ranging_Data_Segments: Op Code + uint16 Counter + uint8 First + uint8 Last. */
#define RAS_SEG_COUNT_MAX                   64      /*!< A Segment Index is a 6 bit counter, only 64 segments can be named. */
#define RAS_LOST_LAST_ALL                   0xFF    /*!< Last Segment Index of Retrieve Lost when the end of the body is unknown (RAS 3.3.2.3). */
#define RAS_LOST_MAX_TRIES                  3       /*!< Retrieve Lost requests sent before the body is given up. */

/* State of the Real-time CCC, a Real-time timeout disables it (RAP 4.4.1.1) and the next procedure enables it again. */
#define RAS_RT_SUB_OFF                      0       /*!< The Real-time CCC is disabled. */
#define RAS_RT_SUB_ON                       1       /*!< The Real-time CCC is enabled and the server may send. */
#define RAS_RT_SUB_ENABLING                 2       /*!< The enable write is outstanding, waiting for RTK_BT_GATTC_EVT_CCCD_ENABLE_IND. */
#define RAS_RT_SUB_DISABLING                3       /*!< The disable write is outstanding, waiting for RTK_BT_GATTC_EVT_CCCD_DISABLE_IND. */

/* Segmentation Header and Ranging Data Body related. */
#define RAS_SEG_HDR_FIRST                   0x01    /*!< Segmentation Header bit 0: first segment of a Ranging Data Body (RAS Table 3.5). */
#define RAS_SEG_HDR_LAST                    0x02    /*!< Segmentation Header bit 1: last segment of a Ranging Data Body. */
#define RAS_STEP_MODE_ABORTED               0x80    /*!< Step_Mode bit 7: the step was aborted and carries no Step_Data (RAS Table 3.8). */
#define RAS_RANGING_HEADER_LEN              4       /*!< Counter(12 bit) + Config ID(4 bit), TX power(8 bit), Antenna Paths Mask(8 bit). */
#define RAS_SUBEVENT_HEADER_LEN             8       /*!< Size of one Subevent Header, Step_Mode follows it (RAS Table 3.8). */
#define RAS_STEP_HDR_LEN                    3       /*!< HCI step header: mode, channel, data_len. The RAS body only carries the mode. */
#define RAS_MODE_0_REFLECTOR_LEN            3       /*!< Step_Data of a mode 0 step sent by the reflector, used when the local device is the initiator. */
#define RAS_MODE_0_INITIATOR_LEN            5       /*!< Step_Data of a mode 0 step sent by the initiator, used when the local device is the reflector. */

/**
 * @enum   ras_ch_idx_t
 * @brief     Index of a Ranging Service characteristic in the handle table and of its entry in ras_ch_uuid.
 *
 * Requirements and properties are those of RAS 1.0 Table 3.1. Every one of them needs an encrypted link, the server
 * rejects the access otherwise.
 */
typedef enum {
	RAS_CH_FEATURES = 0,                    /*!< RAS Features: mandatory, read only. Its value holds the feature bits (RAS 3.1). */
	RAS_CH_REALTIME,                        /*!< Real-time Ranging Data: optional. Indication and notification are both mandatory. */
	RAS_CH_ONDEMAND,                        /*!< On-demand Ranging Data: mandatory. Indication and notification are both mandatory. */
	RAS_CH_CP,                              /*!< RAS Control Point: mandatory. Write without response, the server answers by indication. */
	RAS_CH_READY,                           /*!< Ranging Data Ready: mandatory. Indication is mandatory, notification and read optional. */
	RAS_CH_OVERWRITTEN,                     /*!< Ranging Data Overwritten: mandatory. Indication is mandatory, the rest optional. */
	RAS_CH_NUM,                             /*!< Number of RAS characteristics, not a characteristic. */
} ras_ch_idx_t;

/**
 * @enum   ras_setup_step_t
 * @brief     Step of the discovery and subscription flow run by ras_client_attach_conn().
 */
typedef enum {
	RAS_STEP_NONE = 0,                      /*!< Nothing started yet. */
	RAS_STEP_MTU,                           /*!< MTU exchange requested, waiting for RTK_BT_GATTC_EVT_MTU_EXCHANGE. */
	RAS_STEP_SRV,                           /*!< Discovering the Ranging Service by UUID. */
	RAS_STEP_CHAR,                          /*!< Discovering the characteristics of the service. */
	RAS_STEP_DESC,                          /*!< Discovering the CCC descriptors of the characteristics. */
	RAS_STEP_FEAT,                          /*!< Reading the RAS Features characteristic. */
	RAS_STEP_SUB,                           /*!< Enabling the notifications and indications one after another. */
	RAS_STEP_READY,                         /*!< Setup finished, a procedure may start (ras_client_ready_cb_t is called). */
	RAS_STEP_FAILED,                        /*!< Setup failed, the state of the connection is released. */
} ras_setup_step_t;

/**
 * @enum   ras_xfer_state_t
 * @brief     State of one Ranging Data transfer on the Control Point.
 */
typedef enum {
	RAS_XFER_IDLE = 0,                      /*!< No Get outstanding, a Ranging Data Ready is served. */
	RAS_XFER_GET_WRITTEN,                   /*!< Get_Ranging_Data written, waiting for its Response Code. */
	RAS_XFER_RECEIVING,                     /*!< Get accepted, the segments of the body are being received. */
	RAS_XFER_ACK_WRITTEN,                   /*!< ACK_Ranging_Data written, waiting for its Response Code. */
	RAS_XFER_LOST_WRITTEN,                  /*!< Retrieve_Lost_Ranging_Data_Segments written, waiting for the lost segments. */
} ras_xfer_state_t;

/**
 * @enum   ras_local_state_t
 * @brief     State of the local step stream collected for one CS procedure.
 */
typedef enum {
	RAS_LOCAL_NONE = 0,                     /*!< No procedure collecting, local_buf is free. */
	RAS_LOCAL_COLLECTING,                   /*!< The subevents of a procedure are being appended to local_buf. */
	RAS_LOCAL_READY,                        /*!< A whole procedure is in local_buf, local_counter is valid. */
} ras_local_state_t;

/**
 * @enum   ras_wait_t
 * @brief     What the watchdog of one connection is waiting for, 0 when it is not running.
 */
typedef enum {
	RAS_WAIT_NONE = 0,                      /*!< Watchdog stopped. */
	RAS_WAIT_READY,                         /*!< Local steps(service discovery & CS procedures) done, waiting for the peer side to show up: the first Real-time
                                             *   Ranging Data (RAP 4.4.1.1) or the On-demand Ranging Data Ready (RAP 4.4.3.1).
                                             *   Both are 5s counted from the start of the CS procedure. */
	RAS_WAIT_FIRST,                         /*!< Get or Retrieve Lost written, waiting for the first segment (RAP 4.5.4.1, 5 s). */
	RAS_WAIT_NEXT,                          /*!< A segment arrived, waiting for the next one (RAP 4.5.4.1, 1 s). */
	RAS_WAIT_ACK,                           /*!< ACK written, waiting for its Response Code. On-demand only, Real-time has no ACK. */
	RAS_WAIT_SETUP,                         /*!< MTU, discovery, Features read or subscription running. RAS sets no timeout for
                                             *   that flow and the host fails an unanswered ATT request after 30 s, so this
                                             *   one is longer and only catches a result lost above that layer. */
} ras_wait_t;

/**
 * @struct    ras_ch_t
 * @brief     Handles and properties of one Ranging Service characteristic.
 */
typedef struct {
	uint16_t decl_handle;                   /*!< Handle of the characteristic declaration. */
	uint16_t value_handle;                  /*!< Handle of the characteristic value, 0 when the characteristic is absent. */
	uint16_t end_handle;                    /*!< Last handle that still belongs to this characteristic, i.e. the declaration handle
                                             *   of the next characteristic minus one (RAP 4.3.1 tolerates vendor characteristics
                                             *   in between, their descriptors must not be taken for ours). */
	uint16_t ccc_handle;                    /*!< Handle of the CCC descriptor, 0 when the characteristic has none. */
	uint8_t  props;                         /*!< Characteristic properties as discovered (Notify, Indicate, Read, Write Without Response). */
} ras_ch_t;

/**
 * @struct    ras_ctx_t
 * @brief     State of the Ranging Service client on one connection, allocated by ras_client_attach_conn().
 *            One entry of ras_ctx is used per attached connection, guarded by ras_mutex.
 */
typedef struct {
	bool                used;               /*!< The entry is owned by a connection, conn_handle is valid. */
	uint16_t            conn_handle;        /*!< Handle of the ACL connection this state belongs to. */
	uint8_t             cs_role;            /*!< Local CS role (RTK_BT_LE_CS_ROLE_INITIATOR / _REFLECTOR), decides the length of a mode 0 peer step. */
	ras_setup_step_t    step;               /*!< Step of the discovery and subscription flow. */
	uint16_t            start_handle;       /*!< First handle of the Ranging Service, from service discovery. */
	uint16_t            end_handle;         /*!< Last handle of the Ranging Service, from service discovery. */
	ras_ch_t            ch[RAS_CH_NUM];     /*!< Handles of the characteristics, indexed by ras_ch_idx_t. */
	uint8_t             cursor;             /*!< Index in sub_list of the characteristic whose CCC is being enabled. Advanced on
                                             *   every CCCD_ENABLE_IND, reaching sub_cnt means the setup is done. The subscription
                                             *   is serial by design, one CCC at a time (see 14.1 of the design note). */
	int8_t              last_decl;          /*!< ras_ch_idx_t of the most recent characteristic declaration, -1 for a vendor one.
                                             *   Those have no entry, it is what keeps their descriptors away from ours. */
	uint32_t            features;           /*!< RAS Features value, see the RAS_FEAT_* bits (RAS 3.1.1). */
	bool                feat_read;          /*!< The Features read reported a value, the next step starts on its DONE. */
	/* Local step stream of the procedure being collected. */
	ras_local_state_t   local_state;        /*!< State of the local step stream. */
	uint8_t            *local_buf;          /*!< Local step stream in HCI step format (mode, channel, data_len, data), allocated on attach. */
	uint16_t            local_len;          /*!< Octets used in local_buf. */
	uint16_t            local_proc;         /*!< Full Procedure_Counter of the stream in local_buf. */
	uint32_t            proc_start_ms;      /*!< osif_sys_time_get() when this procedure was first seen, 0 when none.
                                             *   RAP 4.4.1.1 and 4.4.3.1 count the 5 s timeout from the start of the
                                             *   CS procedure, not from the moment the client happens to wait. */
	uint16_t            local_counter;      /*!< Ranging Counter (12 bits) of a finished local procedure. */
	uint16_t            pending_ready;      /*!< Ranging Counter of a Ranging Data Ready that arrived while the local steps of that
                                          *   procedure were not complete yet, RAS_NO_COUNTER when none. Only the last one is kept:
                                          *   it is used when the local procedure completes with the same counter, and dropped when a new
                                          *   local procedure starts. On-demand only, Real-time has no Ranging Data Ready. */
	uint16_t            drop_proc;          /*!< Procedure whose remaining subevents are dropped, RAS_NO_COUNTER when none. */
	uint8_t             n_ap;               /*!< Number of antenna paths of the local controller, from the subevent results. */
	/* Ranging Data transfer. */
	ras_xfer_state_t    xfer;               /*!< State of the transfer. */
	uint16_t            xfer_counter;       /*!< Ranging Counter of the body being transferred. */
	uint8_t            *rd_buf;             /*!< Reassembled Ranging Data Body, allocated on attach. */
	uint16_t            rd_len;             /*!< Octets used in rd_buf. */
	uint16_t            next_k;             /*!< Absolute index of the next segment expected in order. */
	uint16_t            max_k;              /*!< Highest absolute segment index stored. */
	uint16_t            last_k;             /*!< Absolute index of the segment with the Last bit. */
	uint16_t            seg_size;           /*!< Octets of one non-last segment, 0 until one is seen. */
	uint32_t            seg_map[2];         /*!< Bit k set when segment k (k < 64) is stored. */
	uint8_t             lost_tries;         /*!< Number of Retrieve Lost requests written for this body. */
	bool                rx_error;           /*!< The body being received is broken, it is dropped and not ACKed. */
	bool                rx_last;            /*!< The segment with the Last bit has been stored. */
	bool                realtime;           /*!< Real-time mode was chosen for this connection. */
	bool                rt_done;            /*!< A whole Real-time body is stored and waits for the local steps. */
	uint8_t             rt_sub;             /*!< State of the Real-time CCC, one of RAS_RT_SUB_*. */
	const uint8_t      *sub_list;           /*!< Characteristics to subscribe, ras_sub_ondemand or ras_sub_realtime. */
	uint8_t             sub_cnt;            /*!< Number of entries in sub_list. */
	/* Watchdog. */
	void               *timer;              /*!< osif_timer running the watchdog, created once for the entry. */
	ras_wait_t          wait;               /*!< What the watchdog is waiting for. */
	volatile bool       expired;            /*!< The timer fired, the worker task has to handle the timeout. */
} ras_ctx_t;
/**
 * @typedef   ras_client_peer_steps_cb_t
 * @brief     Callback with a finished procedure, the two step streams are already matched one to one.
 *
 * The peer stream was rebuilt from the Ranging Data Body into HCI step format, so both streams are
 * (mode, channel, data_len, data) and describe the same steps in the same order. Pass them straight to
 * cs_estimate_distance(): @p local_steps is the compacted local stream, not the one the application collected
 * itself, steps aborted on either side were removed from both.
 *
 * Both pointers are only valid during the call. On error @p err carries one of the RAS_CLIENT_ERR_* codes and both
 * pointers are NULL. The callback runs with the lock of the client held, so none of the ras_client_* functions may be
 * called from it.
 */
typedef void (*ras_client_peer_steps_cb_t)(uint16_t conn_handle, uint16_t ranging_counter, int err,
										   const uint8_t *local_steps, uint16_t local_len,
										   const uint8_t *peer_steps, uint16_t peer_len, uint8_t n_ap);

/**
 * @typedef   ras_client_ready_cb_t
 * @brief     Callback with the result of the setup started by @ref ras_client_attach_conn.
 *
 * Called once per attached connection. @p err is 0 when every required characteristic is subscribed and the client is
 * usable, the application can start CS procedures from then on. A non-zero value means the setup failed and the state of
 * the connection was released. The application must not start a procedure before this callback reports success,
 * otherwise the first Ranging Data Ready can arrive before the subscriptions exist and is lost.
 * The callback runs with the lock of the client held, so none of the ras_client_* functions may be called from it.
 */
typedef void (*ras_client_ready_cb_t)(uint16_t conn_handle, int err);

/**
 * @brief     Add the Ranging Service client profile and create the resources it runs on: the worker task, its two
 *            semaphores and one timer per connection slot. Call it once, after the GATT client is enabled. Whatever was
 *            created is released again when a step fails.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t ras_client_add(void);

/**
 * @brief     Remove the profile and release everything ras_client_add() created: the worker task, the semaphores, the
 *            mutex and the per slot timers. Call it from the disable path, after rtk_bt_disable(). A later
 *            ras_client_add() creates everything again. Safe to call when nothing was created.
 */
void ras_client_remove(void);

/**
 * @brief     GATT client event callback, route the events whose profile_id is @ref RAS_CLIENT_PROFILE_ID to it.
 * @param[in] event: GATTC event code, one of @ref rtk_bt_gattc_evt_t.
 * @param[in] data:  Event payload, the type depends on @p event.
 * @return
 *            - @ref rtk_bt_evt_cb_ret_t
 */
rtk_bt_evt_cb_ret_t ras_client_app_callback(uint8_t event, void *data);

/**
 * @brief     Create the state of a connection and start the discovery and subscription flow. Call it after the link is
 *            encrypted and the MTU exchange has been requested. The result is reported through
 *            @ref ras_client_ready_cb_t once every required characteristic is subscribed; failure releases the state.
 * @param[in] conn_handle: Connection handle of the ACL connection to attach. Range: 0x0000 to 0x0EFF.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t ras_client_attach_conn(uint16_t conn_handle);

/**
 * @brief     Release the state of a connection. Call it when the connection is lost, or to abandon a setup that was
 *            started. A Ranging Data transfer that is still running is reported as @ref RAS_CLIENT_ERR_DISCONNECT.
 * @param[in] conn_handle: Connection handle of the ACL connection to detach. Range: 0x0000 to 0x0EFF.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t ras_client_detach_conn(uint16_t conn_handle);

/**
 * @brief     Register the callback of finished procedures. Register it before @ref ras_client_attach_conn: a procedure
 *            that finishes with no callback registered is dropped, nothing but the transfer itself is reported.
 * @param[in] cb: Callback, or NULL to unregister.
 */
void ras_client_register_cb(ras_client_peer_steps_cb_t cb);

/**
 * @brief     Register the callback of the setup result. Register it before @ref ras_client_attach_conn: without it the
 *            setup still runs and only the log tells whether it finished or failed.
 * @param[in] cb: Callback, or NULL to unregister.
 */
void ras_client_register_ready_cb(ras_client_ready_cb_t cb);

/**
 * @brief     Choose the Ranging Data mode of the connections attached from now on, the default is On-demand. On-demand
 *            needs Ranging Data Ready and a Get per procedure, Real-time lets the server send the data as soon as a
 *            procedure completes, without Ready, ACK or Retrieve Lost.
 *            Real-time is only used if the server supports it (RAS Features bit 0) and the Real-time characteristic has a
 *            CCC, otherwise On-demand is used and the fallback is logged. It does not affect a connection that is
 *            already attached.
 * @param[in] enable: true for Real-time Ranging Data, false for On-demand.
 */
void ras_client_set_realtime(bool enable);

/**
 * @brief     Tell the client which CS role the local controller runs on the connections attached from now on, the
 *            default is initiator. It is only used to size a mode 0 peer step, which carries 5 octets from an initiator
 *            and 3 from a reflector, so the role here must match the one the CS configuration was created with
 *            (rtk_bt_le_cs_cfg_param_t.role). A wrong role shifts every step of the peer stream and the pairing fails.
 *            Call it before @ref ras_client_attach_conn.
 * @param[in] role: @ref RTK_BT_LE_CS_ROLE_INITIATOR or @ref RTK_BT_LE_CS_ROLE_REFLECTOR.
 */
void ras_client_set_cs_role(rtk_bt_le_cs_role_t role);

/**
 * @brief     Forward a CS subevent result to the client. Call it for every @ref RTK_BT_LE_GAP_EVT_CS_SUBEVENT_RESULT_IND.
 *            The client appends the steps to the local stream of the procedure and remembers its Ranging Counter once the
 *            procedure completes. Results the client cannot use are dropped with a log, for example while the Ranging
 *            Data of the previous procedure is still being fetched.
 * @param[in] conn_handle: Connection handle the result belongs to, @p p_result->conn_handle is not used.
 * @param[in] p_result:    Subevent result as reported by the GAP event. Only valid during the call.
 */
void ras_client_cs_subevent_result(uint16_t conn_handle, const rtk_bt_le_cs_subevent_result_t *p_result);

#endif /* RTK_BLE_6_0_CS_SUPPORT */

#ifdef __cplusplus
}
#endif

#endif /* __RTK_RAS_CLIENT_H__ */
