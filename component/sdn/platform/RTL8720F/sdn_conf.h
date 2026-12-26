#ifndef __SDN_CONF_H__
#define __SDN_CONF_H__


//SDN Configuration
#define SDN_HAL_SUSPEND_ENABLE                                     1

//IC configuration
#define BT_LL_VERSION                                               BT_HCI_VERSION_6_0
#define BT_LL_HCI_REVISION                                          0x000A
#define BT_LL_LMP_SUB_VERSION                                       0x7098
#define BT_LL_COMPANY_ID                                            0x005D

//BT Feature
#define BT_LL_FEATURE_CONN_PARAM_REQ                                0
#define BT_LL_FEATURE_C2H_FLOWCTRL                                  1

#define BT_LL_BR_EDR_SUPPORT                                        0

//BT 4.2
#define BT_LL_FEATURE_BT42_LE_DATA_LENGTH_EXTENSION                 1

#define BT_LL_FEATURE_BT42_SECURE_CONNECTION                        1

#define BT_LL_FEATURE_BT42_EXTENDED_SCAN_FILTER_POLICY              1

#define BT_LL_FEATURE_BT42_LE_PRIVACY                               1

//BT 5.0
#define BT_LL_FEATURE_BT50_LE_2M_PHY                                1

#define BT_LL_FEATURE_BT50_LE_CODED_PHY                             1

#define BT_LL_FEATURE_BT50_LE_EXT_ADV                               1

#define BT_LL_FEATURE_BT50_LE_CHNL_SEL_ALGO_2                       1

//1: full ext adv. 0: ext adv HCI commands only support legacy adv PDUs (multiple sets), ADV_EXT_IND and AUX packets are not sent (code not compiled)
#define EXT_ADV_PDU_SUPPORT                                         1

//PA is pointed to by AUX_ADV_IND sent by ext adv, not available when EXT_ADV_PDU_SUPPORT is 0
#define BT_LL_FEATURE_BT50_LE_PA_ADV                                (0 && EXT_ADV_PDU_SUPPORT)

//Vendor ext scan: ADV_EXT_IND is dropped, AUX packets on secondary channel are not received (code not compiled)
#define EXT_SCAN_VENDOR                                             0

//PA sync is set up from AUX_ADV_IND received by ext scan, not available when EXT_SCAN_VENDOR is 1
#define BT_LL_FEATURE_BT50_LE_PA_SYNC                               (0 && !EXT_SCAN_VENDOR)

//BT 5.1
#define BT_LL_FEATURE_BT51_PAST                                     0
#define BT_LL_FEATURE_BT51_PAST_SENDER                              (BT_LL_FEATURE_BT51_PAST && (BT_LL_FEATURE_BT50_LE_PA_SYNC || BT_LL_FEATURE_BT50_LE_PA_ADV))
#define BT_LL_FEATURE_BT51_PAST_RECEIVER                            (BT_LL_FEATURE_BT51_PAST && BT_LL_FEATURE_BT50_LE_PA_SYNC)

//BT 5.3
#define BT_LL_FEATURE_BT53_LE_SUBRATE                               0

//BT 5.4
#define BT_LL_FEATURE_BT54_LE_PAWR                                  0
#define BT_LL_FEATURE_BT54_LE_PAWR_ADV                              (BT_LL_FEATURE_BT54_LE_PAWR && BT_LL_FEATURE_BT50_LE_PA_ADV)
#define BT_LL_FEATURE_BT54_LE_PAWR_SCAN                             (BT_LL_FEATURE_BT54_LE_PAWR && BT_LL_FEATURE_BT50_LE_PA_SYNC)

//BT 6.0
#define BT_LL_FEATURE_BT60_LE_CS                                    0

//BLE Role
#define BT_LL_LE_CENTRAL                                            1
#define BT_LL_LE_SCAN                                               1
#define BT_LL_SCAN_AND_INITIATE_IN_PARALLEL                         1
#define BT_LL_LE_PSD_SCAN                                           0

#if BT_LL_FEATURE_BT50_LE_EXT_ADV
#define BT_LL_LE_SCAN_SET_NUM                                       2
#else
#define BT_LL_LE_SCAN_SET_NUM                                       1
#endif

//BT parameter configuration
#define BT_LL_LE_MAX_ACCEPT_LIST_SIZE                               8

#define BT_LL_LE_SCAN_MAX_DUP_FILTER_NUM                            8

#define BT_LL_LE_MAX_PA_SYNC_LIST_SIZE                              8

#define BT_LL_LE_PA_SYNC_LIST_SIZE                                  8

#define BT_LL_LE_PAWR_SUBDATA_POOL_SIZE                             4

#define BT_LL_LE_PAWR_SYNC_RSP_BUF_NUM                              1

//BLE Controller generates ECC key pair
#if BT_LL_FEATURE_BT42_SECURE_CONNECTION
#define BT_LL_LE_CONTROLLER_GEN_ECC_KEY                             0
#endif

/* HW limitation */
#define SDN_BREDR_HDR_SW_PACK

#endif
