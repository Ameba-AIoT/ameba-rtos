#ifndef __HOST_BT_FEATURE_H__
#define __HOST_BT_FEATURE_H__

/* DO NOT modify this file */

#include <platform_autoconf.h>
#ifdef CONFIG_BT_INIC
#include <sdn_inic_conf.h>
#elif defined(CONFIG_BT_CUSTOMER_XIAOMI)
#include <sdn_xiaomi_conf.h>
#else
#include <bt_api_config.h>
#endif

#if defined(RTK_BLE_4_2_DATA_LEN_EXT_SUPPORT) && RTK_BLE_4_2_DATA_LEN_EXT_SUPPORT
#define CONFIG_BLE_LL_DATA_LEN_EXT_ENABLE
#endif

#if defined(RTK_BLE_PRIVACY_SUPPORT) && RTK_BLE_PRIVACY_SUPPORT
#define CONFIG_BLE_LL_PRIVACY_ENABLE
#endif

#if defined(RTK_BLE_5_0_SET_PHYS_SUPPORT) && RTK_BLE_5_0_SET_PHYS_SUPPORT
#define CONFIG_BLE_LL_SET_PHY_ENABLE
#endif

#if (defined(RTK_BLE_5_0_AE_ADV_SUPPORT) && RTK_BLE_5_0_AE_ADV_SUPPORT) || \
    (defined(RTK_BLE_5_0_AE_SCAN_SUPPORT) && RTK_BLE_5_0_AE_SCAN_SUPPORT)
#define CONFIG_BLE_LL_EXT_ADV_ENABLE
#endif

#if defined(RTK_BLE_5_0_PA_ADV_SUPPORT) && RTK_BLE_5_0_PA_ADV_SUPPORT
#define CONFIG_BLE_LL_PA_ADV_ENABLE
#endif

#if defined(RTK_BLE_5_0_PA_SYNC_SUPPORT) && RTK_BLE_5_0_PA_SYNC_SUPPORT
#define CONFIG_BLE_LL_PA_SYNC_ENABLE
#endif

#if (defined(RTK_BLE_5_1_PAST_SENDER_SUPPORT) && RTK_BLE_5_1_PAST_SENDER_SUPPORT)
#define CONFIG_BLE_LL_PAST_SENDER_ENABLE
#endif

#if (defined(RTK_BLE_5_1_PAST_RECIPIENT_SUPPORT) && RTK_BLE_5_1_PAST_RECIPIENT_SUPPORT)
#define CONFIG_BLE_LL_PAST_RECEIVER_ENABLE
#endif

#if (defined(RTK_BLE_5_4_PAWR_ADV_SUPPORT) && RTK_BLE_5_4_PAWR_ADV_SUPPORT)
#define CONFIG_BLE_LL_PAWR_ADV_ENABLE
#endif

#if (defined(RTK_BLE_5_4_PAWR_SCAN_SUPPORT) && RTK_BLE_5_4_PAWR_SCAN_SUPPORT)
#define CONFIG_BLE_LL_PAWR_SCAN_ENABLE
#endif

#if (defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT)
#define CONFIG_BLE_LL_CS_ENABLE
#endif

#if (defined(RTK_BREDR_SUPPORT) && RTK_BREDR_SUPPORT)
#define CONFIG_BT_LL_CLASSIC_ENABLE
#endif

#ifdef CONFIG_MP_INCLUDED
#define CONFIG_BLE_LL_DTM_ENABLE
#endif

#define BLE_LL_MAX_CONN_NUM                               RTK_BLE_GAP_MAX_LINKS
#define BT_LL_MAX_CONN_NUM                                4

#endif
