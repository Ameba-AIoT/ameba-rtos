/*
 *******************************************************************************
 * Copyright(c) 2022, Realtek Semiconductor Corporation. All rights reserved.
 *******************************************************************************
 */

#ifndef __RTK_CLIENT_CONFIG_H__
#define __RTK_CLIENT_CONFIG_H__

#ifdef __cplusplus
extern "C"  {
#endif

#define GCS_CLIENT_PROFILE_ID               0  /* GCS client is the default general common client. Its id default is 0, do not change it */
#define GAPS_CLIENT_PROFILE_ID              1
#define BAS_CLIENT_PROFILE_ID               2
#define SIMPLE_BLE_CLIENT_PROFILE_ID        3
#define CTE_CLIENT_PROFILE_ID               4
#define THROUGHPUT_CLIENT_PROFILE_ID        5
#define TRANSFER_MODULE_CLIENT_PROFILE_ID   6
#define BLE_OTA_CLIENT_PROFILE_ID           7
#define BLE_WIFIMATE_CLIENT_PROFILE_ID      8
#define HID_ISO_CLIENT_PROFILE_ID           9   /* HID ISO Client */
#define HIDS_GP_CLIENT_PROFILE_ID           10  /* HIDS Gamepad Client */
#define SCAN_PARAM_CLIENT_PROFILE_ID        11  /* Scan Parameters Client */
#define OTS_CLIENT_PROFILE_ID               12  /* Object Transfer Service Client */
#define GATT_SERVICE_CLIENT_PROFILE_ID      13  /* Generic Attribute Service (0x1801): for Service Changed CCCD write in MGR mode */
#define RAS_CLIENT_PROFILE_ID               14  /* Ranging Service Client */


typedef enum {
	DISC_IDLE = 0,
	DISC_START,
	DISC_DONE,
	DISC_FAILED,
} client_disc_state_t;

#ifdef __cplusplus
}
#endif

#endif  /* __RTK_CLIENT_CONFIG_H__ */
