/**
 * @file      rtk_bt_common.h
 * @author    benling_xu@realsil.com.cn
 * @brief     Bluetooth common type and function definition.
 * @copyright Copyright (c) 2022. Realtek Semiconductor Corporation. All rights reserved.
 */

#ifndef __RTK_BT_COMMON_H__
#define __RTK_BT_COMMON_H__

#include <dlist.h>
#include <basic_types.h>
#include <bt_app_config.h>
#include <bt_debug.h>

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @addtogroup BT_Constants BT Constants
 * @{
 */
/**
 * @addtogroup BT_Common_Constants BT Common Constants
 * @{
 */

#define RTK_BT_API_LE_BASE          0x0     /*!< Base value of the LE API command/event groups. */
#define RTK_BT_API_BR_BASE          0x80    /*!< Base value of the BR/EDR API command/event groups. */
#define RTK_BT_API_COMMON_BASE      0xE0    /*!< Base value of the common API command/event groups. */
#define RTK_BT_API_TASK_EXIT        0xFF    /*!< Message value that makes the API task exit. */
#define RTK_BT_EVENT_TASK_EXIT      0xFF    /*!< Event group value that makes the BT event task exit. */
#define RTK_BT_DRC_EVENT_TASK_EXIT  0xFE    /*!< Reserved task exit value of the direct calling event, currently not used. */

/* BT Protocol/Profile UUID definitions. */
#define RTK_BT_UUID_SDP                            0x0001     /*!< SDP. */
#define RTK_BT_UUID_UDP                            0x0002     /*!< UDP. */
#define RTK_BT_UUID_RFCOMM                         0x0003     /*!< RFCOMM. */
#define RTK_BT_UUID_TCP                            0x0004     /*!< TCP. */
#define RTK_BT_UUID_TCSBIN                         0x0005     /*!< TCS-BIN. */
#define RTK_BT_UUID_TCSAT                          0x0006     /*!< TCS-AT. */
#define RTK_BT_UUID_ATT                            0x0007     /*!< ATT. */
#define RTK_BT_UUID_OBEX                           0x0008     /*!< OBEX. */
#define RTK_BT_UUID_IP                             0x0009     /*!< IP. */
#define RTK_BT_UUID_FTP                            0x000A     /*!< FTP. */
#define RTK_BT_UUID_HTTP                           0x000C     /*!< HTTP. */
#define RTK_BT_UUID_WSP                            0x000E     /*!< WSP. */
#define RTK_BT_UUID_BNEP                           0x000F     /*!< BNEP. */
#define RTK_BT_UUID_UPNP                           0x0010     /*!< UPNP. */
#define RTK_BT_UUID_HIDP                           0x0011     /*!< HID Protocol. */
#define RTK_BT_UUID_HC_CONTROL                     0x0012     /*!< HardcopyControlChannel. */
#define RTK_BT_UUID_HC_DATA                        0x0014     /*!< HardcopyDataChannel. */
#define RTK_BT_UUID_HC_NOTIFICATION                0x0016     /*!< HardcopyNotificationChannel. */
#define RTK_BT_UUID_AVCTP                          0x0017     /*!< AVCTP. */
#define RTK_BT_UUID_AVDTP                          0x0019     /*!< AVDTP. */
#define RTK_BT_UUID_CMTP                           0x001B     /*!< CMTP. */
#define RTK_BT_UUID_HDP_CTRL_CHANNEL               0x001E     /*!< MCAP Control Channel. */
#define RTK_BT_UUID_HDP_DATA_CHANNEL               0x001F     /*!< MCAP Data Channel. */
#define RTK_BT_UUID_RDTP                           0x00D1     /*!< RDTP. */

#define RTK_BT_UUID_L2CAP                          0x0100     /*!< L2CAP. */

#define RTK_BT_UUID_SERVICE_DISCOVERY_SERVER       0x1000     /*!< ServiceDiscoveryServerServiceClassID. */
#define RTK_BT_UUID_BROWSE_GROUP_DESCRIPTOR        0x1001     /*!< BrowseGroupDescriptorServiceClassID. */
#define RTK_BT_UUID_PUBLIC_BROWSE_GROUP            0x1002     /*!< PublicBrowseRoot. */
#define RTK_BT_UUID_SERIAL_PORT                    0x1101     /*!< Serial Port. */
#define RTK_BT_UUID_LAN_ACCESS                     0x1102     /*!< LANAccessUsingPPP. */
#define RTK_BT_UUID_DIAL_UP_NETWORKING             0x1103     /*!< Dial-up Networking. */
#define RTK_BT_UUID_IRMC_SYNC                      0x1104     /*!< IrMCSync. */
#define RTK_BT_UUID_OBEX_OBJECT_PUSH               0x1105     /*!< OBEXObjectPush. */
#define RTK_BT_UUID_OBEX_FILE_TRANSFER             0x1106     /*!< OBEX File Transfer. */
#define RTK_BT_UUID_IRM_SYNC_COMMAND               0x1107     /*!< IrMCSyncCommand. */
#define RTK_BT_UUID_HEADSET                        0x1108     /*!< Headset. */
#define RTK_BT_UUID_HEADSET_HS                     0x1131     /*!< Headset HS. */
#define RTK_BT_UUID_CORDLESS_TELEPHONY             0x1109     /*!< CordlessTelephony. */
#define RTK_BT_UUID_AUDIO_SOURCE                   0x110A     /*!< Audio Source. */
#define RTK_BT_UUID_AUDIO_SINK                     0x110B     /*!< Audio Sink. */
#define RTK_BT_UUID_AV_REMOTE_CONTROL_TARGET       0x110C     /*!< A/V Remote Control Target. */
#define RTK_BT_UUID_ADVANCED_AUDIO_DISTRIBUTION    0x110D     /*!< Advanced Audio Distribution. */
#define RTK_BT_UUID_AV_REMOTE_CONTROL              0x110E     /*!< A/V Remote Control. */
#define RTK_BT_UUID_AV_REMOTE_CONTROL_CONTROLLER   0x110F     /*!< A/V Remote Control Controller. */
#define RTK_BT_UUID_INTERCOM                       0x1110     /*!< Intercom. */
#define RTK_BT_UUID_FAX                            0x1111     /*!< Fax. */
#define RTK_BT_UUID_HEADSET_AUDIO_GATEWAY          0x1112     /*!< Headset Audio Gateway. */
#define RTK_BT_UUID_WAP                            0x1113     /*!< WAP. */
#define RTK_BT_UUID_WAP_CLIENT                     0x1114     /*!< WAP_CLIENT. */
#define RTK_BT_UUID_PANU                           0x1115     /*!< PANU. */
#define RTK_BT_UUID_NAP                            0x1116     /*!< NAP. */
#define RTK_BT_UUID_GN                             0x1117     /*!< GN. */
#define RTK_BT_UUID_DIRECT_PRINTING                0x1118     /*!< DirectPrinting. */
#define RTK_BT_UUID_REFERENCE_PRINTING             0x1119     /*!< ReferencePrinting. */
#define RTK_BT_UUID_IMAGING                        0x111A     /*!< Imaging. */
#define RTK_BT_UUID_IMAGING_RESPONDER              0x111B     /*!< Imaging Responder. */
#define RTK_BT_UUID_IMAGING_AUTOMATIC_ARCHIVE      0x111C     /*!< Imaging Automatic Archive. */
#define RTK_BT_UUID_REFERENCED_OBJECTS             0x111D     /*!< Imaging Referenced Objects. */
#define RTK_BT_UUID_HANDSFREE                      0x111E     /*!< Hands-Free. */
#define RTK_BT_UUID_HANDSFREE_AUDIO_GATEWAY        0x111F     /*!< AG Hands-Free. */
#define RTK_BT_UUID_DIRECT_PRINTING_REF_OBJECTS    0x1120     /*!< DirectPrintingReferenceObjects. */
#define RTK_BT_UUID_REFLECTED_UI                   0x1121     /*!< ReflectedUI. */
#define RTK_BT_UUID_BASIC_PRINTING                 0x1122     /*!< BasicPrinting. */
#define RTK_BT_UUID_PRINTING_STATUS                0x1123     /*!< PrintingStatus. */
#define RTK_BT_UUID_HUMAN_INTERFACE_DEVICE_SERVICE 0x1124     /*!< HID. */
#define RTK_BT_UUID_HARDCOPY_CABLE_REPLACEMENT     0x1125     /*!< HardcopyCableReplacement. */
#define RTK_BT_UUID_HCR_PRINT                      0x1126     /*!< HCR_Print. */
#define RTK_BT_UUID_HCR_SCAN                       0x1127     /*!< HCR_Scan. */
#define RTK_BT_UUID_COMMON_ISDN_ACCESS             0x1128     /*!< Common_ISDN_Access. */
#define RTK_BT_UUID_VIDEO_CONFERENCING_GW          0x1129     /*!< Video Conferencing Gateway. */
#define RTK_BT_UUID_SIM                            0x112D     /*!< SIM Access. */
#define RTK_BT_UUID_PBAP_PCE                       0x112E     /*!< PhoneBook Access Client. */
#define RTK_BT_UUID_PBAP_PSE                       0x112F     /*!< PhoneBook Access Server. */
#define RTK_BT_UUID_PBAP                           0x1130     /*!< PhoneBook Access Profile. */
#define RTK_BT_UUID_MSG_ACCESS_SERVER              0x1132     /*!< Message Access Server. */
#define RTK_BT_UUID_MSG_NOTIFICATION_SERVER        0x1133     /*!< Message Notification Server. */
#define RTK_BT_UUID_MSG_ACCESS_PROFILE             0x1134     /*!< Message Access profile. */
#define RTK_BT_UUID_PNP_INFORMATION                0x1200     /*!< PnPInformation. */
#define RTK_BT_UUID_GENERIC_NETWORKING             0x1201     /*!< Generic Networking. */
#define RTK_BT_UUID_GENERIC_FILE_TRANSFER          0x1202     /*!< Generic File Transfer. */
#define RTK_BT_UUID_GENERIC_AUDIO                  0x1203     /*!< Generic Audio. */
#define RTK_BT_UUID_GENERIC_TELEPHONY              0x1204     /*!< GenericTelephony. */
#define RTK_BT_UUID_HDP_PROFILE                    0x1400     /*!< HDP. */
#define RTK_BT_UUID_HDP_PROFILE_SOURCE             0x1401     /*!< HDP Source. */
#define RTK_BT_UUID_HDP_PROFILE_SINK               0x1402     /*!< HDP Sink. */
#define RTK_BT_UUID_GAP                            0x1800     /*!< GAP. */
#define RTK_BT_UUID_GATT                           0x1801     /*!< GATT. */

/* BT Protocol/Service Multiplexer definitions. */
#define RTK_BT_PSM_SDP                             0x0001     /*!< SDP. */
#define RTK_BT_PSM_RFCOMM                          0x0003     /*!< RFCOMM. */
#define RTK_BT_PSM_HID_CONTROL                     0x0011     /*!< HID_control. */
#define RTK_BT_PSM_HID_INTERRUPT                   0x0013     /*!< HID_interrupt. */
#define RTK_BT_PSM_AVCTP                           0x0017     /*!< AVCTP. */
#define RTK_BT_PSM_AVDTP                           0x0019     /*!< AVDTP. */
#define RTK_BT_PSM_AVCTP_BROWSING                  0x001B     /*!< AVCTP_browsing. */
#define RTK_BT_PSM_ATT                             0x001F     /*!< ATT. */
#define RTK_BT_PSM_RDTP                            0x00D1     /*!< RDTP. */
#define RTK_BT_PSM_EATT                            0x0027     /*!< EATT. */

/**
 * @}
 */
/**
 * @}
 */

/**
 * @addtogroup BT_Types BT Types
 * @{
 */
/**
 * @addtogroup BT_Common_Types BT Common Types
 * @{
 */

/**
 * @typedef   rtk_bt_profile_t
 * @brief     Bluetooth profile type bit mask.
 */
typedef enum {
	RTK_BT_PROFILE_GATTS    =  BIT0,     /*!< GATT Server. */
	RTK_BT_PROFILE_GATTC    =  BIT1,     /*!< GATT Client. */
	RTK_BT_PROFILE_A2DP     =  BIT2,     /*!< Advanced Audio Distribution Profile. */
	RTK_BT_PROFILE_AVRCP    =  BIT3,     /*!< Audio/Video Remote Control Profile. */
	RTK_BT_PROFILE_SDP      =  BIT4,     /*!< Service Discovery Protocol. */
	RTK_BT_PROFILE_LEAUDIO  =  BIT5,     /*!< LE Audio. */
	RTK_BT_PROFILE_LE_ISO   =  BIT6,     /*!< LE Isochronous Channels. */
	RTK_BT_PROFILE_BAP      =  BIT7,     /*!< Basic Audio Profile. */
	RTK_BT_PROFILE_CAP      =  BIT8,     /*!< Common Audio Profile. */
	RTK_BT_PROFILE_SPP      =  BIT9,     /*!< Serial Port Profile. */
	RTK_BT_PROFILE_RFC      =  BIT10,    /*!< RFCOMM protocol. */
	RTK_BT_PROFILE_HFP      =  BIT11,    /*!< Hands-Free Profile. */
	RTK_BT_PROFILE_PBAP     =  BIT12,    /*!< Phone Book Access Profile. */
	RTK_BT_PROFILE_MESH     =  BIT13,    /*!< Bluetooth Mesh. */
	RTK_BT_PROFILE_HID      =  BIT14,    /*!< Human Interface Device Profile. */
	RTK_BT_PROFILE_TMAP     =  BIT15,    /*!< Telephony and Media Audio Profile. */
	RTK_BT_PROFILE_GMAP     =  BIT16,    /*!< Gaming Audio Profile. */
} rtk_bt_profile_t;

/************************************** BLE group **************************************/

/**
 * @typedef   rtk_bt_le_group_t
 * @brief     Bluetooth LE action/event group.
 */
typedef enum {
	RTK_BT_LE_GP_GAP = RTK_BT_API_LE_BASE,                             /*!< LE GAP group. */
	RTK_BT_LE_GP_GATTC,                                                /*!< LE GATT Client group. */
	RTK_BT_LE_GP_GATTS,                                                /*!< LE GATT Server group. */
	RTK_BT_LE_GP_ISO,                                                  /*!< LE ISO group. */
	RTK_BT_LE_GP_BAP,                                                  /*!< LE Audio BAP group. */
	RTK_BT_LE_GP_CAP,                                                  /*!< LE Audio CAP group. */
	RTK_BT_LE_GP_TMAP,                                                 /*!< LE Audio TMAP group. */
	RTK_BT_LE_GP_GMAP,                                                 /*!< LE Audio GMAP group. */
	RTK_BT_LE_GP_MESH_STACK,                                           /*!< LE Mesh stack group. */
	RTK_BT_LE_GP_MESH_CONFIG_CLIENT_MODEL,                             /*!< LE Mesh config client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_ONOFF_CLIENT_MODEL,                      /*!< LE Mesh generic OnOff client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_ONOFF_SERVER_MODEL,                      /*!< LE Mesh generic OnOff server model group. */
	RTK_BT_LE_GP_MESH_DATATRANS_MODEL,                                 /*!< LE Mesh Datatrans model group. */
	RTK_BT_LE_GP_MESH_REMOTE_PROV_CLIENT_MODEL,                        /*!< LE Mesh remote provisioning client model group. */
	RTK_BT_LE_GP_MESH_REMOTE_PROV_SERVER_MODEL,                        /*!< LE Mesh remote provisioning server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_LIGHTNESS_CLIENT_MODEL,                    /*!< LE Mesh light lightness client model group. */
	RTK_BT_LE_GP_MESH_LIGHT_CTL_CLIENT_MODEL,                          /*!< LE Mesh light CTL client model group. */
	RTK_BT_LE_GP_MESH_LIGHT_HSL_CLIENT_MODEL,                          /*!< LE Mesh light HSL client model group. */
	RTK_BT_LE_GP_MESH_LIGHT_XYL_CLIENT_MODEL,                          /*!< LE Mesh light XYL client model group. */
	RTK_BT_LE_GP_MESH_LIGHT_LC_CLIENT_MODEL,                           /*!< LE Mesh light LC client model group. */
	RTK_BT_LE_GP_MESH_LIGHT_LIGHTNESS_SERVER_MODEL,                    /*!< LE Mesh light lightness server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_LIGHTNESS_SETUP_SERVER_MODEL,              /*!< LE Mesh light lightness setup server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_CTL_SERVER_MODEL,                          /*!< LE Mesh light CTL server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_CTL_SETUP_SERVER_MODEL,                    /*!< LE Mesh light CTL setup server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_CTL_TEMPERATURE_SERVER_MODEL,              /*!< LE Mesh light CTL temperature server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_HSL_SERVER_MODEL,                          /*!< LE Mesh light HSL server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_HSL_HUE_SERVER_MODEL,                      /*!< LE Mesh light HSL hue server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_HSL_SATURATION_SERVER_MODEL,               /*!< LE Mesh light HSL saturation server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_HSL_SETUP_SERVER_MODEL,                    /*!< LE Mesh light HSL setup server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_XYL_SERVER_MODEL,                          /*!< LE Mesh light XYL server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_XYL_SETUP_SERVER_MODEL,                    /*!< LE Mesh light XYL setup server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_LC_SERVER_MODEL,                           /*!< LE Mesh light LC server model group. */
	RTK_BT_LE_GP_MESH_LIGHT_LC_SETUP_SERVER_MODEL,                     /*!< LE Mesh light LC setup server model group. */
	RTK_BT_LE_GP_MESH_TIME_CLIENT_MODEL,                               /*!< LE Mesh time client model group. */
	RTK_BT_LE_GP_MESH_TIME_SERVER_MODEL,                               /*!< LE Mesh time server model group. */
	RTK_BT_LE_GP_MESH_TIME_SETUP_SERVER_MODEL,                         /*!< LE Mesh time setup server model group. */
	RTK_BT_LE_GP_MESH_SCHEDULER_CLIENT_MODEL,                          /*!< LE Mesh scheduler client model group. */
	RTK_BT_LE_GP_MESH_SCHEDULER_SERVER_MODEL,                          /*!< LE Mesh scheduler server model group. */
	RTK_BT_LE_GP_MESH_SCHEDULER_SETUP_SERVER_MODEL,                    /*!< LE Mesh scheduler setup server model group. */
	RTK_BT_LE_GP_MESH_SCENE_CLIENT_MODEL,                              /*!< LE Mesh scene client model group. */
	RTK_BT_LE_GP_MESH_SCENE_SERVER_MODEL,                              /*!< LE Mesh scene server model group. */
	RTK_BT_LE_GP_MESH_SCENE_SETUP_SERVER_MODEL,                        /*!< LE Mesh scene setup server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_DEFAULT_TRANSITION_TIME_CLIENT_MODEL,    /*!< LE Mesh generic default transition time client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_DEFAULT_TRANSITION_TIME_SERVER_MODEL,    /*!< LE Mesh generic default transition time server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_LEVEL_CLIENT_MODEL,                      /*!< LE Mesh generic level client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_LEVEL_SERVER_MODEL,                      /*!< LE Mesh generic level server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_POWER_ON_OFF_CLIENT_MODEL,               /*!< LE Mesh generic power OnOff client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_POWER_ON_OFF_SERVER_MODEL,               /*!< LE Mesh generic power OnOff server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_POWER_ON_OFF_SETUP_SERVER_MODEL,         /*!< LE Mesh generic power OnOff setup server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_POWER_LEVEL_CLIENT_MODEL,                /*!< LE Mesh generic power level client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_POWER_LEVEL_SERVER_MODEL,                /*!< LE Mesh generic power level server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_POWER_LEVEL_SETUP_SERVER_MODEL,          /*!< LE Mesh generic power level setup server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_BATTERY_CLIENT_MODEL,                    /*!< LE Mesh generic battery client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_BATTERY_SERVER_MODEL,                    /*!< LE Mesh generic battery server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_LOCATION_CLIENT_MODEL,                   /*!< LE Mesh generic location client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_LOCATION_SERVER_MODEL,                   /*!< LE Mesh generic location server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_LOCATION_SETUP_SERVER_MODEL,             /*!< LE Mesh generic location setup server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_PROPERTY_CLIENT_MODEL,                   /*!< LE Mesh generic property client model group. */
	RTK_BT_LE_GP_MESH_GENERIC_USER_PROPERTY_SERVER_MODEL,              /*!< LE Mesh generic user property server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_ADMIN_PROPERTY_SERVER_MODEL,             /*!< LE Mesh generic admin property server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_MANU_PROPERTY_SERVER_MODEL,              /*!< LE Mesh generic manufacturer property server model group. */
	RTK_BT_LE_GP_MESH_GENERIC_CLIENT_PROPERTY_SERVER_MODEL,            /*!< LE Mesh generic client property server model group. */
	RTK_BT_LE_GP_MESH_SENSOR_CLIENT_MODEL,                             /*!< LE Mesh sensor client model group. */
	RTK_BT_LE_GP_MESH_SENSOR_SERVER_MODEL,                             /*!< LE Mesh sensor server model group. */
	RTK_BT_LE_GP_MESH_SENSOR_SETUP_SERVER_MODEL,                       /*!< LE Mesh sensor setup server model group. */
	RTK_BT_LE_GP_MESH_HEALTH_CLIENT_MODEL,                             /*!< LE Mesh health client model group. */
	RTK_BT_LE_GP_MESH_HEALTH_SERVER_MODEL,                             /*!< LE Mesh health server model group. */
	RTK_BT_LE_GP_MESH_DIRECTED_FORWARDING_CLIENT_MODEL,                /*!< LE Mesh directed forwarding client model group. */
	RTK_BT_LE_GP_MESH_DIRECTED_FORWARDING_COMMON,                      /*!< LE Mesh directed forwarding common group. */
	RTK_BT_LE_GP_MESH_SUBNET_BRIDGE_CLIENT_MODEL,                      /*!< LE Mesh subnet bridge client model group. */
	RTK_BT_LE_GP_MESH_PRIVATE_BEACON_CLIENT_MODEL,                     /*!< LE Mesh private beacon client model group. */
	RTK_BT_LE_GP_MESH_DFU_INITIATOR_MODEL,                             /*!< LE Mesh DFU initiator model group. */
	RTK_BT_LE_GP_MESH_DFU_STANDALONE_UPDATER_MODEL,                    /*!< LE Mesh DFU standalone updater model group. */
	RTK_BT_LE_GP_MESH_DFU_DISTRIBUTOR_MODEL,                           /*!< LE Mesh DFU distributor model group. */
	RTK_BT_LE_GP_MESH_DFU_TARGET_MODEL,                                /*!< LE Mesh DFU target model group. */
	RTK_BT_LE_GP_CS,                                                   /*!< LE Channel Sounding group. */
	RTK_BT_LE_GP_MAX,                                                  /*!< Reserved. */
} rtk_bt_le_group_t;

/**
 * @typedef   rtk_bt_le_gap_act_t
 * @brief     Bluetooth LE GAP action.
 */
typedef enum {
	RTK_BT_LE_GAP_ACT_GET_VERSION = 1,                      /*!< Get the local stack version information. */
	RTK_BT_LE_GAP_ACT_GET_DEVICE_ADDR,                      /*!< Get the local public device address. */
	RTK_BT_LE_GAP_ACT_SET_DEVICE_NAME,                      /*!< Set the GAP Device Name characteristic value. */
	RTK_BT_LE_GAP_ACT_SET_APPEARANCE,                       /*!< Set the GAP Appearance characteristic value. */
	RTK_BT_LE_GAP_ACT_SET_PREFERRED_CONN_PARAM,             /*!< Set the Peripheral Preferred Connection Parameters characteristic value. */
	RTK_BT_LE_GAP_ACT_SET_RAND_ADDR,                        /*!< Set the random address of the local device. */
	RTK_BT_LE_GAP_ACT_GEN_RAND_ADDR,                        /*!< Generate a random address of the specified type. */
	RTK_BT_LE_GAP_ACT_CFG_LOCAL_IDENT_ADDR,                 /*!< Configure the local identity address. */
	RTK_BT_LE_GAP_ACT_SET_ADV_DATA,                         /*!< Set the legacy advertising data. */
	RTK_BT_LE_GAP_ACT_SET_SCAN_RSP_DATA,                    /*!< Set the legacy scan response data. */
	RTK_BT_LE_GAP_ACT_START_ADV,                            /*!< Start legacy advertising. */
	RTK_BT_LE_GAP_ACT_STOP_ADV,                             /*!< Stop legacy advertising. */
	RTK_BT_LE_GAP_ACT_GET_ADV_PARAM,                        /*!< Get the configured advertising parameters. */
	RTK_BT_LE_GAP_ACT_SCAN_INFO_FILTER,                     /*!< Configure the host-side scan info filter. */
	RTK_BT_LE_GAP_ACT_SET_SCAN_PARAM,                       /*!< Set the legacy scan parameters. */
	RTK_BT_LE_GAP_ACT_GET_SCAN_PARAM,                       /*!< Get the legacy scan parameters. */
	RTK_BT_LE_GAP_ACT_START_SCAN,                           /*!< Start legacy scanning. */
	RTK_BT_LE_GAP_ACT_STOP_SCAN,                            /*!< Stop legacy scanning. */
	RTK_BT_LE_GAP_ACT_CONN,                                 /*!< Initiate a legacy LE connection. */
	RTK_BT_LE_GAP_ACT_CONN_CANCEL,                          /*!< Cancel an ongoing LE connection establishment. */
	RTK_BT_LE_GAP_ACT_DISCONN,                              /*!< Disconnect an LE connection. */
	RTK_BT_LE_GAP_ACT_DISCONN_WITH_REASON,                  /*!< Disconnect an LE connection with a specified reason code. */
	RTK_BT_LE_GAP_ACT_UPDATE_CONN_PARAM,                    /*!< Request an update of the LE connection parameters. */
	RTK_BT_LE_GAP_ACT_READ_RSSI,                            /*!< Read the RSSI of an LE connection. */
	RTK_BT_LE_GAP_ACT_READ_REMOTE_VERSION,                  /*!< Read the version information of the remote device. */
	RTK_BT_LE_GAP_ACT_MODIFY_WHITELIST,                     /*!< Modify the Filter Accept List. */
	RTK_BT_LE_GAP_ACT_GET_CONN_INFO,                        /*!< Get the information of an LE connection. */
	RTK_BT_LE_GAP_ACT_GET_DEV_STATE,                        /*!< Get the current GAP device state. */
	RTK_BT_LE_GAP_ACT_GET_ACTIVE_CONN,                      /*!< Get the number and handles of the active LE connections. */
	RTK_BT_LE_GAP_ACT_GET_CONN_HANDLE_BY_ADDR,              /*!< Get the connection handle by the peer device address. */
	RTK_BT_LE_GAP_ACT_GET_MTU_SIZE,                         /*!< Get the negotiated ATT MTU size of an LE connection. */
	RTK_BT_LE_GAP_ACT_SET_MAX_MTU_SIZE,                     /*!< Set the maximum ATT MTU size proposed by the local device. */
	RTK_BT_LE_GAP_ACT_SET_CHANNELS,                         /*!< Set the LE channel map. */
	RTK_BT_LE_GAP_ACT_SET_DATA_LEN,                         /*!< Request a data length update of an LE connection. */
	RTK_BT_LE_GAP_ACT_SET_PHY,                              /*!< Request a PHY update of an LE connection. */
	RTK_BT_LE_GAP_ACT_PRIVACY_INIT,                         /*!< Initialize LE privacy. */
	RTK_BT_LE_GAP_ACT_SET_PRIVACY_MODE,                     /*!< Set the privacy mode for a peer identity address. */
	RTK_BT_LE_GAP_ACT_READ_LOCAL_RESOLV_ADDR,               /*!< Read the local Resolvable Private Address used with a peer. */
	RTK_BT_LE_GAP_ACT_READ_PEER_RESOLV_ADDR,                /*!< Read the Resolvable Private Address used by a peer. */
	RTK_BT_LE_GAP_ACT_SET_PAIRING_MODE,                     /*!< Set the pairing mode of the Security Manager. */
	RTK_BT_LE_GAP_ACT_SET_SEC_PARAM,                        /*!< Set the security parameters of the Security Manager. */
	RTK_BT_LE_GAP_ACT_GET_SEC_PARAM,                        /*!< Get the security parameters of the Security Manager. */
	RTK_BT_LE_GAP_ACT_START_SECURITY,                       /*!< Initiate or request a security upgrade of an LE connection. */
	RTK_BT_LE_GAP_ACT_PAIRING_CONFIRM,                      /*!< Respond to a Just Works pairing confirmation request. */
	RTK_BT_LE_GAP_ACT_PASSKEY_ENTRY,                        /*!< Provide the passkey entered by the user. */
	RTK_BT_LE_GAP_ACT_PASSKEY_CONFIRM,                      /*!< Confirm or reject the displayed passkey. */
	RTK_BT_LE_GAP_ACT_OOB_KEY_INPUT,                        /*!< Provide the OOB temporary key for legacy OOB pairing. */
	RTK_BT_LE_GAP_ACT_GET_SC_LOCAL_OOB,                     /*!< Get the local OOB data for Secure Connections pairing. */
	RTK_BT_LE_GAP_ACT_INPUT_SC_PEER_OOB,                    /*!< Provide the peer OOB data for Secure Connections pairing. */
	RTK_BT_LE_GAP_ACT_GET_BOND_NUM,                         /*!< Get the number of bonded devices. */
	RTK_BT_LE_GAP_ACT_GET_BOND_INFO,                        /*!< Get the information of the bonded devices. */
	RTK_BT_LE_GAP_ACT_DELETE_BOND_DEVICE,                   /*!< Delete a bonded device. */
	RTK_BT_LE_GAP_ACT_CLEAR_BOND_LIST,                      /*!< Clear all bonded devices. */
	RTK_BT_LE_GAP_ACT_SET_EXT_ADV_DATA,                     /*!< Set the extended advertising data. */
	RTK_BT_LE_GAP_ACT_SET_EXT_SCAN_RSP_DATA,                /*!< Set the extended scan response data. */
	RTK_BT_LE_GAP_ACT_CREATE_EXT_ADV,                       /*!< Create an extended advertising set. */
	RTK_BT_LE_GAP_ACT_START_EXT_ADV,                        /*!< Start extended advertising. */
	RTK_BT_LE_GAP_ACT_STOP_EXT_ADV,                         /*!< Stop extended advertising. */
	RTK_BT_LE_GAP_ACT_REMOVE_EXT_ADV,                       /*!< Remove an extended advertising set. */
	RTK_BT_LE_GAP_ACT_GET_EXT_ADV_HANDLE_BY_CONN_HANDLE,    /*!< Get the extended advertising handle by the connection handle. */
	RTK_BT_LE_GAP_ACT_EXT_SCAN_SET_PARAM,                   /*!< Set the extended scan parameters. */
	RTK_BT_LE_GAP_ACT_EXT_SCAN_START,                       /*!< Start extended scanning. */
	RTK_BT_LE_GAP_ACT_EXT_SCAN_STOP,                        /*!< Stop extended scanning. */
	RTK_BT_LE_GAP_ACT_EXT_CONN,                             /*!< Initiate an extended LE connection. */
	RTK_BT_LE_GAP_ACT_START_PA,                             /*!< Start periodic advertising. */
	RTK_BT_LE_GAP_ACT_STOP_PA,                              /*!< Stop periodic advertising. */
	RTK_BT_LE_GAP_ACT_UPDATE_PA,                            /*!< Update the periodic advertising data. */
	RTK_BT_LE_GAP_ACT_PA_SYNC_MODIFY_ADV_LIST,              /*!< Modify the Periodic Advertiser List. */
	RTK_BT_LE_GAP_ACT_PA_SYNC_CREATE,                       /*!< Create a synchronization to a periodic advertising train. */
	RTK_BT_LE_GAP_ACT_PA_SYNC_TERMINATE,                    /*!< Terminate or cancel a periodic advertising synchronization. */
	RTK_BT_LE_GAP_ACT_PAST_TRANSFER,                        /*!< Transfer periodic advertising sync information to a connected peer. */
	RTK_BT_LE_GAP_ACT_PAST_RECV_SET,                        /*!< Set the PAST reception parameters of a connection. */
	RTK_BT_LE_GAP_ACT_DEFAULT_PAST_RECV_SET,                /*!< Set the default PAST reception parameters. */
	RTK_BT_LE_GAP_ACT_GET_TX_PENDING_NUM,                   /*!< Get the number of pending TX packets of a connection. */
	RTK_BT_LE_GAP_ACT_READ_LOCAL_TX_POWER,                  /*!< Read the local TX power level. */
	RTK_BT_LE_GAP_ACT_READ_REMOTE_TX_POWER,                 /*!< Read the remote TX power level. */
	RTK_BT_LE_GAP_ACT_TX_POWER_REPORT_SET,                  /*!< Enable or disable TX power level reporting. */
	RTK_BT_LE_GAP_ACT_GET_CONN_ID,                          /*!< Get the connection ID by the connection handle. */
	RTK_BT_LE_GAP_ACT_ADV_STATE,                            /*!< Check whether the advertising state is idle. */
	RTK_BT_LE_GAP_ACT_GET_ANTENNA_INFO,                     /*!< Get the antenna information of the controller. */
	RTK_BT_LE_GAP_ACT_CONNLESS_CTE_TX_START,                /*!< Start connectionless CTE transmission. */
	RTK_BT_LE_GAP_ACT_CONNLESS_CTE_TX_STOP,                 /*!< Stop connectionless CTE transmission. */
	RTK_BT_LE_GAP_ACT_CONNLESS_CTE_RX_START,                /*!< Start connectionless CTE reception. */
	RTK_BT_LE_GAP_ACT_CONNLESS_CTE_RX_STOP,                 /*!< Stop connectionless CTE reception. */
	RTK_BT_LE_GAP_ACT_CONN_CTE_TX_START,                    /*!< Start connection-oriented CTE transmission. */
	RTK_BT_LE_GAP_ACT_CONN_CTE_TX_STOP,                     /*!< Stop connection-oriented CTE transmission. */
	RTK_BT_LE_GAP_ACT_CONN_CTE_RX_START,                    /*!< Start connection-oriented CTE reception. */
	RTK_BT_LE_GAP_ACT_CONN_CTE_RX_STOP,                     /*!< Stop connection-oriented CTE reception. */
	RTK_BT_LE_GAP_ACT_PAWR_SET_SUBEVENT_DATA,               /*!< Set the subevent data of Periodic Advertising with Responses. */
	RTK_BT_LE_GAP_ACT_PAWR_SET_RESPONSE_DATA,               /*!< Set the response data of Periodic Advertising with Responses. */
	RTK_BT_LE_GAP_ACT_PAWR_SYNC_SUBEVENT,                   /*!< Set the subevents to synchronize with in Periodic Advertising with Responses. */
	RTK_BT_LE_GAP_ACT_PAWR_CONN,                            /*!< Initiate a connection on a PAwR train. */
	RTK_BT_LE_GAP_ACT_COC_REG_PSM,                          /*!< Register or unregister an LE COC PSM. */
	RTK_BT_LE_GAP_ACT_COC_SET_PSM_SECURITY,                 /*!< Set the security requirements of an LE COC PSM. */
	RTK_BT_LE_GAP_ACT_COC_SET_PARAM,                        /*!< Set an LE COC protocol parameter. */
	RTK_BT_LE_GAP_ACT_COC_GET_CHAN_PARAM,                   /*!< Get a parameter of an LE COC channel. */
	RTK_BT_LE_GAP_ACT_COC_CONN,                             /*!< Initiate an LE COC connection. */
	RTK_BT_LE_GAP_ACT_COC_DISCONN,                          /*!< Disconnect an LE COC channel. */
	RTK_BT_LE_GAP_ACT_COC_SEND_DATA,                        /*!< Send data over an LE COC channel. */
	RTK_BT_LE_GAP_ACT_DTM_RX_TEST_V1,                       /*!< Start a DTM receiver test, version 1. */
	RTK_BT_LE_GAP_ACT_DTM_RX_TEST_V2,                       /*!< Start a DTM receiver test, version 2. */
	RTK_BT_LE_GAP_ACT_DTM_RX_TEST_V3,                       /*!< Start a DTM receiver test, version 3. */
	RTK_BT_LE_GAP_ACT_DTM_TX_TEST_V1,                       /*!< Start a DTM transmitter test, version 1. */
	RTK_BT_LE_GAP_ACT_DTM_TX_TEST_V2,                       /*!< Start a DTM transmitter test, version 2. */
	RTK_BT_LE_GAP_ACT_DTM_TX_TEST_V3,                       /*!< Start a DTM transmitter test, version 3. */
	RTK_BT_LE_GAP_ACT_DTM_TX_TEST_V4,                       /*!< Start a DTM transmitter test, version 4. */
	RTK_BT_LE_GAP_ACT_DTM_END_TEST,                         /*!< End the DTM test. */
	RTK_BT_LE_GAP_ACT_MAX,                                  /*!< Reserved. */
} rtk_bt_le_gap_act_t;

/**
 * @typedef   rtk_bt_le_gap_evt_t
 * @brief     Bluetooth LE GAP event indication.
 * @note      By default, the event callback message is sent from the stack (API task) to the event task and executed in the event task.
 *            If the event is direct calling, the callback is executed directly in the API task. This is designed for events whose callback returns
 *            a result that affects the stack's behavior.
 *            BT APIs cannot be called in the callback of a direct calling event.
 */
typedef enum {
	RTK_BT_LE_GAP_EVT_ADV_START_IND = 1,             /*!< Indicate LE legacy advertising started, with msg @ref rtk_bt_le_adv_start_ind_t. */
	RTK_BT_LE_GAP_EVT_ADV_STOP_IND,                  /*!< Indicate LE legacy advertising stopped, with msg @ref rtk_bt_le_adv_stop_ind_t. */
	RTK_BT_LE_GAP_EVT_CONNECT_IND,                   /*!< Indicate LE connection completed, with msg @ref rtk_bt_le_conn_ind_t. */
	RTK_BT_LE_GAP_EVT_DISCONN_IND,                   /*!< Indicate LE disconnection completed, with msg @ref rtk_bt_le_disconn_ind_t. */
	RTK_BT_LE_GAP_EVT_SCAN_START_IND,                /*!< Indicate LE legacy scan started, with msg @ref rtk_bt_le_scan_start_ind_t. */
	RTK_BT_LE_GAP_EVT_SCAN_RES_IND,                  /*!< Indicate LE legacy scan result, with msg @ref rtk_bt_le_scan_res_ind_t. */
	RTK_BT_LE_GAP_EVT_SCAN_STOP_IND,                 /*!< Indicate LE legacy scan stopped, with msg @ref rtk_bt_le_scan_stop_ind_t. */
	RTK_BT_LE_GAP_EVT_CONN_UPDATE_IND,               /*!< Indicate LE connection parameters updated, with msg @ref rtk_bt_le_conn_update_ind_t. */
	RTK_BT_LE_GAP_EVT_REMOTE_CONN_UPDATE_REQ_IND,    /*!< Indicate LE connection parameter update request from the remote device, with msg
                                                      *   @ref rtk_bt_le_remote_conn_update_req_ind_t. Direct calling event, BT APIs cannot be called
                                                      *   in its callback. */
	RTK_BT_LE_GAP_EVT_DATA_LEN_CHANGE_IND,           /*!< Indicate LE data length changed, with msg @ref rtk_bt_le_data_len_change_ind_t. */
	RTK_BT_LE_GAP_EVT_PHY_UPDATE_IND,                /*!< Indicate LE PHY updated, with msg @ref rtk_bt_le_phy_update_ind_t. */
	RTK_BT_LE_GAP_EVT_READ_REMOTE_VERSION_IND,       /*!< Indicate LE remote version information read completed, with msg
                                                      *   @ref rtk_bt_le_read_remote_version_ind_t. */
	RTK_BT_LE_GAP_EVT_AUTH_PAIRING_CONFIRM_IND,      /*!< Indicate LE Just Works pairing needs confirmation, with msg @ref rtk_bt_le_auth_pair_cfm_ind_t. */
	RTK_BT_LE_GAP_EVT_AUTH_PASSKEY_DISPLAY_IND,      /*!< Indicate LE pairing passkey needs to be displayed, with msg @ref rtk_bt_le_auth_key_display_ind_t. */
	RTK_BT_LE_GAP_EVT_AUTH_PASSKEY_INPUT_IND,        /*!< Indicate LE pairing passkey needs to be input, with msg @ref rtk_bt_le_auth_key_input_ind_t. */
	RTK_BT_LE_GAP_EVT_AUTH_PASSKEY_CONFIRM_IND,      /*!< Indicate LE pairing passkey needs to be confirmed, with msg @ref rtk_bt_le_auth_key_cfm_ind_t. */
	RTK_BT_LE_GAP_EVT_AUTH_OOB_KEY_INPUT_IND,        /*!< Indicate LE pairing OOB key needs to be input, with msg @ref rtk_bt_le_auth_oob_input_ind_t. */
	RTK_BT_LE_GAP_EVT_AUTH_COMPLETE_IND,             /*!< Indicate LE authentication completed, with msg @ref rtk_bt_le_auth_complete_ind_t. */
	RTK_BT_LE_GAP_EVT_BOND_MODIFY_IND,               /*!< Indicate LE bond information modified, with msg @ref rtk_bt_le_bond_modify_ind_t. */
	RTK_BT_LE_GAP_EVT_EXT_ADV_IND,                   /*!< Indicate LE extended advertising state changed, with msg @ref rtk_bt_le_ext_adv_ind_t. */
	RTK_BT_LE_GAP_EVT_EXT_SCAN_RES_IND,              /*!< Indicate LE extended scan result, with msg @ref rtk_bt_le_ext_scan_res_ind_t. */
	RTK_BT_LE_GAP_EVT_PA_IND,                        /*!< Indicate LE periodic advertising state changed, with msg @ref rtk_bt_le_pa_ind_t. */
	RTK_BT_LE_GAP_EVT_PA_SYNC_STATE_IND,             /*!< Indicate LE periodic advertising synchronization state changed, with msg
                                                      *   @ref rtk_bt_le_pa_sync_ind_t. */
	RTK_BT_LE_GAP_EVT_PA_ADV_REPORT_IND,             /*!< Indicate LE periodic advertising report received, with msg @ref rtk_bt_le_pa_adv_report_ind_t. */
	RTK_BT_LE_GAP_EVT_RESOLV_LIST_MODIFY_IND,        /*!< Indicate LE resolving list modified, with msg @ref rtk_bt_le_modify_resolv_list_ind_t. */
	RTK_BT_LE_GAP_EVT_RESOLV_LIST_PENDING_IND,       /*!< Indicate LE resolving list modification is pending, with msg
                                                      *   @ref rtk_bt_le_resolv_list_pending_ind_t. */
	RTK_BT_LE_GAP_EVT_TXPOWER_REPORT_IND,            /*!< Indicate LE TX power level report, with msg @ref rtk_bt_le_txpower_ind_t. */
	RTK_BT_LE_GAP_EVT_CONNLESS_CTE_TX_STATE_IND,     /*!< Indicate LE connectionless CTE transmit state, with msg @ref rtk_bt_le_gap_connless_cte_tx_ind_t. */
	RTK_BT_LE_GAP_EVT_CONNLESS_IQ_REPORT_IND,        /*!< Indicate LE connectionless IQ report, with msg @ref rtk_bt_le_gap_connless_iq_report_ind_t. */
	RTK_BT_LE_GAP_EVT_CONN_IQ_REPORT_IND,            /*!< Indicate LE connection IQ report, with msg @ref rtk_bt_le_gap_conn_iq_report_ind_t. */
	RTK_BT_LE_GAP_EVT_CONN_CTE_REQ_FAIL_IND,         /*!< Indicate LE CTE request failure, with msg @ref rtk_bt_le_gap_cte_req_fail_ind_t. */
	RTK_BT_LE_GAP_EVT_PAWR_DATA_REQ_IND,             /*!< Indicate LE periodic advertising subevent data request, with msg
                                                      *   @ref rtk_bt_le_gap_pawr_data_req_ind_t. */
	RTK_BT_LE_GAP_EVT_PAWR_RSP_IND,                  /*!< Indicate LE periodic advertising response from the synchronized device, with msg
                                                      *   @ref rtk_bt_le_gap_pawr_rsp_ind_t. */
	RTK_BT_LE_GAP_EVT_COC_CONNECT_IND,               /*!< Indicate LE COC connection completed, with msg @ref rtk_bt_le_coc_conn_state_ind_t. */
	RTK_BT_LE_GAP_EVT_COC_DISCONNECT_IND,            /*!< Indicate LE COC disconnection completed, with msg @ref rtk_bt_le_coc_conn_state_ind_t. */
	RTK_BT_LE_GAP_EVT_COC_SEND_DATA_RESULT_IND,      /*!< Indicate LE COC send data result, with msg @ref rtk_bt_le_coc_send_data_res_ind_t. */
	RTK_BT_LE_GAP_EVT_COC_RECEIVE_DATA_IND,          /*!< Indicate LE COC data received, with msg @ref rtk_bt_le_coc_receive_data_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_SECURITY_ENABLE_IND,        /*!< Indicate CS security enabled, with msg @ref rtk_bt_le_cs_security_enable_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_CONFIG_COMPLETE_IND,        /*!< Indicate CS config create/remove complete, with msg @ref rtk_bt_le_cs_config_complete_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_PROCEDURE_ENABLE_IND,       /*!< Indicate CS procedure enable complete, with msg @ref rtk_bt_le_cs_proc_enable_complete_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_IND,            /*!< Indicate CS remote capabilities (v1 event), with msg @ref rtk_bt_le_cs_read_remote_caps_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_V2_IND,         /*!< Indicate CS remote capabilities (v2 event), with msg @ref rtk_bt_le_cs_read_remote_caps_v2_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_REMOTE_FAE_IND,             /*!< Indicate CS remote FAE table, with msg @ref rtk_bt_le_cs_read_remote_fae_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_SUBEVENT_RESULT_IND,        /*!< Indicate CS subevent result, with msg @ref rtk_bt_le_cs_subevent_result_ind_t. */
	RTK_BT_LE_GAP_EVT_CS_TEST_END_IND,               /*!< Indicate CS test end, with no msg data. */
	RTK_BT_LE_GAP_EVT_MAX,                           /*!< Reserved. */
} rtk_bt_le_gap_evt_t;

/**
 * @typedef   rtk_bt_gatts_act_t
 * @brief     Bluetooth GATT Server action.
 */
typedef enum {
	RTK_BT_GATTS_ACT_REGISTER_SERVICE = 1,        /*!< Register a service. */
	RTK_BT_GATTS_ACT_UNREGISTER_SERVICE,          /*!< Unregister a service. */
	RTK_BT_GATTS_ACT_NOTIFY,                      /*!< Send a notification to the client. */
	RTK_BT_GATTS_ACT_INDICATE,                    /*!< Send an indication to the client. */
	RTK_BT_GATTS_ACT_READ_RSP,                    /*!< Send a read response to the client. */
	RTK_BT_GATTS_ACT_WRITE_RSP,                   /*!< Send a write response to the client. */
	RTK_BT_GATTS_ACT_SERVICE_CHANGED_INDICATE,    /*!< Send a Service Changed indication to the client. */
	RTK_BT_GATTS_ACT_GET_ATTR_HANDLE,             /*!< Get the attribute handle by service and attribute index. */
	RTK_BT_GATTS_ACT_MAX,                         /*!< Reserved. */
} rtk_bt_gatts_act_t;

/**
 * @typedef   rtk_bt_gatts_evt_t
 * @brief     Bluetooth GATT Server event indication.
 */
typedef enum {
	RTK_BT_GATTS_EVT_REGISTER_SERVICE = 1,         /*!< Indicate the service registration completed, with msg @ref rtk_bt_gatts_reg_ind_t. */
	RTK_BT_GATTS_EVT_MTU_EXCHANGE,                 /*!< Indicate the MTU exchanged, with msg @ref rtk_bt_gatt_mtu_exchange_ind_t. */
	RTK_BT_GATTS_EVT_READ_IND,                     /*!< Indicate a read request from the remote client, with msg @ref rtk_bt_gatts_read_ind_t. */
	RTK_BT_GATTS_EVT_WRITE_IND,                    /*!< Indicate a write request from the remote client, with msg @ref rtk_bt_gatts_write_ind_t. */
	RTK_BT_GATTS_EVT_CCCD_IND,                     /*!< Indicate the remote client wrote a CCCD, with msg @ref rtk_bt_gatts_cccd_ind_t. */
	RTK_BT_GATTS_EVT_INDICATE_COMPLETE_IND,        /*!< Indicate the indication to the remote client completed, with msg @ref rtk_bt_gatts_ntf_and_ind_ind_t. */
	RTK_BT_GATTS_EVT_NOTIFY_COMPLETE_IND,          /*!< Indicate the notification to the remote client completed, with msg
                                                    *   @ref rtk_bt_gatts_ntf_and_ind_ind_t. */
	RTK_BT_GATTS_EVT_CLIENT_SUPPORTED_FEATURES,    /*!< Indicate the remote client wrote the Client Supported Features characteristic, with msg
                                                    *   @ref rtk_bt_gatts_client_supported_features_ind_t. */
	RTK_BT_GATTS_EVT_SERVICE_CHANGED_CCCD_IND,     /*!< Indicate the remote client wrote the CCCD of the Service Changed characteristic in the built-in GATT
                                                    *   service, with msg @ref rtk_bt_gatts_service_changed_cccd_ind_t. */
	RTK_BT_GATTS_EVT_MAX,                          /*!< Reserved. */
} rtk_bt_gatts_evt_t;

/**
 * @typedef   rtk_bt_gattc_act_t
 * @brief     Bluetooth GATT Client action.
 */
typedef enum {
	RTK_BT_GATTC_ACT_REGISTER_PROFILE = 1,       /*!< Register a client profile. */
	RTK_BT_GATTC_ACT_EXCHANGE_MTU,               /*!< Request an ATT MTU exchange. */
	RTK_BT_GATTC_ACT_DISCOVER,                   /*!< Discover attributes of the remote server. */
	RTK_BT_GATTC_ACT_READ,                       /*!< Read characteristic value of the remote server. */
	RTK_BT_GATTC_ACT_WRITE,                      /*!< Write characteristic value of the remote server. */
	RTK_BT_GATTC_ACT_CCCD_ENABLE,                /*!< Enable notification or indication of remote server characteristics. */
	RTK_BT_GATTC_ACT_CCCD_DISABLE,               /*!< Disable both notification and indication of remote server characteristics. */
	RTK_BT_GATTC_ACT_FIND,                       /*!< Find attributes of the remote server by type. */
	RTK_BT_GATTC_ACT_MAX,                        /*!< Reserved. */
} rtk_bt_gattc_act_t;

/**
 * @typedef   rtk_bt_gattc_evt_t
 * @brief     Bluetooth GATT Client event indication.
 */
typedef enum {
	RTK_BT_GATTC_EVT_DISCOVER_RESULT_IND = 1,    /*!< Indicate the discovery result of the remote server, with msg @ref rtk_bt_gattc_discover_ind_t. */
	RTK_BT_GATTC_EVT_READ_RESULT_IND,            /*!< Indicate the read result of the remote server, with msg @ref rtk_bt_gattc_read_ind_t. */
	RTK_BT_GATTC_EVT_WRITE_RESULT_IND,           /*!< Indicate the write result of the remote server, with msg @ref rtk_bt_gattc_write_ind_t. */
	RTK_BT_GATTC_EVT_NOTIFY_IND,                 /*!< Indicate a notification received from the remote server, with msg @ref rtk_bt_gattc_cccd_value_ind_t. */
	RTK_BT_GATTC_EVT_INDICATE_IND,               /*!< Indicate an indication received from the remote server, with msg @ref rtk_bt_gattc_cccd_value_ind_t. */
	RTK_BT_GATTC_EVT_CCCD_ENABLE_IND,            /*!< Indicate enabling the CCCD of the remote server completed, with msg @ref rtk_bt_gattc_cccd_update_ind_t. */
	RTK_BT_GATTC_EVT_CCCD_DISABLE_IND,           /*!< Indicate disabling the CCCD of the remote server completed, with msg @ref rtk_bt_gattc_cccd_update_ind_t. */
	RTK_BT_GATTC_EVT_MTU_EXCHANGE,               /*!< Indicate the MTU exchanged, with msg @ref rtk_bt_gatt_mtu_exchange_ind_t. */
	RTK_BT_GATTC_EVT_DISCOVER_ALL_STATE_IND,     /*!< Indicate the discovery all attributes state of the remote server, with msg
                                                  *   rtk_bt_gattc_discover_all_state_ind_t. */
	RTK_BT_GATTC_EVT_GATT_SERVICE_INFO_IND,      /*!< Indicate the GATT service information of the remote server, with msg rtk_bt_gattc_gatt_service_info_ind_t. */
	RTK_BT_GATTC_EVT_MAX,                        /*!< Reserved. */
} rtk_bt_gattc_evt_t;

/**
 * @typedef   rtk_bt_le_cs_act_t
 * @brief     Bluetooth LE Channel Sounding management action.
 */
typedef enum {
	RTK_BT_LE_CS_ACT_REG_SUBEVENT_CB = 1,       /*!< Register the subevent result callback. */
	RTK_BT_LE_CS_ACT_READ_LOCAL_CAPS,           /*!< Read the local capabilities (v1 command). */
	RTK_BT_LE_CS_ACT_READ_LOCAL_CAPS_V2,        /*!< Read the local capabilities (v2 command). */
	RTK_BT_LE_CS_ACT_READ_REMOTE_CAPS,          /*!< Read the remote capabilities (triggers LLCP). */
	RTK_BT_LE_CS_ACT_WRITE_CACHED_REMOTE_CAPS,  /*!< Write the cached remote capabilities (v1 command). */
	RTK_BT_LE_CS_ACT_WRITE_CACHED_REMOTE_CAPS_V2, /*!< Write the cached remote capabilities (v2 command). */
	RTK_BT_LE_CS_ACT_SECURITY_ENABLE,           /*!< Enable CS security (triggers LLCP). */
	RTK_BT_LE_CS_ACT_SET_DEFAULT_SETTINGS,      /*!< Set the default settings. */
	RTK_BT_LE_CS_ACT_CREATE_CONFIG,             /*!< Create a CS configuration (triggers LLCP). */
	RTK_BT_LE_CS_ACT_REMOVE_CONFIG,             /*!< Remove a CS configuration. */
	RTK_BT_LE_CS_ACT_SET_CHANNEL_CLASSIFICATION,/*!< Set the channel classification. */
	RTK_BT_LE_CS_ACT_SET_PROCEDURE_PARAMETERS,  /*!< Set the procedure parameters. */
	RTK_BT_LE_CS_ACT_PROCEDURE_ENABLE,          /*!< Enable or disable the procedure. */
	RTK_BT_LE_CS_ACT_READ_REMOTE_FAE,           /*!< Read the remote FAE table (triggers LLCP). */
	RTK_BT_LE_CS_ACT_WRITE_CACHED_REMOTE_FAE,   /*!< Write the cached remote FAE table. */
	RTK_BT_LE_CS_ACT_REG_TEST_END_CB,           /*!< Register the CS Test end callback. */
	RTK_BT_LE_CS_ACT_START_TEST,                /*!< Start the CS Test. */
	RTK_BT_LE_CS_ACT_STOP_TEST,                 /*!< Stop the CS Test. */
	RTK_BT_LE_CS_ACT_MAX
} rtk_bt_le_cs_act_t;

/**
 * @typedef   rtk_bt_le_iso_act_t
 * @brief     Bluetooth LE ISO management action.
 */
typedef enum {
	RTK_BT_LE_ISO_ACT_CIG_START_SETTING = 1,                          /*!< Configure a CIG and its CIS(es) on the central side. */
	RTK_BT_LE_ISO_ACT_CIG_SETUP_PATH,                                 /*!< Set up the isochronous data path of a CIS. */
	RTK_BT_LE_ISO_ACT_CIG_REMOVE_PATH,                                /*!< Remove the data path(s) of a CIS. */
	RTK_BT_LE_ISO_ACT_ISO_DATA_SEND,                                  /*!< Send one ISO SDU over an established CIS or BIS data path. */
	RTK_BT_LE_ISO_ACT_CIG_GET_ISOCH_INFO,                             /*!< Get the isochronous channel information of a CIS. */
	RTK_BT_LE_ISO_ACT_CIG_READ_ISO_TX_SYNC,                           /*!< Read the timestamp, time offset and packet sequence number of the last sent SDU on a CIS. */
	RTK_BT_LE_ISO_ACT_CIG_READ_LINK_QUALITY,                          /*!< Read the link quality counters of a CIS. */
	RTK_BT_LE_ISO_ACT_CIG_INITIATOR_SET_CIS_ACL_LINK,                 /*!< Associate a CIS with an ACL connection on the central side. */
	RTK_BT_LE_ISO_ACT_CIG_INITIATOR_CREATE_CIS_BY_CIG_ID,             /*!< Request creation of the CIS(es) of the specified CIG on the central side. */
	RTK_BT_LE_ISO_ACT_CIG_INITIATOR_CREATE_CIS_BY_CIG_CONN_HANDLE,    /*!< Request creation of one or more CISes specified by their CIS connection handles. */
	RTK_BT_LE_ISO_ACT_CIG_DISCONNECT,                                 /*!< Terminate a CIS connection. */
	RTK_BT_LE_ISO_ACT_CIG_INITIATOR_REMOVE_CIG,                       /*!< Remove a CIG on the central side. */
	RTK_BT_LE_ISO_ACT_CIG_ACCEPTOR_ACCEPT_CIS,                        /*!< Accept a CIS request received by the peripheral. */
	RTK_BT_LE_ISO_ACT_CIG_ACCEPTOR_REJECT_CIS,                        /*!< Reject a CIS request received by the peripheral. */
	RTK_BT_LE_ISO_ACT_CIG_ACCEPTOR_CONFIG_CIS_REQ_ACTION,             /*!< Configure how the peripheral handles an incoming CIS request. */
	RTK_BT_LE_ISO_ACT_CIG_ACCEPTOR_REGISTER_CALLBACK,                 /*!< Register the CIG acceptor callback to the lower stack. */
	RTK_BT_LE_ISO_ACT_BIG_SETUP_PATH,                                 /*!< Set up the isochronous data path of a BIS. */
	RTK_BT_LE_ISO_ACT_BIG_REMOVE_PATH,                                /*!< Remove the data path(s) of a BIS. */
	RTK_BT_LE_ISO_ACT_BIG_BROADCASTER_CREATE,                         /*!< Create a BIG as broadcaster on the specified periodic advertising set. */
	RTK_BT_LE_ISO_ACT_BIG_BROADCASTER_TERMINATE,                      /*!< Terminate a BIG created as broadcaster. */
	RTK_BT_LE_ISO_ACT_BIG_BROADCASTER_READ_TX_SYNC,                   /*!< Read the timestamp, time offset and packet sequence number of the last sent SDU on a BIS. */
	RTK_BT_LE_ISO_ACT_BIG_RECEIVER_CREATE_SYNC,                       /*!< Synchronize to a BIG announced by a synchronized periodic advertising train. */
	RTK_BT_LE_ISO_ACT_BIG_RECEIVER_TERMINATE_SYNC,                    /*!< Terminate synchronization to a BIG. */
	RTK_BT_LE_ISO_ACT_BIG_RECEIVER_READ_LINK_QUALITY,                 /*!< Read the link quality counters of a BIS. */
	RTK_BT_LE_ISO_ACT_SYNC_INFO,                                      /*!< Notify the ISO module of a periodic advertising sync state change or an ACL disconnection. */
	RTK_BT_LE_ISO_ACT_GET_ISO_CONN_HANDLE,                            /*!< Get the active ISO connection handles of the specified ISO role. */
	RTK_BT_LE_ISO_ACT_MAX                                             /*!< Reserved. */
} rtk_bt_le_iso_act_t;

/**
 * @typedef   rtk_bt_le_iso_evt_code_t
 * @brief     Bluetooth LE ISO management event code definition.
 */
typedef enum {
	RTK_BT_LE_ISO_EVT_CIG_DISCONNECT_INFO = 1,               /*!< Indicate a CIS disconnection, with msg @ref rtk_bt_le_iso_cig_disconnect_info_t. */
	RTK_BT_LE_ISO_EVT_CIG_CIS_ESTABLISHED_INFO,              /*!< Indicate the CIS establishment result, with msg @ref rtk_bt_le_iso_cig_cis_established_info_t. */
	RTK_BT_LE_ISO_EVT_CIG_ACCEPTOR_REQUEST_CIS_IND,          /*!< Indicate a CIS establishment request received by the acceptor, with msg
                                                              *   @ref rtk_bt_le_iso_cig_acceptor_request_cis_ind_t. */
	RTK_BT_LE_ISO_EVT_CIG_SETUP_DATA_PATH,                   /*!< Indicate the CIS data path setup completed, with msg @ref rtk_bt_le_iso_cig_setup_data_path_info_t. */
	RTK_BT_LE_ISO_EVT_CIG_REMOVE_DATA_PATH,                  /*!< Indicate the CIS data path removal completed, with msg
                                                              *   @ref rtk_bt_le_iso_cig_remove_data_path_info_t. */
	RTK_BT_LE_ISO_EVT_CIG_START_SETTING_INFO,                /*!< Indicate the CIG start setting completed, carrying the CIS connection handles, with msg
                                                              *   @ref rtk_bt_le_iso_cig_start_setting_info_t. */
	RTK_BT_LE_ISO_EVT_BIG_BROADCASTER_CREATE_CMPL_INFO,      /*!< Indicate the BIG creation result of the broadcaster, with msg
                                                              *   @ref rtk_bt_le_iso_big_broadcaster_create_cmpl_info_t. */
	RTK_BT_LE_ISO_EVT_BIG_BROADCASTER_SYNC_STATE_IND,        /*!< Indicate the BIG synchronization state change of the broadcaster, with msg
                                                              *   @ref rtk_bt_le_iso_big_broadcaster_sync_state_ind_t. */
	RTK_BT_LE_ISO_EVT_BIG_RECEIVER_SYNC_ESTABLISHED_INFO,    /*!< Indicate the BIG synchronization establishment result of the receiver, with msg
                                                              *   @ref rtk_bt_le_iso_big_receiver_sync_established_info_t. */
	RTK_BT_LE_ISO_EVT_BIG_RECEIVER_SYNC_STATE_IND,           /*!< Indicate the BIG synchronization state change of the receiver, with msg
                                                              *   @ref rtk_bt_le_iso_big_receiver_sync_state_ind_t. */
	RTK_BT_LE_ISO_EVT_BIG_SETUP_DATA_PATH,                   /*!< Indicate the BIS data path setup completed, with msg @ref rtk_bt_le_iso_big_setup_data_path_info_t. */
	RTK_BT_LE_ISO_EVT_BIG_REMOVE_DATA_PATH,                  /*!< Indicate the BIS data path removal completed, with msg
                                                              *   @ref rtk_bt_le_iso_big_remove_data_path_info_t. */
	RTK_BT_LE_ISO_EVT_DATA_RECEIVE_IND,                      /*!< Indicate ISO data received, with msg @ref rtk_bt_le_iso_direct_iso_data_ind_t.
                                                              *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_ISO_EVT_MAX,                                   /*!< Reserved. */
} rtk_bt_le_iso_evt_code_t;

/**
 * @typedef   rtk_bt_le_audio_bap_act_t
 * @brief     Bluetooth LE Audio BAP action.
 */
typedef enum {
	RTK_BT_LE_AUDIO_ACT_ISO_DATA_SEND = 1,                         /*!< Send ISO data. */
	RTK_BT_LE_AUDIO_ACT_LINK_ALLOCATE,                             /*!< Allocate the LE Audio link resources for an established LE connection. */
	RTK_BT_LE_AUDIO_ACT_LINK_FREE,                                 /*!< Free the LE Audio link resources of a disconnected LE connection. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_SOURCE_CREATE,                   /*!< Create the broadcast source with the given codec, QoS and encryption settings. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_SOURCE_START,                    /*!< Start the broadcast source and begin streaming. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_SOURCE_STOP,                     /*!< Stop the broadcast source and end streaming. */
	RTK_BT_LE_AUDIO_ACT_EXT_SCAN_ACT,                              /*!< Start or stop the extended scan used to find broadcast sources. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_PA_SYNC_CREATE,                  /*!< Create PA sync with a broadcast source. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_PA_SYNC_TERMINATE,               /*!< Terminate PA sync with a broadcast source. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_BIG_SYNC_CREATE,                 /*!< Create BIG sync with a broadcast source identified by address. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_BIG_SYNC_CREATE_BY_HANDLE,       /*!< Create BIG sync with a broadcast source identified by sync handle. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_BIG_SYNC_TERMINATE,              /*!< Terminate BIG sync with a broadcast source identified by address. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_BIG_SYNC_TERMINATE_BY_HANDLE,    /*!< Terminate BIG sync with a broadcast source identified by sync handle. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_ASSISTANT_REMOTE_SCAN_ACT,       /*!< Start or stop the remote scan of the Scan Delegators in a group,
                                                                    *   on behalf of the broadcast assistant. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_ASSISTANT_RECEPTION_START,       /*!< Add a broadcast source to the Scan Delegators in a group, and transfer the
                                                                    *   synchronization information of the source to them. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_ASSISTANT_RECEPTION_STOP,        /*!< Modify the broadcast source in the Broadcast Receive State characteristic of the
                                                                    *   Scan Delegators in a group, so that they stop synchronizing to it. */
	RTK_BT_LE_AUDIO_ACT_BROADCAST_ASSISTANT_RECEPTION_REMOVE,      /*!< Remove the broadcast source from the Broadcast Receive State characteristic of the
                                                                    *   Scan Delegators in a group. */
	RTK_BT_LE_AUDIO_ACT_GROUP_ALLOCATE,                            /*!< Allocate a group. */
	RTK_BT_LE_AUDIO_ACT_GROUP_RELEASE,                             /*!< Release a group. */
	RTK_BT_LE_AUDIO_ACT_CLIENT_START,                              /*!< Start the unicast audio stream of a group as a unicast client. */
	RTK_BT_LE_AUDIO_ACT_CLIENT_STOP,                               /*!< Stop the unicast audio stream of a group as a unicast client. */
	RTK_BT_LE_AUDIO_ACT_CLIENT_RELEASE,                            /*!< Release the unicast audio session of a group as a unicast client. */
	RTK_BT_LE_AUDIO_ACT_BAP_PARAM_CONFIG,                          /*!< Configure BAP parameters, e.g. broadcast source parameters, broadcast code and unicast QoS. */
	RTK_BT_LE_AUDIO_ACT_BAP_MAX,                                   /*!< Reserved. */
} rtk_bt_le_audio_bap_act_t;

/**
 * @typedef   rtk_bt_le_audio_bap_evt_t
 * @brief     Bluetooth LE Audio BAP event indication.
 */
typedef enum {
	RTK_BT_LE_AUDIO_EVT_ISO_DATA_RECEIVE_IND = 1,                 /*!< Indicate ISO data received, with msg @ref rtk_bt_le_audio_direct_iso_data_ind_t.
                                                                   *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_AUDIO_EVT_BAP_DISCOVERY_DONE_IND,                   /*!< Indicate BAP service discovery done, with msg @ref rtk_bt_le_audio_bap_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_CIS_CONN_INFO,                       /*!< Indicate CIS connection information, with msg @ref rtk_bt_le_audio_ascs_cis_conn_info_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_SETUP_DATA_PATH_IND,                 /*!< Indicate the ASE data path setup completed on the unicast server, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_setup_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_REMOVE_DATA_PATH_IND,                /*!< Indicate the ASE data path removal completed on the unicast server, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_remove_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_ASE_STATE_IND,                       /*!< Indicate the ASE state changed, with msg @ref rtk_bt_le_audio_ascs_ase_state_ind_t.
                                                                   *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_AUDIO_EVT_ASCS_CP_CODEC_CFG_IND,                    /*!< Indicate the ASE codec configuration requested by the remote client, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_cp_codec_cfg_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_CP_QOS_CFG_IND,                      /*!< Indicate the ASE QoS configuration requested by the remote client, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_cp_qos_cfg_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_CP_ENABLE_IND,                       /*!< Indicate the ASE enable requested by the remote client, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_cp_enable_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_CP_DISABLE_IND,                      /*!< Indicate the ASE disable requested by the remote client, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_cp_disable_ind_t. */
	RTK_BT_LE_AUDIO_EVT_ASCS_GET_PREFER_QOS_IND,                  /*!< Indicate that the preferred ASE QoS is requested, with msg
                                                                   *   @ref rtk_bt_le_audio_ascs_get_prefer_qos_ind_t.
                                                                   *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_AUDIO_EVT_BASS_GET_PA_SYNC_PARAM_IND,               /*!< Indicate that the PA sync parameters are requested, with msg
                                                                   *   @ref rtk_bt_le_audio_bass_get_pa_sync_param_ind_t.
                                                                   *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_AUDIO_EVT_BASS_GET_BIG_SYNC_PARAM_IND,              /*!< Indicate that the BIG sync parameters are requested, with msg
                                                                   *   @ref rtk_bt_le_audio_bass_get_big_sync_param_ind_t.
                                                                   *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_AUDIO_EVT_PA_SYNC_STATE_IND,                        /*!< Indicate the PA sync state changed, with msg @ref rtk_bt_le_audio_pa_sync_state_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BIG_SYNC_STATE_IND,                       /*!< Indicate the BIG sync state changed, with msg @ref rtk_bt_le_audio_big_sync_state_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BIG_INFO_ADV_REPORT,                      /*!< Indicate a BIG Info advertising report received, with msg
                                                                   *   @ref rtk_bt_le_audio_big_info_adv_report_t. */
	RTK_BT_LE_AUDIO_EVT_BIG_SETUP_DATA_PATH,                      /*!< Indicate the BIS data path setup completed, with msg
                                                                   *   @ref rtk_bt_le_audio_big_setup_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BIG_REMOVE_DATA_PATH,                     /*!< Indicate the BIS data path removal completed, with msg
                                                                   *   @ref rtk_bt_le_audio_big_remove_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BROADCAST_SOURCE_STATE_IND,               /*!< Indicate the broadcast source state changed, with msg
                                                                   *   @ref rtk_bt_le_audio_broadcast_source_state_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BROADCAST_SOURCE_SETUP_DATA_PATH_IND,     /*!< Indicate the broadcast source BIS data path setup completed, with msg
                                                                   *   @ref rtk_bt_le_audio_bap_big_setup_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BROADCAST_SOURCE_REMOVE_DATA_PATH_IND,    /*!< Indicate the broadcast source BIS data path removal completed, with msg
                                                                   *   @ref rtk_bt_le_audio_bap_big_remove_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_GROUP_DEV_MSG_IND,                        /*!< Indicate a group device message, with msg @ref rtk_bt_le_audio_group_dev_msg_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BAP_SETUP_DATA_PATH_IND,                  /*!< Indicate the unicast ASE data path setup completed, with msg
                                                                   *   @ref rtk_bt_le_audio_bap_setup_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BAP_REMOVE_DATA_PATH_IND,                 /*!< Indicate the unicast ASE data path removal completed, with msg
                                                                   *   @ref rtk_bt_le_audio_bap_remove_data_path_ind_t. */
	RTK_BT_LE_AUDIO_EVT_BAP_MAX,                                  /*!< Reserved. */
} rtk_bt_le_audio_bap_evt_t;

/**
 * @typedef   rtk_bt_le_audio_cap_act_t
 * @brief     Bluetooth LE Audio CAP action.
 */
typedef enum {
	RTK_BT_LE_AUDIO_ACT_CSIS_GEN_RSI = 1,                      /*!< Generate a Resolvable Set Identifier (RSI) from a Set Identity Resolving Key (SIRK). */
	RTK_BT_LE_AUDIO_ACT_CSIS_UPDATE_SIRK,                      /*!< Update the SIRK of the local CSIS. */
	RTK_BT_LE_AUDIO_ACT_CSIS_UPDATE_SIZE,                      /*!< Update the coordinated set size of the local CSIS. */
	RTK_BT_LE_AUDIO_ACT_CSIS_SET_COORDINATOR_CHECK_ADV_RSI,    /*!< Check whether an advertising report carries an RSI matching a known coordinated set. */
	RTK_BT_LE_AUDIO_ACT_CSIS_SET_COORDINATOR_CFG_DISCOVER,     /*!< Start or stop discovering the remaining members of a coordinated set. */
	RTK_BT_LE_AUDIO_ACT_CSIS_SET_COORDINATOR_ADD_GROUP,        /*!< Create a coordinated set group and add the first set member to it. */
	RTK_BT_LE_AUDIO_ACT_CSIS_SET_COORDINATOR_ADD_DEVICE,       /*!< Add a set member to an existing coordinated set group. */
	RTK_BT_LE_AUDIO_ACT_CSIS_SET_COORDINATOR_WRITE_LOCK,       /*!< Lock or unlock the members of a coordinated set group. */
	RTK_BT_LE_AUDIO_ACT_MCP_SERVER_SEND_DATA,                  /*!< Send a media control service characteristic value from the local MCP server to the connected
                                                                *   client. */
	RTK_BT_LE_AUDIO_ACT_MCP_SERVER_READ_CFM,                   /*!< Confirm a read request received by the local MCP server by supplying the value to return. */
	RTK_BT_LE_AUDIO_ACT_MCP_CLIENT_WRITE_MEDIA_CP,             /*!< Write the Media Control Point of a remote media control service instance. */
	RTK_BT_LE_AUDIO_ACT_MCP_CLIENT_READ_CHAR_VALUE,            /*!< Read a characteristic value of a remote media control service instance. */
	RTK_BT_LE_AUDIO_ACT_MCP_CLIENT_CFG_CCCD,                   /*!< Enable or disable notifications of remote media control service characteristics. */
	RTK_BT_LE_AUDIO_ACT_VCS_SET_PARAM,                         /*!< Set the parameters of the local VCS. */
	RTK_BT_LE_AUDIO_ACT_VCS_GET_PARAM,                         /*!< Get the parameters of the local VCS. */
	RTK_BT_LE_AUDIO_ACT_VCS_WRITE_CP,                          /*!< Write the Volume Control Point of a remote VCS. */
	RTK_BT_LE_AUDIO_ACT_VCS_GET_VOLUME_STATE,                  /*!< Get the volume state of a remote VCS. */
	RTK_BT_LE_AUDIO_ACT_VCS_GET_VOLUME_FLAGS,                  /*!< Get the volume flags of a remote VCS. */
	RTK_BT_LE_AUDIO_ACT_VCS_CHANGE_MUTE,                       /*!< Change the mute state of the VCS on every member of a group. */
	RTK_BT_LE_AUDIO_ACT_VCS_CHANGE_VOLUME,                     /*!< Change the volume setting of the VCS on every member of a group. */
	RTK_BT_LE_AUDIO_ACT_MICS_CHANGE_MUTE,                      /*!< Change the microphone mute state of the MICS on every member of a group. */
	RTK_BT_LE_AUDIO_ACT_MICS_SET_MUTE_VALUE,                   /*!< Write the mute value of a remote MICS. */
	RTK_BT_LE_AUDIO_ACT_MICS_GET_MUTE_VALUE,                   /*!< Get the mute value of a remote MICS. */
	RTK_BT_LE_AUDIO_ACT_MICS_SET_PARAM,                        /*!< Set the parameters of the local MICS. */
	RTK_BT_LE_AUDIO_ACT_MICS_GET_PARAM,                        /*!< Get the parameters of the local MICS. */
	RTK_BT_LE_AUDIO_ACT_VOCS_SET_PARAM,                        /*!< Set the parameters of a local VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_VOCS_GET_PARAM,                        /*!< Get the parameters of a local VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_VOCS_CFG_CCCD,                         /*!< Enable or disable notifications of remote VOCS characteristics. */
	RTK_BT_LE_AUDIO_ACT_VOCS_READ_CHAR_VALUE,                  /*!< Read a characteristic value of a remote VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_VOCS_WRITE_CP,                         /*!< Write the Volume Offset Control Point of a remote VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_VOCS_WRITE_CP_BY_GROUP,                /*!< Write the Volume Offset Control Point of a VOCS instance on every member of a group. */
	RTK_BT_LE_AUDIO_ACT_VOCS_WRITE_AUDIO_LOCATION,             /*!< Write the audio location of a remote VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_VOCS_WRITE_OUTPUT_DES,                 /*!< Write the audio output description of a VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_VOCS_GET_SRV_DATA,                     /*!< Get the service data of a VOCS instance. */
	RTK_BT_LE_AUDIO_ACT_AICS_SET_PARAM,                        /*!< Set a parameter of a local AICS instance. */
	RTK_BT_LE_AUDIO_ACT_AICS_GET_PARAM,                        /*!< Get a parameter of a local AICS instance. */
	RTK_BT_LE_AUDIO_ACT_AICS_CFG_CCCD,                         /*!< Enable or disable notifications of remote AICS characteristics. */
	RTK_BT_LE_AUDIO_ACT_AICS_READ_CHAR_VALUE,                  /*!< Read a characteristic value of a remote AICS instance. */
	RTK_BT_LE_AUDIO_ACT_AICS_WRITE_CP,                         /*!< Write the Audio Input Control Point of a remote AICS instance. */
	RTK_BT_LE_AUDIO_ACT_AICS_WRITE_CP_BY_GROUP,                /*!< Write the Audio Input Control Point of an AICS instance on every member of a group. */
	RTK_BT_LE_AUDIO_ACT_AICS_WRITE_INPUT_DES,                  /*!< Write the audio input description of an AICS instance. */
	RTK_BT_LE_AUDIO_ACT_AICS_GET_SRV_DATA,                     /*!< Get the service data of an AICS instance. */
	RTK_BT_LE_AUDIO_ACT_CAP_PARAM_CONFIG,                      /*!< Configure the CAP parameters. */
	RTK_BT_LE_AUDIO_CAP_ACT_MAX,                               /*!< Reserved. */
} rtk_bt_le_audio_cap_act_t;

/**
 * @typedef   rtk_bt_le_audio_cap_evt_t
 * @brief     Bluetooth LE Audio CAP event indication.
 */
typedef enum {
	RTK_BT_LE_AUDIO_EVT_CAP_DISCOVERY_DONE_IND = 1,        /*!< Indicate CAP discovery completed, with msg @ref rtk_bt_le_audio_cap_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_CSIS_CLIENT_DISCOVERY_DONE_IND,    /*!< Indicate CSIS client discovery completed, with msg
                                                            *   @ref rtk_bt_le_audio_csis_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_CSIS_CLIENT_READ_RESULT_IND,       /*!< Indicate the CSIS client read result, with msg @ref rtk_bt_le_audio_csis_client_read_result_ind_t. */
	RTK_BT_LE_AUDIO_EVT_CSIS_CLIENT_SEARCH_DONE_IND,       /*!< Indicate the CSIS set member search finished or timed out, with msg
                                                            *   @ref rtk_bt_le_audio_csis_client_search_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_CSIS_CLIENT_SET_MEM_FOUND_IND,     /*!< Indicate a CSIS set member was found, with msg @ref rtk_bt_le_audio_csis_client_set_mem_found_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MCP_SERVER_WRITE_MEDIA_CP_IND,     /*!< Indicate a remote client wrote the Media Control Point of the local MCP server, with msg
                                                            *   @ref rtk_bt_le_audio_mcp_server_write_media_cp_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MCP_SERVER_READ_IND,               /*!< Indicate a read request received from a remote client by the local MCP server, with msg
                                                            *   @ref rtk_bt_le_audio_mcp_server_read_ind_t.
                                                            *   Direct calling, BT API shall not be called in this event. */
	RTK_BT_LE_AUDIO_EVT_MCP_CLIENT_DISCOVERY_DONE_IND,     /*!< Indicate MCP client media control service discovery completed, with msg
                                                            *   @ref rtk_bt_le_audio_mcp_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MCP_CLIENT_READ_RESULT_IND,        /*!< Indicate the MCP client read result, with msg @ref rtk_bt_le_audio_mcp_client_read_result_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MCP_CLIENT_NOTIFY_IND,             /*!< Indicate an MCP client notification, with msg @ref rtk_bt_le_audio_mcp_client_notify_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MCP_CLIENT_MEDIA_CP_NOTIFY_IND,    /*!< Indicate an MCP client Media Control Point notification, with msg
                                                            *   @ref rtk_bt_le_audio_mcs_media_cp_notify_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VCS_VOLUME_CP_IND,                 /*!< Indicate a remote client wrote the Volume Control Point of the local VCS, with msg
                                                            *   @ref rtk_bt_le_audio_vcs_volume_cp_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VCS_CLIENT_DISCOVERY_DONE_IND,     /*!< Indicate VCS client discovery completed, with msg @ref rtk_bt_le_audio_vcs_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VCS_CLIENT_VOLUME_STATE_IND,       /*!< Indicate the VCS client volume state, with msg @ref rtk_bt_le_audio_vcs_client_volume_state_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VCS_CLIENT_VOLUME_FLAG_IND,        /*!< Indicate the VCS client volume flags, with msg @ref rtk_bt_le_audio_vcs_client_volume_flag_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MICS_WRITE_MUTE_IND,               /*!< Indicate a remote client wrote the mute state of the local MICS, with msg
                                                            *   @ref rtk_bt_le_audio_mics_write_mute_ind_t. */ //0x30
	RTK_BT_LE_AUDIO_EVT_MICS_CLIENT_DISCOVERY_DONE_IND,    /*!< Indicate MICS client discovery completed, with msg
                                                            *   @ref rtk_bt_le_audio_mics_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_MICS_CLIENT_NOTIFY_IND,            /*!< Indicate a MICS client notification, with msg @ref rtk_bt_le_audio_mics_client_notify_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_WRITE_OFFSET_STATE_IND,       /*!< Indicate a remote client wrote the volume offset state of the local VOCS, with msg
                                                            *   @ref rtk_bt_le_audio_vocs_write_offset_state_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_WRITE_AUDIO_LOCATION_IND,     /*!< Indicate a remote client wrote the audio location of the local VOCS, with msg
                                                            *   @ref rtk_bt_le_audio_vocs_write_audio_location_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_WRITE_OUTPUT_DES_IND,         /*!< Indicate a remote client wrote the audio output description of the local VOCS, with msg
                                                            *   @ref rtk_bt_le_audio_vocs_write_output_des_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_CLIENT_DISCOVERY_DONE_IND,    /*!< Indicate VOCS client discovery completed, with msg
                                                            *   @ref rtk_bt_le_audio_vocs_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_CLIENT_READ_RESULT_IND,       /*!< Indicate the VOCS client read result, with msg @ref rtk_bt_le_audio_vocs_client_read_result_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_CLIENT_NOTIFY_IND,            /*!< Indicate a VOCS client notification, with msg @ref rtk_bt_le_audio_vocs_client_notify_ind_t. */
	RTK_BT_LE_AUDIO_EVT_VOCS_CLIENT_CP_RESULT_IND,         /*!< Indicate the VOCS client control point write result, with msg
                                                            *   @ref rtk_bt_le_audio_vocs_client_cp_result_ind_t. */
	RTK_BT_LE_AUDIO_EVT_AICS_CP_IND,                       /*!< Indicate a remote client wrote the Audio Input Control Point of the local AICS, with msg
                                                            *   @ref rtk_bt_le_audio_aics_cp_ind_t. */
	RTK_BT_LE_AUDIO_EVT_AICS_WRITE_INPUT_DES_IND,          /*!< Indicate a remote client wrote the audio input description of the local AICS, with msg
                                                            *   @ref rtk_bt_le_audio_aics_write_input_des_ind_t. */
	RTK_BT_LE_AUDIO_EVT_AICS_CLIENT_DISCOVERY_DONE_IND,    /*!< Indicate AICS client discovery completed, with msg
                                                            *   @ref rtk_bt_le_audio_aics_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_AICS_CLIENT_READ_RESULT_IND,       /*!< Indicate the AICS client read result, with msg @ref rtk_bt_le_audio_aics_client_read_result_ind_t. */
	RTK_BT_LE_AUDIO_EVT_AICS_CLIENT_NOTIFY_IND,            /*!< Indicate an AICS client notification, with msg @ref rtk_bt_le_audio_aics_client_notify_ind_t. */
	RTK_BT_LE_AUDIO_EVT_AICS_CLIENT_CP_RESULT_IND,         /*!< Indicate the AICS client control point write result, with msg
                                                            *   @ref rtk_bt_le_audio_aics_client_cp_result_ind_t. */
	RTK_BT_LE_AUDIO_CAP_EVT_MAX,                           /*!< Reserved. */
} rtk_bt_le_audio_cap_evt_t;

/**
 * @typedef   rtk_bt_le_audio_tmap_act_t
 * @brief     Bluetooth LE Audio TMAP action.
 */
typedef enum {
	RTK_BT_LE_AUDIO_ACT_TMAS_READ_ROLE = 1,    /*!< Read the TMAP role of the remote device from its TMAS. */
	RTK_BT_LE_AUDIO_TMAP_ACT_MAX,              /*!< Reserved. */
} rtk_bt_le_audio_tmap_act_t;

/**
 * @typedef   rtk_bt_le_audio_tmap_evt_t
 * @brief     Bluetooth LE Audio TMAP event indication.
 */
typedef enum {
	RTK_BT_LE_AUDIO_EVT_TMAS_CLIENT_DISCOVERY_DONE_IND = 1,    /*!< Indicate TMAS client discovery completed, with msg
                                                                *   @ref rtk_bt_le_audio_tmas_client_discovery_done_ind_t. */
	RTK_BT_LE_AUDIO_EVT_TMAS_CLIENT_READ_ROLE_RESULT,          /*!< Indicate the TMAP role read result of the remote device, with msg
                                                                *   @ref rtk_bt_le_audio_tmas_read_role_result_t. */
	RTK_BT_LE_AUDIO_TMAP_EVT_MAX,                              /*!< Reserved. */
} rtk_bt_le_audio_tmap_evt_t;

/**
 * @typedef   rtk_bt_le_audio_gmap_act_t
 * @brief     Bluetooth LE Audio GMAP action.
 */
typedef enum {
	RTK_BT_LE_AUDIO_GMAS_ACT_READ_ROLE = 1,    /*!< Read the GMAP role of the remote device from its GMAS. */
	RTK_BT_LE_AUDIO_GMAS_ACT_READ_FEATURES,    /*!< Read a GMAP features characteristic of the remote device from its GMAS. */
	RTK_BT_LE_AUDIO_GMAP_ACT_MAX,              /*!< Reserved. */
} rtk_bt_le_audio_gmap_act_t;

/**
 * @typedef   rtk_bt_le_audio_gmap_evt_t
 * @brief     Bluetooth LE Audio GMAP event indication.
 */
typedef enum {
	RTK_BT_LE_AUDIO_GMAS_EVT_READ_IND = 1,                   /*!< Indicate a read request received from a remote client by the local GMAS, with msg
                                                              *   @ref rtk_bt_le_audio_gmas_read_ind_t. */
	RTK_BT_LE_AUDIO_GMAS_EVT_CLIENT_DISCOVERY_DONE_IND,      /*!< Indicate GMAS client discovery completed, with msg @ref rtk_bt_le_audio_gmas_client_dis_t. */
	RTK_BT_LE_AUDIO_GMAS_EVT_CLIENT_READ_ROLE_RESULT,        /*!< Indicate the GMAP role read result of the remote device, with msg
                                                              *   @ref rtk_bt_le_audio_gmas_client_read_role_result_t. */
	RTK_BT_LE_AUDIO_GMAS_EVT_CLIENT_READ_FEATURES_RESULT,    /*!< Indicate the GMAP features read result of the remote device, with msg
                                                              *   @ref rtk_bt_le_audio_gmas_client_read_features_result_t. */
	RTK_BT_LE_AUDIO_GMAP_EVT_MAX,                            /*!< Reserved. */
} rtk_bt_le_audio_gmap_evt_t;
/************************************* BR/EDR group ************************************/

/**
 * @typedef   br_gap_uuid_type_t
 * @brief     Bluetooth BR/EDR GAP UUID type.
 */
typedef enum {
	BR_GAP_UUID16,    /*!< 16-bit UUID. */
	BR_GAP_UUID32,    /*!< 32-bit UUID. */
	BR_GAP_UUID128    /*!< 128-bit UUID. */
} br_gap_uuid_type_t;

/**
 * @union     br_gap_uuid_data_t
 * @brief     Bluetooth GAP uuid data.
 */
typedef union {
	uint16_t    uuid_16;        /*!< UUID data in 16 bits. */
	uint32_t    uuid_32;        /*!< UUID data in 32 bits. */
	uint8_t     uuid_128[16];   /*!< UUID data in 128 bits. */
} br_gap_uuid_data_t;

/**
 * @typedef   rtk_bt_br_group_t
 * @brief     Bluetooth BR action group.
 */
typedef enum {
	RTK_BT_BR_GP_GAP = RTK_BT_API_BR_BASE,    /*!< BR/EDR GAP group. */
	RTK_BT_BR_GP_AVRCP,                       /*!< BR/EDR AVRCP group. */
	RTK_BT_BR_GP_A2DP,                        /*!< BR/EDR A2DP group. */
	RTK_BT_BR_GP_SPP,                         /*!< BR/EDR SPP group. */
	RTK_BT_BR_GP_RFC,                         /*!< BR/EDR RFCOMM group. */
	RTK_BT_BR_GP_HFP,                         /*!< BR/EDR HFP group. */
	RTK_BT_BR_GP_SDP,                         /*!< BR/EDR SDP group. */
	RTK_BT_BR_GP_HID,                         /*!< BR/EDR HID group. */
	RTK_BT_BR_GP_PBAP,                        /*!< BR/EDR PBAP group. */
	RTK_BT_BR_GP_MAX,                         /*!< Reserved. */
} rtk_bt_br_group_t;

/**
 * @typedef   rtk_bt_br_gap_act_t
 * @brief     Bluetooth BR/EDR GAP action.
 */
typedef enum {
	RTK_BT_BR_GAP_ACT_SET_DEFAULT_PARAM = 1,    /*!< Reserved for future use. Currently set directly by @ref rtk_bt_br_gap_set_default_param. */
	RTK_BT_BR_GAP_ACT_GET_DEVICE_ADDR,          /*!< Get the local BR/EDR device address. */
	RTK_BT_BR_GAP_ACT_SET_DEVICE_NAME,          /*!< Set the local BR/EDR device name. */
	RTK_BT_BR_GAP_ACT_SET_PAGE_PARAM,           /*!< Reserved for future use. Currently set directly by @ref rtk_bt_br_gap_set_page_param. */
	RTK_BT_BR_GAP_ACT_CFG_PAGE_PARAM,           /*!< Configure the page scan parameters after BT is enabled. */
	RTK_BT_BR_GAP_ACT_SET_INQUIRY_PARAM,        /*!< Reserved for future use. Currently set directly by @ref rtk_bt_br_gap_set_inquiry_param. */
	RTK_BT_BR_GAP_ACT_CFG_INQUIRY_PARAM,        /*!< Configure the inquiry scan parameters after BT is enabled. */
	RTK_BT_BR_GAP_ACT_SET_SEC_PARAM,            /*!< Set the BR/EDR security parameters. */
	RTK_BT_BR_GAP_ACT_DISCONNECT,               /*!< Disconnect the BR/EDR ACL connection with a remote device. */
	RTK_BT_BR_GAP_ACT_START_INQUIRY,            /*!< Start a BR/EDR inquiry to discover nearby devices. */
	RTK_BT_BR_GAP_ACT_GET_REMOTE_NAME,          /*!< Get the device name of a remote device. */
	RTK_BT_BR_GAP_ACT_MAX_BOND_NUM_GET,         /*!< Get the maximum number of bonded devices. */
	RTK_BT_BR_GAP_ACT_BOND_NUM_GET,             /*!< Get the number of bonded devices. */
	RTK_BT_BR_GAP_ACT_BOND_ADDR_GET,            /*!< Get the address of a bonded device by its bond priority. */
	RTK_BT_BR_GAP_ACT_BOND_INDEX_GET,           /*!< Get the bond index of a bonded device from its address. */
	RTK_BT_BR_GAP_ACT_BOND_KEY_GET,             /*!< Get the link key of a bonded device. */
	RTK_BT_BR_GAP_ACT_BOND_KEY_SET,             /*!< Save a link key into the bond storage. */
	RTK_BT_BR_GAP_ACT_BOND_PRIORITY_SET,        /*!< Raise the bond priority of a bonded device to the highest. */
	RTK_BT_BR_GAP_ACT_BOND_DELETE,              /*!< Delete the bond information of a device. */
	RTK_BT_BR_GAP_ACT_SET_PINCODE,              /*!< Set the pin code used for legacy pairing. */
	RTK_BT_BR_GAP_ACT_SET_RADIO_MODE,           /*!< Set the BR/EDR radio mode. */
	RTK_BT_BR_GAP_ACT_SET_AUTO_SNIFF_MODE,      /*!< Configure whether a link enters sniff mode automatically. */
	RTK_BT_BR_GAP_ACT_SET_SNIFF_MODE,           /*!< Enter or exit sniff mode on a link. */
	RTK_BT_BR_GAP_ACT_SET_LINK_QOS,             /*!< Set the QoS of a link. */
	RTK_BT_BR_GAP_ACT_SET_COD,                  /*!< Reserved for future use. Currently set directly by @ref rtk_bt_br_gap_set_cod. */
	RTK_BT_BR_GAP_ACT_SET_SUPV_TIMEOUT,         /*!< Reserved for future use. Currently set directly by @ref rtk_bt_br_gap_set_supv_timeout. */
	RTK_BT_BR_GAP_ACT_BOND_CLEAR,               /*!< Delete the bond information of all devices. */
	RTK_BT_BR_GAP_ACT_READ_RSSI,                /*!< Read the RSSI of a link. */
	RTK_BT_BR_GAP_ACT_MAX,                      /*!< Reserved. */
} rtk_bt_br_gap_act_t;

/**
 * @typedef   rtk_bt_br_gap_evt_t
 * @brief     Bluetooth BR/EDR GAP event.
 */
typedef enum {
	RTK_BT_BR_GAP_INQUIRY_RESULT = 1,    /*!< Indicate an inquiry result, with msg @ref rtk_bt_br_inquiry_result_t. */
	RTK_BT_BR_GAP_INQUIRY_CMPL,          /*!< Indicate inquiry completed, with msg @ref rtk_bt_br_inquiry_cmpl_t. */
	RTK_BT_BR_GAP_REMOTE_NAME_RSP,       /*!< Indicate the remote device name response, with msg @ref rtk_bt_br_remote_name_rsp_t. */
	RTK_BT_BR_GAP_ACL_CONN_IND,          /*!< Indicate an incoming ACL connection request, with msg being the 6-octet address of the remote device. */
	RTK_BT_BR_GAP_ACL_CONN_SUCCESS,      /*!< Indicate ACL connection established, with msg being the 6-octet address of the remote device. */
	RTK_BT_BR_GAP_ACL_CONN_FAIL,         /*!< Indicate ACL connection failed, with msg @ref rtk_bt_br_acl_conn_fail_t. */
	RTK_BT_BR_GAP_ACL_SNIFF,             /*!< Indicate the ACL link entered sniff mode, with msg @ref rtk_bt_br_acl_sniff_t. */
	RTK_BT_BR_GAP_ACL_ACTIVE,            /*!< Indicate the ACL link returned to active mode, with msg being the 6-octet address of the remote device. */
	RTK_BT_BR_GAP_ACL_DISCONN,           /*!< Indicate ACL disconnection, with msg @ref rtk_bt_br_acl_disc_t. */
	RTK_BT_BR_GAP_LINK_KEY_REQ,          /*!< Indicate a link key request from the remote device, with msg @ref rtk_bt_br_link_key_req_t. */
	RTK_BT_BR_GAP_LINK_KEY_INFO,         /*!< Indicate a new link key generated by pairing, with msg @ref rtk_bt_br_bond_key_t. */
	RTK_BT_BR_GAP_LINK_ROLE_MASTER,      /*!< Indicate the local device became the central of the link, with msg being the 6-octet address of the remote device. */
	RTK_BT_BR_GAP_LINK_ROLE_SLAVE,       /*!< Indicate the local device became the peripheral of the link, with msg being the 6-octet address of the remote device. */
	RTK_BT_BR_GAP_LINK_RSSI_INFO,        /*!< Indicate the link RSSI read result, with msg @ref rtk_bt_br_link_read_rssi_rsp. */
	RTK_BT_BR_GAP_EVT_MAX,               /*!< Reserved. */
} rtk_bt_br_gap_evt_t;

/**
 * @typedef   rtk_bt_a2dp_act_t
 * @brief     Bluetooth A2DP action.
 */
typedef enum {
	RTK_BT_A2DP_ACT_CODEC_CFG = 1,    /*!< Reserved for future use. Currently set directly by @ref rtk_bt_a2dp_codec_cfg. */
	RTK_BT_A2DP_ACT_CONNECT,          /*!< Send an A2DP connection request to the remote device. */
	RTK_BT_A2DP_ACT_DISCONNECT,       /*!< Disconnect the A2DP connection with the remote device. */
	RTK_BT_A2DP_ACT_START,            /*!< Request to start the A2DP stream with the remote device. */
	RTK_BT_A2DP_ACT_SUSPEND,          /*!< Request to suspend the A2DP stream with the remote device. */
	RTK_BT_A2DP_ACT_SEND_DATA,        /*!< Send A2DP stream data to the remote device. */
	RTK_BT_A2DP_ACT_MAX,              /*!< Reserved. */
} rtk_bt_a2dp_act_t;

/**
 * @typedef   rtk_bt_a2dp_evt_t
 * @brief     Bluetooth A2DP event indication.
 */
typedef enum {
	RTK_BT_A2DP_EVT_CONN_IND = 1,        /*!< Indicate an incoming A2DP connection request, with msg @ref rtk_bt_a2dp_conn_ind_t. */
	RTK_BT_A2DP_EVT_CONN_CMPL,           /*!< Indicate A2DP connection completed, with msg @ref rtk_bt_a2dp_conn_ind_t. */
	RTK_BT_A2DP_EVT_DISCONN_CMPL,        /*!< Indicate A2DP disconnection completed, with msg @ref rtk_bt_a2dp_disconn_ind_t. */
	RTK_BT_A2DP_EVT_CONFIG_CMPL,         /*!< Indicate A2DP codec configuration completed, with msg @ref rtk_bt_a2dp_codec_t. */
	RTK_BT_A2DP_EVT_STREAM_OPEN,         /*!< Indicate A2DP stream opened, with msg @ref rtk_bt_a2dp_stream_open_t. */
	RTK_BT_A2DP_EVT_STREAM_START_IND,    /*!< Indicate an A2DP stream start request from the remote device, with msg @ref rtk_bt_a2dp_stream_start_t. */
	RTK_BT_A2DP_EVT_STREAM_START_RSP,    /*!< Indicate the A2DP stream start response, with msg being the 6-octet address of the remote device. */
	RTK_BT_A2DP_EVT_STREAM_STOP,         /*!< Indicate A2DP stream stopped, with msg @ref rtk_bt_a2dp_stream_stop_t. */
	RTK_BT_A2DP_EVT_STREAM_CLOSE,        /*!< Indicate A2DP stream closed, with msg @ref rtk_bt_a2dp_stream_close_t. */
	RTK_BT_A2DP_EVT_STREAM_DATA_IND,     /*!< Indicate A2DP stream data received, with msg @ref rtk_bt_a2dp_stream_data_ind_t. This is a direct calling event, BT APIs
                                          *   shall not be called in its callback. */
	RTK_BT_A2DP_EVT_STREAM_DATA_RSP,     /*!< Indicate the response of the A2DP stream data sent, with msg @ref rtk_bt_a2dp_stream_data_rsp_t. */
	RTK_BT_A2DP_EVT_SDP_ATTR_INFO,       /*!< Indicate the SDP attributes read from the remote A2DP sink, with msg @ref rtk_bt_a2dp_sdp_attr_info_t. */
	RTK_BT_A2DP_EVT_MAX,                 /*!< Reserved. */
} rtk_bt_a2dp_evt_t;

/**
 * @typedef   rtk_bt_avrcp_act_t
 * @brief     Bluetooth AVRCP action.
 */
typedef enum {
	RTK_BT_AVRCP_ACT_CONNECT = 1,                   /*!< Connect the AVRCP channel to a remote device. */
	RTK_BT_AVRCP_ACT_DISCONNECT,                    /*!< Disconnect the AVRCP channel from a remote device. */
	RTK_BT_AVRCP_ACT_PLAY_STATUS_CHANGE_REQ,        /*!< Send a play status change request to the remote CT device. */
	RTK_BT_AVRCP_ACT_PLAY_STATUS_CHANGE_REG_RSP,    /*!< Send the play status change response after the register notification command is received. */
	RTK_BT_AVRCP_ACT_PLAY,                          /*!< Send a play command to the remote device. */
	RTK_BT_AVRCP_ACT_PAUSE,                         /*!< Send a pause command to the remote device. */
	RTK_BT_AVRCP_ACT_STOP,                          /*!< Send a stop command to the remote device. */
	RTK_BT_AVRCP_ACT_FORWARD,                       /*!< Send a forward (next track) command to the remote device. */
	RTK_BT_AVRCP_ACT_BACKWARD,                      /*!< Send a backward (previous track) command to the remote device. */
	RTK_BT_AVRCP_ACT_REWIND_START,                  /*!< Send a rewind start command to the remote device. */
	RTK_BT_AVRCP_ACT_REWIND_STOP,                   /*!< Send a rewind stop command to the remote device. */
	RTK_BT_AVRCP_ACT_FAST_FORWARD_START,            /*!< Send a fast forward start command to the remote device. */
	RTK_BT_AVRCP_ACT_FAST_FORWARD_STOP,             /*!< Send a fast forward stop command to the remote device. */
	RTK_BT_AVRCP_ACT_ABSOLUTE_VOLUME_SET,           /*!< Set the absolute volume of the remote device. */
	RTK_BT_AVRCP_ACT_VOLUME_CHANGE_REQ,             /*!< Send a volume change request to the remote TG device. */
	RTK_BT_AVRCP_ACT_GET_ELEMENT_ATTR,              /*!< Get the media element attributes of the remote device. */
	RTK_BT_AVRCP_ACT_CONN_COVER_ART,                /*!< Connect the AVRCP cover art channel to a remote device. */
	RTK_BT_AVRCP_ACT_APP_SETTING_ATTRS_LIST,        /*!< Get the player application setting attributes supported by the remote device. */
	RTK_BT_AVRCP_ACT_APP_SETTING_VALUES_LIST,       /*!< Get the values supported by a player application setting attribute of the remote device. */
	RTK_BT_AVRCP_ACT_APP_SETTING_VALUE_GET,         /*!< Get the current values of player application setting attributes from the remote device. */
	RTK_BT_AVRCP_ACT_APP_SETTING_VALUE_SET,         /*!< Set the value of a player application setting attribute of the remote device. */
	RTK_BT_AVRCP_ACT_GET_PLAY_STATUS_REQ,           /*!< Get the playback status of the remote device. */
	RTK_BT_AVRCP_ACT_MAX,                           /*!< Reserved. */
} rtk_bt_avrcp_act_t;

/**
 * @typedef   rtk_bt_avrcp_evt_t
 * @brief     Bluetooth AVRCP event indication.
 */
typedef enum {
	RTK_BT_AVRCP_EVT_CONN_IND = 1,                    /*!< Indicate an incoming AVRCP connection request, with msg @ref rtk_bt_avrcp_conn_ind_t. */
	RTK_BT_AVRCP_EVT_ABSOLUTE_VOLUME_SET,             /*!< Indicate the remote device requested to set the absolute volume, with msg
                                                       *   @ref rtk_bt_avrcp_absolute_volume_set_t. */
	RTK_BT_AVRCP_EVT_VOLUME_CHANGED,                  /*!< Indicate the volume of the remote device changed, with msg @ref rtk_bt_avrcp_volume_t. */
	RTK_BT_AVRCP_EVT_VOLUME_UP,                       /*!< Indicate the remote device requested volume up. */
	RTK_BT_AVRCP_EVT_VOLUME_DOWN,                     /*!< Indicate the remote device requested volume down. */
	RTK_BT_AVRCP_EVT_REG_VOLUME_CHANGED,              /*!< Indicate the remote device registered the volume changed notification, with msg
                                                       *   @ref rtk_bt_avrcp_volume_change_req_t. */
	RTK_BT_AVRCP_EVT_ELEMENT_ATTR_INFO,               /*!< Indicate the media element attributes of the remote device, with msg @ref rtk_bt_avrcp_element_attr_info_t. */
	RTK_BT_AVRCP_EVT_APP_SETTING_ATTRS_LIST_RSP,      /*!< Indicate the supported player application setting attributes, with msg
                                                       *   @ref rtk_bt_avrcp_app_setting_attrs_list_t. */
	RTK_BT_AVRCP_EVT_APP_SETTING_VALUES_LIST_RSP,     /*!< Indicate the supported values of a player application setting attribute, with msg
                                                       *   @ref rtk_bt_avrcp_app_setting_values_list_t. */
	RTK_BT_AVRCP_EVT_APP_SETTING_GET_RSP,             /*!< Indicate the current player application setting values, with msg @ref rtk_bt_avrcp_app_setting_get_rsp_t. */
	RTK_BT_AVRCP_EVT_COVER_ART_DATA_IND,              /*!< Indicate cover art data received, with msg @ref rtk_bt_avrcp_cover_art_data_ind_t. */
	RTK_BT_AVRCP_EVT_CONN_CMPL,                       /*!< Indicate AVRCP connection completed, with msg @ref rtk_bt_avrcp_conn_cmpl_t. */
	RTK_BT_AVRCP_EVT_DISCONN_CMPL,                    /*!< Indicate AVRCP disconnection completed, with msg @ref rtk_bt_avrcp_disconn_cmpl_t. */
	RTK_BT_AVRCP_EVT_PLAY_STATUS_CHANGED_REG_REQ,     /*!< Indicate the remote device registered the play status changed notification, with msg
                                                       *   @ref rtk_bt_avrcp_sub_event_t. */
	RTK_BT_AVRCP_EVT_TRACK_CHANGED,                   /*!< Indicate the playing track changed, with msg @ref rtk_bt_avrcp_track_changed_t. */
	RTK_BT_AVRCP_EVT_PLAY_REQ_EVENT,                  /*!< Indicate a play request from the remote device, with msg @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_PAUSE_REQ_EVENT,                 /*!< Indicate a pause request from the remote device, with msg @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_STOP_REQ_EVENT,                  /*!< Indicate a stop request from the remote device, with msg @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_FORWARD_REQ_EVENT,               /*!< Indicate a forward request from the remote device, with msg @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_BACKWARD_REQ_EVENT,              /*!< Indicate a backward request from the remote device, with msg @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_FAST_FORWARD_START_REQ_EVENT,    /*!< Indicate a fast forward start request from the remote device, with msg
                                                       *   @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_FAST_FORWARD_STOP_REQ_EVENT,     /*!< Indicate a fast forward stop request from the remote device, with msg
                                                       *   @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_REWIND_START_REQ_EVENT,          /*!< Indicate a rewind start request from the remote device, with msg
                                                       *   @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_REWIND_STOP_REQ_EVENT,           /*!< Indicate a rewind stop request from the remote device, with msg
                                                       *   @ref rtk_bt_avrcp_digital_interface_command_t. */
	RTK_BT_AVRCP_EVT_GET_PLAY_STATUS_RSP_EVENT,       /*!< Indicate the playback status response of the remote device, with msg
                                                       *   @ref rtk_bt_avrcp_get_play_status_rsp_t. */
	RTK_BT_AVRCP_EVT_MAX,                             /*!< Reserved. */
} rtk_bt_avrcp_evt_t;

/**
 * @typedef   rtk_bt_spp_act_t
 * @brief     Bluetooth SPP action.
 */

typedef enum {
	RTK_BT_SPP_ACT_INIT_CFG = 1,      /*!< Reserved, not dispatched. The SPP initialization parameters are set directly by @ref rtk_bt_spp_init_cfg. */
	RTK_BT_SPP_ACT_SRV_CFG,           /*!< Reserved, not dispatched. The SPP service is registered directly by @ref rtk_bt_service_register_cfg. */
	RTK_BT_SPP_ACT_CONNECT,           /*!< Connect to the SPP service of a remote device, requested by @ref rtk_bt_spp_connect. */
	RTK_BT_SPP_ACT_DISCONNECT,        /*!< Disconnect the SPP connection on a server channel, requested by @ref rtk_bt_spp_disconnect. */
	RTK_BT_SPP_ACT_DISCONNECT_ALL,    /*!< Disconnect all SPP connections with a remote device, requested by @ref rtk_bt_spp_disconnect_all. */
	RTK_BT_SPP_ACT_SEND_DATA,         /*!< Send data on an SPP server channel, requested by @ref rtk_bt_spp_send_data. */
	RTK_BT_SPP_ACT_GIVE_CREDITS,      /*!< Give SPP link credits to a remote device, requested by @ref rtk_bt_spp_credits_give. */
	RTK_BT_SPP_ACT_MAX,               /*!< Reserved. */
} rtk_bt_spp_act_t;

/**
 * @typedef   rtk_bt_spp_evt_t
 * @brief     Bluetooth SPP event indication.
 */

typedef enum {
	RTK_BT_SPP_EVT_CONN_COMPL = 1,          /*!< Indicate the SPP connection establishment completed, with msg @ref rtk_bt_spp_conn_cmpl_t. */
	RTK_BT_SPP_EVT_CREDIT_RCVD,             /*!< Indicate SPP link credits received from the remote device, with msg @ref rtk_bt_spp_credit_rcvd_t. */
	RTK_BT_SPP_EVT_DATA_IND,                /*!< Indicate SPP data received from the remote device, with msg @ref rtk_bt_spp_data_ind_t. */
	RTK_BT_SPP_EVT_DATA_RSP,                /*!< Reserved, not generated by the current stack.
                                             *   Indicates the response of SPP data sent with the acknowledge flag, with msg @ref rtk_bt_spp_data_rsp_t. */
	RTK_BT_SPP_EVT_CONN_IND,                /*!< Indicate an incoming SPP connection, with msg @ref rtk_bt_spp_conn_ind_t. */
	RTK_BT_SPP_EVT_DISCONN_CMPL,            /*!< Indicate the SPP disconnection completed, with msg @ref rtk_bt_spp_disconn_ind_t. */
	RTK_BT_SPP_EVT_SDP_ATTR_INFO,           /*!< Indicate the SDP attribute information of the remote SPP service, with msg @ref rtk_bt_spp_attr_info_t. */
	RTK_BT_SPP_EVT_SDP_DISCOV_CMPL,         /*!< Indicate the SDP discovery of the remote SPP service completed, with msg @ref rtk_bt_spp_sdp_discov_cmpl_t. */
	RTK_BT_SPP_EVT_MAX,                     /*!< Reserved. */
} rtk_bt_spp_evt_t;

/**
 * @typedef   rtk_bt_rfc_act_t
 * @brief     Bluetooth RFCOMM action.
 */

typedef enum {
	RTK_BT_RFC_ACT_CONNECT = 1,     /*!< Connect to the RFCOMM service of a remote device, requested by @ref rtk_bt_rfc_connect. */
	RTK_BT_RFC_ACT_DISCONNECT,      /*!< Disconnect the RFCOMM connection with a remote device, requested by @ref rtk_bt_rfc_disconnect. */
	RTK_BT_RFC_ACT_SEND_DATA,       /*!< Send data on an RFCOMM server channel, requested by @ref rtk_bt_rfc_data_send. */
	RTK_BT_RFC_ACT_CREDITS_GIVE,    /*!< Give RFCOMM credits to a remote device, requested by @ref rtk_bt_rfc_credits_give. */
	RTK_BT_RFC_ACT_MAX,             /*!< Reserved. */
} rtk_bt_rfc_act_t;

/**
 * @typedef   rtk_bt_rfc_evt_t
 * @brief     Bluetooth RFCOMM event indication.
 */

typedef enum {
	RTK_BT_RFC_EVT_RFC_ATTR_INFO = 1,        /*!< Indicate the SDP attribute information of the remote RFCOMM service, with msg @ref rtk_bt_rfc_attr_info_t. */
	RTK_BT_RFC_EVT_CONN_IND,                 /*!< Indicate an incoming RFCOMM connection, with msg @ref rtk_bt_rfc_conn_ind_t. */
	RTK_BT_RFC_EVT_CONN_CMPL,                /*!< Indicate the RFCOMM connection establishment completed, with msg @ref rtk_bt_rfc_conn_cmpl_t. */
	RTK_BT_RFC_EVT_DISCONN_CMPL,             /*!< Indicate the RFCOMM disconnection completed, with msg @ref rtk_bt_rfc_disconn_cmpl_t. */
	RTK_BT_RFC_EVT_DATA_IND,                 /*!< Indicate RFCOMM data received from the remote device, with msg @ref rtk_bt_rfc_data_ind_t. */
	RTK_BT_RFC_EVT_CREDITS_INFO,             /*!< Indicate RFCOMM credits information, with msg @ref rtk_bt_rfc_credit_info_t. */
	RTK_BT_RFC_EVT_MAX,                      /*!< Reserved. */
} rtk_bt_rfc_evt_t;

/**
 * @typedef   rtk_bt_hid_act_t
 * @brief     Bluetooth HID action.
 */
typedef enum {
	RTK_BT_HID_ACT_DESCRIPTOR_ADD = 1,    /*!< Reserved for future use. Currently set directly by @ref rtk_hid_descriptor_add. */
	RTK_BT_HID_ACT_CONNECT,               /*!< Initiate a HID connection to the remote device. */
	RTK_BT_HID_ACT_DISCONNECT,            /*!< Disconnect the HID connection with the remote device. */
	RTK_BT_HID_ACT_GET_REPORT_RSP,        /*!< Send the response to a HID get report request from the remote device. */
	RTK_BT_HID_ACT_INPUT_DATA_SEND,       /*!< Send an input report to the remote device over the HID interrupt channel. */
	RTK_BT_HID_ACT_MAX,                   /*!< Reserved. */
} rtk_bt_hid_act_t;

/**
 * @typedef   rtk_bt_hid_evt_t
 * @brief     Bluetooth HID event indication.
 */
typedef enum {
	RTK_BT_HID_EVT_CONN_IND = 1,    /*!< Indicate an incoming HID connection request, with msg @ref rtk_bt_hid_conn_ind_t. */
	RTK_BT_HID_EVT_CONN_CMPL,       /*!< Indicate HID connection completed, with msg @ref rtk_bt_hid_conn_ind_t. */
	RTK_BT_HID_EVT_DISCONN_CMPL,    /*!< Indicate HID disconnection completed, with msg @ref rtk_bt_hid_disconn_ind_t. */
	RTK_BT_HID_EVT_MAX,             /*!< Reserved. */
} rtk_bt_hid_evt_t;

/**
 * @typedef   rtk_bt_sdp_act_t
 * @brief     Bluetooth SDP action.
 */
typedef enum {
	RTK_BT_SDP_ACT_RECORD_ADD = 1,    /*!< Reserved for future use. Currently set directly by @ref rtk_sdp_record_add. */
	RTK_BT_SDP_ACT_DISCOV_START,      /*!< Start SDP discovery on a remote device to read its Device ID attributes. */
	RTK_BT_SDP_ACT_MAX,               /*!< Reserved. */
} rtk_bt_sdp_act_t;

/**
 * @typedef   rtk_bt_sdp_evt_t
 * @brief     Bluetooth SDP event indication.
 */
typedef enum {
	RTK_BT_SDP_EVT_DID_ATTR_INFO = 1,    /*!< Indicate the Device ID attributes of the remote device, with msg @ref rtk_sdp_did_attr_info. */
	RTK_BT_SDP_EVT_DISCOV_CMPL,          /*!< Indicate SDP discovery completed, with msg @ref rtk_sdp_discov_cmpl. */
	RTK_BT_SDP_EVT_MAX,                  /*!< Reserved. */
} rtk_bt_sdp_evt_t;

/**
 * @typedef   rtk_bt_hfp_act_t
 * @brief     Bluetooth HFP action.
 */
typedef enum {
	RTK_BT_HFP_ACT_CONFIG_HF = 1,             /*!< Reserved for future use. Currently set directly by @ref rtk_bt_hfp_cfg. */
	RTK_BT_HFP_ACT_CONFIG_AG,                 /*!< Reserved for future use. Currently set directly by @ref rtk_bt_hfp_cfg. */
	RTK_BT_HFP_ACT_CONNECT,                   /*!< Connect HFP with a remote device. */
	RTK_BT_HFP_ACT_DISCONNECT,                /*!< Disconnect HFP from a remote device. */
	RTK_BT_HFP_ACT_SCO_CONNECT,               /*!< Establish the SCO audio link with a remote device. */
	RTK_BT_HFP_ACT_SCO_DISCONNECT,            /*!< Release the SCO audio link with a remote device. */
	RTK_BT_HFP_ACT_CALL_INCOMING,             /*!< Report an incoming call to the remote HF device. */
	RTK_BT_HFP_ACT_CALL_ANSWER,               /*!< Answer the incoming call on the HFP link. */
	RTK_BT_HFP_ACT_CALL_TERMINATE,            /*!< Terminate the current call on the HFP link. */
	RTK_BT_HFP_ACT_DIAL_WITH_NUMBER,          /*!< Dial a call with the given phone number. */
	RTK_BT_HFP_ACT_DIAL_LAST_NUMBER,          /*!< Redial the last dialed number. */
	RTK_BT_HFP_ACT_SEND_SCO_DATA,             /*!< Send SCO audio data to the remote device. */
	RTK_BT_HFP_ACT_REPORT_BATT_LEVEL,         /*!< Report the local battery level to the remote device. */
	RTK_BT_HFP_ACT_REPORT_SPEAKER_GAIN,       /*!< Report the local speaker gain to the remote device. */
	RTK_BT_HFP_ACT_REPORT_MICROPHONE_GAIN,    /*!< Report the local microphone gain to the remote device. */
	RTK_BT_HFP_ACT_VND_CMD_REQ,               /*!< Send a vendor-specific AT command to the remote device. */
	RTK_BT_HFP_ACT_MAX,                       /*!< Reserved. */
} rtk_bt_hfp_act_t;

/**
 * @typedef   rtk_bt_hfp_evt_t
 * @brief     Bluetooth HFP event indication.
 */
typedef enum {
	RTK_BT_HFP_EVT_SDP_ATTR_INFO = 1,             /*!< Indicate the SDP attributes read from the remote HF device on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_sdp_attr_info_t. */
	RTK_BT_HFP_EVT_SUPPORTED_FEATURES_IND,        /*!< Indicate the supported features of the remote HF device on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_ag_features_ind_t. */
	RTK_BT_HFP_EVT_CONN_IND,                      /*!< Indicate an incoming HFP connection request, with msg @ref rtk_bt_hfp_conn_ind_t. */
	RTK_BT_HFP_EVT_CONN_CMPL,                     /*!< Indicate HFP connection completed, with msg @ref rtk_bt_hfp_conn_ind_t. */
	RTK_BT_HFP_EVT_CALL_STATUS,                   /*!< Indicate the call status changed, with msg @ref rtk_bt_hfp_call_status_ind_t. */
	RTK_BT_HFP_EVT_CALLER_ID_IND,                 /*!< Indicate the caller number of an incoming call, with msg @ref rtk_bt_hfp_caller_id_ind_t. */
	RTK_BT_HFP_EVT_DISCONN_CMPL,                  /*!< Indicate HFP disconnection completed, with msg @ref rtk_bt_hfp_disconn_ind_t. */
	RTK_BT_HFP_EVT_HF_BATTERY_IND,                /*!< Indicate the battery level reported by the remote HF device, with msg @ref rtk_bt_hfp_hf_battery_ind_t. */
	RTK_BT_HFP_EVT_HF_SPEAKER_VOL_CHANGED_IND,    /*!< Indicate the speaker volume of the remote HF device changed, with msg
                                                   *   @ref rtk_bt_hfp_hf_speaker_volume_changed_ind_t. */
	RTK_BT_HFP_EVT_HF_MIC_VOL_CHANGED_IND,        /*!< Indicate the microphone volume of the remote HF device changed, with msg
                                                   *   @ref rtk_bt_hfp_hf_mic_volume_changed_ind_t. */
	RTK_BT_HFP_EVT_SCO_CONN_IND,                  /*!< Indicate an incoming SCO connection request, with msg @ref rtk_bt_hfp_conn_ind_t. */
	RTK_BT_HFP_EVT_SCO_CONN_CMPL,                 /*!< Indicate SCO connection completed, with msg @ref rtk_bt_hfp_codec_t. */
	RTK_BT_HFP_EVT_SCO_DATA_IND,                  /*!< Indicate SCO data received, with msg @ref rtk_bt_hfp_sco_data_ind_t. This is a direct calling event, BT APIs
                                                   *   shall not be called in its callback. */
	RTK_BT_HFP_EVT_SCO_DISCONNECTED_IND,          /*!< Indicate SCO disconnected, with msg @ref rtk_bt_hfp_disconn_ind_t. */
	RTK_BT_HFP_EVT_AG_CONN_IND,                   /*!< Indicate an incoming HFP connection request on the AG side, with msg @ref rtk_bt_hfp_conn_ind_t. */
	RTK_BT_HFP_EVT_AG_CONN_CMPL,                  /*!< Indicate HFP connection completed on the AG side, with msg @ref rtk_bt_hfp_conn_ind_t. */
	RTK_BT_HFP_EVT_AG_DISCONN_CMPL,               /*!< Indicate HFP disconnection completed on the AG side, with msg @ref rtk_bt_hfp_disconn_ind_t. */
	RTK_BT_HFP_EVT_AG_INDICATORS_STATUS_REQ,      /*!< Indicate the remote HF device requested the indicator status on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_ag_indicators_status_req_t. */
	RTK_BT_HFP_EVT_AG_CURR_CALLS_LIST_QUERY,      /*!< Indicate the remote HF device queried the current call list on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_ag_curr_calls_list_query_t. */
	RTK_BT_HFP_EVT_AG_DIAL_LAST_NUMBER,           /*!< Indicate the remote HF device requested to redial the last number on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_ag_dial_last_number_ind_t. */
	RTK_BT_HFP_EVT_AG_CALL_ANSWER_REQ,            /*!< Indicate the remote HF device requested to answer the call on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_ag_call_answer_req_ind_t. */
	RTK_BT_HFP_EVT_AG_CALL_TERMINATE_REQ,         /*!< Indicate the remote HF device requested to terminate the call on the AG side, with msg
                                                   *   @ref rtk_bt_hfp_ag_call_terminate_req_ind_t. */
	RTK_BT_HFP_EVT_AG_CALL_STATUS,                /*!< Indicate the call status changed on the AG side, with msg @ref rtk_bt_hfp_call_status_ind_t. */
	RTK_BT_HFP_EVT_UNKNOWN_EVENT_IND,             /*!< Indicate an unknown AT event received, with msg @ref rtk_bt_hfp_unknown_at_event_t. */
	RTK_BT_HFP_EVT_MAX,                           /*!< Reserved. */
} rtk_bt_hfp_evt_t;

/**
 * @def       RTK_BT_HFP_EVT_SCO_DISCONNCTED_IND
 * @brief     Deprecated alias of @ref RTK_BT_HFP_EVT_SCO_DISCONNECTED_IND.
 * @deprecated Use @ref RTK_BT_HFP_EVT_SCO_DISCONNECTED_IND instead.
 */
#define RTK_BT_HFP_EVT_SCO_DISCONNCTED_IND RTK_BT_HFP_EVT_SCO_DISCONNECTED_IND

/**
 * @typedef   rtk_bt_pbap_act_t
 * @brief     Bluetooth PBAP action.
 */
typedef enum {
	RTK_BT_PBAP_ACT_CONNECT = 1,                 /*!< Send a PBAP connection request to the remote device. */
	RTK_BT_PBAP_ACT_DISCONNECT,                  /*!< Disconnect the PBAP connection with the remote device. */
	RTK_BT_PBAP_ACT_SET_PHONE_BOOK,              /*!< Set the active phone book on the remote device. */
	RTK_BT_PBAP_ACT_PHONE_BOOK_PULL,             /*!< Pull the phone book from the remote device. */
	RTK_BT_PBAP_ACT_PHONE_BOOK_PULL_CONTINUE,    /*!< Pull more phone book data from the remote device. */
	RTK_BT_PBAP_ACT_PHONE_BOOK_PULL_ABORT,       /*!< Abort pulling the phone book. */
	RTK_BT_PBAP_ACT_PHONE_BOOK_SIZE_GET,         /*!< Get the phone book size of the remote device. */
	RTK_BT_PBAP_ACT_PULL_CALLER_ID_NAME,         /*!< Pull the vCard listing of the current phone book by phone number to get the caller name. */
	RTK_BT_PBAP_ACT_MAX,                         /*!< Reserved. */
} rtk_bt_pbap_act_t;

/**
 * @typedef   rtk_bt_pbap_evt_t
 * @brief     Bluetooth PBAP event indication.
 */
typedef enum {
	RTK_BT_PBAP_EVT_CONN_CMPL = 1,               /*!< Indicate PBAP connection completed, with msg @ref rtk_bt_pbap_conn_ind_t. */
	RTK_BT_PBAP_EVT_CONN_FAIL,                   /*!< Indicate PBAP connection failed, with msg @ref rtk_bt_pbap_conn_fail_ind_t. */
	RTK_BT_PBAP_EVT_DISCONN_CMPL,                /*!< Indicate PBAP disconnection completed, with msg @ref rtk_bt_pbap_disconn_cmpl_t. */
	RTK_BT_PBAP_EVT_SET_PHONE_BOOK_CMPL,         /*!< Indicate setting the active phone book completed, with msg @ref rtk_bt_pbap_set_pb_cmpl_t. */
	RTK_BT_PBAP_EVT_GET_PHONE_BOOK_CMPL,         /*!< Indicate phone book data received, with msg @ref rtk_bt_pbap_get_pb_cmpl_t. */
	RTK_BT_PBAP_EVT_CALLER_ID_NAME,              /*!< Indicate the caller name pulled by phone number, with msg @ref rtk_bt_pbap_caller_id_name_t. */
	RTK_BT_PBAP_EVT_GET_PHONE_BOOK_SIZE_CMPL,    /*!< Indicate getting the phone book size completed, with msg @ref rtk_bt_pbap_get_pb_size_cmpl. */
	RTK_BT_PBAP_EVT_MAX,                         /*!< Reserved. */
} rtk_bt_pbap_evt_t;

/********************************* BT GAP common group *********************************/

/**
 * @typedef   rtk_bt_group_t
 * @brief     Bluetooth common action group.
 */
typedef enum {
	RTK_BT_COMMON_GP_GAP = RTK_BT_API_COMMON_BASE,    /*!< Common GAP group. */
	RTK_BT_COMMON_GP_MAX,                             /*!< Reserved. */
} rtk_bt_group_t;

/**
 * @typedef   rtk_bt_gap_act_t
 * @brief     Bluetooth common GAP action.
 */
typedef enum {
	RTK_BT_GAP_ACT_ECFC_SET_PARAM = 1,        /*!< Set the L2CAP ECFC parameters. */
	RTK_BT_GAP_ACT_ECFC_SEC_REG_REQ,          /*!< Register or unregister the security entry of an L2CAP ECFC protocol. */
	RTK_BT_GAP_ACT_ECFC_REGISTER,             /*!< Register a callback function to handle L2CAP ECFC related messages for a specific PSM. */
	RTK_BT_GAP_ACT_ECFC_CONN_REQ,             /*!< Send a request to create L2CAP ECFC connections. */
	RTK_BT_GAP_ACT_ECFC_CONN_CFM,             /*!< Confirm an L2CAP ECFC connection request. */
	RTK_BT_GAP_ACT_ECFC_DISCONN_REQ,          /*!< Request an L2CAP ECFC disconnection. */
	RTK_BT_GAP_ACT_ECFC_SEND_DATA,            /*!< Send data over an L2CAP ECFC channel. */
	RTK_BT_GAP_ACT_ECFC_RECONF_REQ,           /*!< Request an L2CAP ECFC channel reconfiguration. */
	RTK_BT_GAP_ACT_VENDOR_CMD_REQ,            /*!< Send a vendor command to the controller. */
	RTK_BT_GAP_ACT_MAX,                       /*!< Reserved. */
} rtk_bt_gap_act_t;

/**
 * @typedef   rtk_bt_gap_evt_t
 * @brief     Bluetooth common GAP event indication.
 */
typedef enum {
	RTK_BT_GAP_EVT_ECFC_CONN_CMPL_IND = 1,    /*!< Indicate the L2CAP ECFC connection establishment result, with msg @ref rtk_bt_ecfc_conn_cmpl_ind_t. */
	RTK_BT_GAP_EVT_ECFC_DATA_IND,             /*!< Indicate the L2CAP ECFC data received, with msg @ref rtk_bt_ecfc_data_ind_t. */
	RTK_BT_GAP_EVT_ECFC_CONN_REQ_IND,         /*!< Indicate an L2CAP ECFC connection request, with msg @ref rtk_bt_ecfc_conn_req_ind_t. */
	RTK_BT_GAP_EVT_ECFC_DISCONN_IND,          /*!< Indicate an L2CAP ECFC disconnection, with msg @ref rtk_bt_ecfc_disconn_ind_t. */
	RTK_BT_GAP_EVT_ECFC_RECONF_REQ_IND,       /*!< Indicate an L2CAP ECFC reconfiguration request, with msg @ref rtk_bt_ecfc_reconf_req_ind_t.
                                               *   Direct calling event, BT APIs cannot be called in its callback. */
	RTK_BT_GAP_EVT_ECFC_RECONF_RSP_IND,       /*!< Indicate an L2CAP ECFC reconfiguration response, with msg @ref rtk_bt_ecfc_reconf_rsp_ind_t. */
	RTK_BT_GAP_EVT_FW_EXCEPTION_IND,          /*!< Indicate a BT firmware exception, with no msg. */
	RTK_BT_GAP_EVT_MAX,                       /*!< Reserved. */
} rtk_bt_gap_evt_t;

/**
 * @enum      rtk_bt_audio_err_common
 * @brief     Bluetooth audio API common error code.
 */
enum rtk_bt_audio_err_common {
	RTK_BT_AUDIO_OK                     =   0x00,   /*!< Success. */
	RTK_BT_AUDIO_FAIL                   =   0x01,   /*!< Common failure. */
	RTK_BT_AUDIO_GET_VALUE_FAIL         =   0xFF,   /*!< Failed to get the value. */
};

/**
 * @typedef   rtk_bt_audio_codec_t
 * @brief     Bluetooth audio codec type bit mask.
 */
typedef enum {
	RTK_BT_AUDIO_CODEC_SBC          =   BIT0,       /*!< SBC codec. */
	RTK_BT_AUDIO_CODEC_mSBC         =   BIT1,       /*!< mSBC codec. */
	RTK_BT_AUDIO_CODEC_AAC          =   BIT2,       /*!< AAC codec. */
	RTK_BT_AUDIO_CODEC_LC3          =   BIT3,       /*!< LC3 codec. */
	RTK_BT_AUDIO_CODEC_CVSD         =   BIT4,       /*!< CVSD codec. */
	RTK_BT_AUDIO_CODEC_MAX          =   BIT31,      /*!< Reserved. */
} rtk_bt_audio_codec_t;

/**
 * @typedef   rtk_bt_evt_cb_ret_t
 * @brief     Bluetooth event callback execution result.
 */
typedef enum {
	RTK_BT_EVT_CB_OK = 0,        /*!< The callback executed successfully. */
	RTK_BT_EVT_CB_ACCEPT = 1,    /*!< The callback accepted the request. */
	RTK_BT_EVT_CB_REJECT = 2,    /*!< The callback rejected the request. */
	RTK_BT_EVT_CB_FAIL = 3,      /*!< The callback failed to execute. */
} rtk_bt_evt_cb_ret_t;

/**
 * @typedef   rtk_bt_evt_cb_t
 * @brief     Bluetooth event callback function type definition.
 * @param[in] evt_code: Event code of the group the callback is registered to.
 * @param[in] data: Event data.
 * @param[in] data_len: Event data length.
 * @return
 *            - @ref rtk_bt_evt_cb_ret_t
 */
typedef rtk_bt_evt_cb_ret_t (*rtk_bt_evt_cb_t)(uint8_t evt_code, void *data, uint32_t data_len);

/**
 * @}
 */
/**
 * @}
 */

/************************* Data structures for API internal use ************************/

/**
 * @struct    rtk_bt_cmd_t
 * @brief     Bluetooth API command message.
 */
typedef struct {
	struct list_head list;    /*!< List node used to link the command in the pending command list. */
	uint8_t group;            /*!< Command group. */
	uint8_t act;              /*!< Command action within the group. */
	uint32_t user_data;       /*!< Stack private data. */
	void *param;              /*!< Command parameter. NULL if the action has no parameter. */
	uint32_t param_len;       /*!< Command parameter length. */
	uint16_t ret;             /*!< Command execution result. */
	void *psem;               /*!< Semaphore the API caller waits on until the command is executed. */
} rtk_bt_cmd_t;

/**
 * @struct    rtk_bt_evt_t
 * @brief     Bluetooth event message.
 */
typedef struct {
	uint8_t group;        /*!< Event group. */
	uint8_t evt;          /*!< Event code within the group. */
	uint32_t data_len;    /*!< Event data length. */
	void *data;           /*!< Event data. */
} rtk_bt_evt_t;

/********************************* Functions Declaration *******************************/

/**
 * @addtogroup BT_Functions BT Functions
 * @{
 */
/**
 * @addtogroup BT_Common_Functions BT Common Functions
 * @{
 */

/**
 * @brief     Convert an LE device address to a string in the format "XX:XX:XX:XX:XX:XX(type)".
 *            The type is "public", "random", "public-id" or "random-id" for @ref RTK_BT_LE_ADDR_TYPE_PUBLIC, @ref RTK_BT_LE_ADDR_TYPE_RANDOM,
 *            @ref RTK_BT_LE_ADDR_TYPE_RPA_PUBLIC and @ref RTK_BT_LE_ADDR_TYPE_RPA_RANDOM respectively, otherwise it is the hexadecimal
 *            value of the address type, such as "0xff".
 * @param[in] paddr: Pointer to the 6-byte LE device address of type @ref rtk_bt_le_addr_t, whose address value is stored in little-endian order.
 *                   Must not be NULL.
 * @param[out] str: Buffer that receives the address string.
 *                  Must not be NULL.
 * @param[in] len: Length of the buffer in bytes. It should be at least 29 to hold the longest string, such as "XX:XX:XX:XX:XX:XX(random-id)",
 *                 and the terminating NULL.
 */
void rtk_bt_le_addr_to_str(void *paddr, char *str, uint32_t len);

/**
 * @brief     Convert a device address value to a string in the format "XX:XX:XX:XX:XX:XX".
 * @param[in] paddr: Pointer to the 6-byte device address value, stored in little-endian order
 *                   (paddr[0] is the least significant byte and is printed last).
 *                   Must not be NULL.
 * @param[out] str: Buffer that receives the address string.
 *                  Must not be NULL.
 * @param[in] len: Length of the buffer in bytes. It should be at least 18 to hold the string and the terminating NULL.
 */
void rtk_bt_addr_val_to_str(uint8_t *paddr, char *str, uint32_t len);

/**
 * @brief     Convert a BR/EDR device address value to a string in the format "XX:XX:XX:XX:XX:XX".
 * @param[in] paddr: Pointer to the 6-byte BR/EDR device address value, stored in little-endian order
 *                   (paddr[0] is the least significant byte and is printed last).
 *                   Must not be NULL.
 * @param[out] str: Buffer that receives the address string.
 *                  Must not be NULL.
 * @param[in] len: Length of the buffer in bytes. It should be at least 18 to hold the string and the terminating NULL.
 */
void rtk_bt_br_addr_to_str(uint8_t *paddr, char *str, uint32_t len);

/**
 * @brief     Convert a device address to a string in the format "XX:XX:XX:XX:XX:XX(type)".
 *            The type is "le public", "le random", "le public-id", "le random-id" or "classic" for @ref RTK_BT_ADDR_LE_PUBLIC,
 *            @ref RTK_BT_ADDR_LE_RANDOM, @ref RTK_BT_ADDR_LE_RPA_PUBLIC, @ref RTK_BT_ADDR_LE_RPA_RANDOM and @ref RTK_BT_ADDR_CLASSIC
 *            respectively, otherwise it is the hexadecimal value of the address type, such as "0xff".
 * @param[in] type: Device address type, see @ref rtk_bt_addr_type_t.
 * @param[in] paddr: Pointer to the 6-byte device address value, stored in little-endian order
 *                   (paddr[0] is the least significant byte and is printed last).
 *                   Must not be NULL.
 * @param[out] str: Buffer that receives the address string.
 *                  Must not be NULL.
 * @param[in] len: Length of the buffer in bytes. It should be at least 32 to hold the longest string, such as "XX:XX:XX:XX:XX:XX(le random-id)",
 *                 and the terminating NULL.
 */
void rtk_bt_addr_to_str(uint8_t type, uint8_t *paddr, char *str, uint32_t len);

/**
 * @brief     Register the event callback of an API command/event group. A callback registered to the same group previously is replaced.
 * @param[in] group: API command/event group.
 * @param[in] cb: Event callback to register to the group.
 * @return
 *            - @ref rtk_bt_err_common
 * @note      - The callback is executed in the BT event task, except for direct calling events, which are executed in the stack task.
 *            - If the callback is complex and consumes too much stack, enlarge the stack size of the BT event task EVENT_TASK_STACK_SIZE.
 */
uint16_t rtk_bt_evt_register_callback(uint8_t group, rtk_bt_evt_cb_t cb);

/**
 * @brief     Unregister the event callback of an API command/event group.
 * @param[in] group: API command/event group.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_evt_unregister_callback(uint8_t group);

/**
 * @}
 */
/**
 * @}
 */

/**************************** Functions for API internal use ***************************/

#if defined(RTK_BT_API_MEM_PRE_ALLOC) && RTK_BT_API_MEM_PRE_ALLOC
/**
 * @brief     Pre-allocate the semaphore pool used by API commands.
 * @return
 *            - true: pre-allocate success.
 *            - false: pre-allocate failed.
 */
bool bt_api_sem_pool_init(void);

/**
 * @brief     Wait until all semaphores are given back to the pool, then release the semaphore pool.
 */
void bt_api_sem_pool_deinit(void);

/**
 * @brief     Pre-allocate the memory pool used by event messages.
 * @return
 *            - true: pre-allocate success.
 *            - false: pre-allocate failed.
 */
bool bt_evt_mem_pool_init(void);

/**
 * @brief     Release the memory pool used by event messages.
 */
void bt_evt_mem_pool_deinit(void);
#endif

/**
 * @brief     Send an API command to the API task and wait until it is executed.
 * @param[in] group: Command group.
 * @param[in] act: Command action within the group.
 * @param[in,out] param: Command parameter. NULL if the action has no parameter.
 * @param[in] param_len: Length of the command parameter.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_send_cmd(uint8_t group, uint8_t act, void *param, uint32_t param_len);

/**
 * @brief     Wait until all API commands that are being sent to the API task have been sent.
 */
void bt_wait_cmd_send_complete(void);

/**
 * @brief     Create the BT event task and its message queue and semaphore.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_evt_init(void);

/**
 * @brief     Delete the BT event task and its message queue and semaphore, and reset all registered event callbacks.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_evt_deinit(void);

/**
 * @brief     Allocate and initialize an event message.
 * @param[in] group: Event group.
 * @param[in] evt: Event code within the group.
 * @param[in] param_len: Length of the event data area.
 * @return
 *            - Pointer to the event message: Success.
 *            - NULL: Memory allocation failed.
 */
rtk_bt_evt_t *rtk_bt_event_create(uint8_t group, uint8_t evt, uint32_t param_len);

/**
 * @brief     Indicate an event to the application. A direct calling event is executed immediately in the caller context.
 *            Other events are sent to the BT event task.
 * @param[in] evt: Event message created by @ref rtk_bt_event_create.
 *                 Must not be NULL.
 * @param[out] cb_ret: Receives the return value of the event callback for a direct calling event.
 *                     May be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_evt_indicate(void *evt, uint8_t *cb_ret);

/**
 * @brief     Release an event message created by @ref rtk_bt_event_create.
 * @param[in] pevt: Event message to release.
 */
void rtk_bt_event_free(rtk_bt_evt_t *pevt);

#define BT_STRUCT_TAIL(ptr, type)   ((void *)((uint8_t *)ptr + sizeof(type)))

#define LE_TO_U32(_a)                                   \
        (((uint32_t)(*((uint8_t *)(_a) + 0)) << 0)  |   \
         ((uint32_t)(*((uint8_t *)(_a) + 1)) << 8)  |   \
         ((uint32_t)(*((uint8_t *)(_a) + 2)) << 16) |   \
         ((uint32_t)(*((uint8_t *)(_a) + 3)) << 24))

#define LE_TO_U16(_a)                           \
        (((uint16_t)(*((uint8_t *)(_a) + 0)) << 0)  |   \
         ((uint16_t)(*((uint8_t *)(_a) + 1)) << 8))

#define U32_TO_LE(_a, _data) {                          \
        *((uint8_t *)(_a) + 0) = ((_data) >> 0) & 0xFF; \
        *((uint8_t *)(_a) + 1) = ((_data) >> 8) & 0xFF; \
        *((uint8_t *)(_a) + 2) = ((_data) >> 16) & 0xFF;\
        *((uint8_t *)(_a) + 3) = ((_data) >> 24) & 0xFF;\
    }

#define U16_TO_LE(_a, _data) {                          \
        *((uint8_t *)(_a) + 0) = ((_data) >> 0) & 0xFF; \
        *((uint8_t *)(_a) + 1) = ((_data) >> 8) & 0xFF; \
    }

#ifndef HI_WORD
#define HI_WORD(x)      ((uint8_t)((x & 0xFF00) >> 8))
#endif

#ifndef LO_WORD
#define LO_WORD(x)      ((uint8_t)(x))
#endif

#define BT_APP_PROCESS(func)                                \
    do {                                                    \
        uint16_t __func_ret = func;                         \
        if (RTK_BT_OK != __func_ret) {                      \
            BT_LOGE("[APP] %s failed! line: %d, err: 0x%x\r\n", __func__, __LINE__, __func_ret);   \
            return -1;                                      \
        }                                                   \
    } while (0)

#define BT_APP_EVT_CB_PROCESS(func)                                \
    do {                                                    \
        uint16_t __func_ret = func;                         \
        if (RTK_BT_OK != __func_ret) {                      \
            BT_LOGE("[APP] %s failed! line: %d, err: 0x%x\r\n", __func__, __LINE__, __func_ret);   \
            return RTK_BT_EVT_CB_FAIL;                                      \
        }                                                   \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif /* __RTK_BT_COMMON_H__ */
