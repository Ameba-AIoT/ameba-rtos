/**
 * @file      rtk_bt_le_cs.h
 * @brief     Bluetooth LE Channel Sounding (CS) part type and function definition.
 * @copyright Copyright (c) 2025. Realtek Semiconductor Corporation. All rights reserved.
 */

#ifndef __RTK_BT_LE_CS_H__
#define __RTK_BT_LE_CS_H__

#ifdef __cplusplus
extern "C"
{
#endif

#include <rtk_bt_def.h>
#include <rtk_bt_common.h>
#include <rtk_bt_le_gap.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT

/********************************* Constants *********************************/
#define RTK_BT_LE_CS_INVALID_CONFIG_ID      0xFF    /*!< Invalid CS configuration ID. */
#define RTK_BT_LE_CS_MAX_CONFIG_NUM         4       /*!< Maximum number of CS configurations supported per connection. */
#define RTK_BT_LE_CS_MAX_ANTENNA_PATH       4       /*!< Maximum number of antenna paths supported. */
#define RTK_BT_LE_CS_FAE_TABLE_LEN          72      /*!< Remote FAE table length in octets, one octet per CS channel. */
#define RTK_BT_LE_CS_CHMAP_LEN              10      /*!< Channel map length in octets. Bit 0 of byte 0 is CS channel 0. */
#define RTK_BT_LE_CS_MAX_OVERRIDE_CHANNELS  72      /*!< Maximum number of channels in the CS test override channel list (Channel_Length 0x01 to 0x48). */
#define RTK_BT_LE_CS_T_MES_US               150     /*!< Minimum CS subevent space T_MES in us, see Vol 6, Part B, Section 4.1.4. */

/********************************* Data structure *********************************/
/**
 * @typedef   rtk_bt_le_cs_role_t
 * @brief     Bluetooth LE Channel Sounding role definition.
 */
typedef enum {
	RTK_BT_LE_CS_ROLE_INITIATOR = 0x00,    /*!< CS initiator role. */
	RTK_BT_LE_CS_ROLE_REFLECTOR = 0x01,    /*!< CS reflector role. */
} rtk_bt_le_cs_role_t;

/**
 * @typedef   rtk_bt_le_cs_main_mode_t
 * @brief     Bluetooth LE Channel Sounding main mode definition.
 * @note      The main mode and sub mode combination is validated by the controller.
 *            See Bluetooth Core Specification Vol 2, Part B, Table 4.11 for the allowed combinations.
 */
typedef enum {
	RTK_BT_LE_CS_MAIN_MODE_1 = 0x01,    /*!< Main mode 1: RTT only. */
	RTK_BT_LE_CS_MAIN_MODE_2 = 0x02,    /*!< Main mode 2: PBR only. */
	RTK_BT_LE_CS_MAIN_MODE_3 = 0x03,    /*!< Main mode 3: RTT and PBR. */
} rtk_bt_le_cs_main_mode_t;

/**
 * @typedef   rtk_bt_le_cs_sub_mode_t
 * @brief     Bluetooth LE Channel Sounding sub mode definition.
 */
typedef enum {
	RTK_BT_LE_CS_SUB_MODE_1      = 0x01,    /*!< Sub mode 1: RTT. Valid only with main mode 2. */
	RTK_BT_LE_CS_SUB_MODE_2      = 0x02,    /*!< Sub mode 2: PBR. Valid only with main mode 3. */
	RTK_BT_LE_CS_SUB_MODE_3      = 0x03,    /*!< Sub mode 3: RTT and PBR. Valid only with main mode 2. */
	RTK_BT_LE_CS_SUB_MODE_UNUSED = 0xFF,    /*!< Sub mode is not used. */
} rtk_bt_le_cs_sub_mode_t;

/**
 * @typedef   rtk_bt_le_cs_rtt_type_t
 * @brief     Bluetooth LE Channel Sounding RTT type definition.
 */
typedef enum {
	RTK_BT_LE_CS_RTT_TYPE_AA_ONLY         = 0x00,    /*!< RTT with access address only. */
	RTK_BT_LE_CS_RTT_TYPE_32BIT_SOUNDING  = 0x01,    /*!< RTT with 32-bit sounding sequence. */
	RTK_BT_LE_CS_RTT_TYPE_96BIT_SOUNDING  = 0x02,    /*!< RTT with 96-bit sounding sequence. */
	RTK_BT_LE_CS_RTT_TYPE_32BIT_RANDOM    = 0x03,    /*!< RTT with 32-bit random sequence. */
	RTK_BT_LE_CS_RTT_TYPE_64BIT_RANDOM    = 0x04,    /*!< RTT with 64-bit random sequence. */
	RTK_BT_LE_CS_RTT_TYPE_96BIT_RANDOM    = 0x05,    /*!< RTT with 96-bit random sequence. */
	RTK_BT_LE_CS_RTT_TYPE_128BIT_RANDOM   = 0x06,    /*!< RTT with 128-bit random sequence. */
} rtk_bt_le_cs_rtt_type_t;

/**
 * @typedef   rtk_bt_le_cs_sync_phy_t
 * @brief     PHY used for CS_SYNC exchange in a CS step.
 */
typedef enum {
	RTK_BT_LE_CS_SYNC_PHY_1M      = 0x01,    /*!< LE 1M PHY. */
	RTK_BT_LE_CS_SYNC_PHY_2M      = 0x02,    /*!< LE 2M PHY. */
	RTK_BT_LE_CS_SYNC_PHY_2M_2BT  = 0x03,    /*!< LE 2M 2BT PHY. */
} rtk_bt_le_cs_sync_phy_t;

/**
 * @typedef   rtk_bt_le_cs_sync_antenna_selection_opt_t
 * @brief     Antenna identifier used for CS_SYNC packets by the local Controller.
 */
typedef enum {
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_ONE                   = 0x01,    /*!< Use antenna identifier 1. */
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_TWO                   = 0x02,    /*!< Use antenna identifier 2. */
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_THREE                 = 0x03,    /*!< Use antenna identifier 3. */
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_FOUR                  = 0x04,    /*!< Use antenna identifier 4. */
#if 1
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_REPETITIVE_EACH_TWICE = 0xFD,    /*!< Use antennas in repetitive order {1, 1, ..., Num_Antennae_Supported, Num_Antennae_Supported}. */
#endif /* ZEPHYR_RTK_PATCH */
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_REPETITIVE            = 0xFE,    /*!< Use antennas in repetitive order from 1 to Num_Antennae_Supported. */
	RTK_BT_LE_CS_ANTENNA_SELECTION_OPT_NO_RECOMMENDATION     = 0xFF,    /*!< No recommendation for the local Controller antenna selection. */
} rtk_bt_le_cs_sync_antenna_selection_opt_t;

/**
 * @typedef   rtk_bt_le_cs_test_antenna_selection_t
 * @brief     Antenna identifier used for CS_SYNC packets during a CS test.
 * @note      Unlike @ref rtk_bt_le_cs_sync_antenna_selection_opt_t, the CS test command only
 *            accepts antenna identifiers 1 to 4, see Vol 4 Part E 7.8.142.
 */
typedef enum {
	RTK_BT_LE_CS_TEST_ANTENNA_SEL_ONE   = 0x01,    /*!< Use antenna identifier 1. */
	RTK_BT_LE_CS_TEST_ANTENNA_SEL_TWO   = 0x02,    /*!< Use antenna identifier 2. */
	RTK_BT_LE_CS_TEST_ANTENNA_SEL_THREE = 0x03,    /*!< Use antenna identifier 3. */
	RTK_BT_LE_CS_TEST_ANTENNA_SEL_FOUR  = 0x04,    /*!< Use antenna identifier 4. */
} rtk_bt_le_cs_test_antenna_selection_t;

/**
 * @typedef   rtk_bt_le_cs_chsel_type_t
 * @brief     Bluetooth LE Channel Sounding channel selection algorithm type definition.
 * @note      Mode-0 steps always use Channel Selection Algorithm #3a, so only the two
 *            non-mode-0 algorithms are listed here.
 */
typedef enum {
	RTK_BT_LE_CS_CHSEL_TYPE_3B = 0x00,    /*!< Channel Selection Algorithm #3b. */
	RTK_BT_LE_CS_CHSEL_TYPE_3C = 0x01,    /*!< Channel Selection Algorithm #3c. */
} rtk_bt_le_cs_chsel_type_t;

/**
 * @typedef   rtk_bt_le_cs_ch3c_shape_t
 * @brief     Channel shape used by Channel Selection Algorithm #3c.
 */
typedef enum {
	RTK_BT_LE_CS_CH3C_SHAPE_HAT = 0x00,    /*!< Hat shape. */
	RTK_BT_LE_CS_CH3C_SHAPE_X   = 0x01,    /*!< X shape. */
} rtk_bt_le_cs_ch3c_shape_t;

/**
 * @typedef   rtk_bt_le_cs_tone_antenna_config_t
 * @brief     Antenna configuration index used during the tone phases of CS steps. AxBy means the initiator has x antennas and the reflector has y antennas.
 */
typedef enum {
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A1_B1 = 0x00,    /*!< Initiator 1 antenna, reflector 1 antenna. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A2_B1 = 0x01,    /*!< Initiator 2 antennas, reflector 1 antenna. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A3_B1 = 0x02,    /*!< Initiator 3 antennas, reflector 1 antenna. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A4_B1 = 0x03,    /*!< Initiator 4 antennas, reflector 1 antenna. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A1_B2 = 0x04,    /*!< Initiator 1 antenna, reflector 2 antennas. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A1_B3 = 0x05,    /*!< Initiator 1 antenna, reflector 3 antennas. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A1_B4 = 0x06,    /*!< Initiator 1 antenna, reflector 4 antennas. */
	RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A2_B2 = 0x07,    /*!< Initiator 2 antennas, reflector 2 antennas. */
} rtk_bt_le_cs_tone_antenna_config_t;

/**
 * @typedef   rtk_bt_le_cs_snr_control_t
 * @brief     CS SNR control options.
 */
typedef enum {
	RTK_BT_LE_CS_SNR_CONTROL_18DB     = 0x00,    /*!< 18 dB. */
	RTK_BT_LE_CS_SNR_CONTROL_21DB     = 0x01,    /*!< 21 dB. */
	RTK_BT_LE_CS_SNR_CONTROL_24DB     = 0x02,    /*!< 24 dB. */
	RTK_BT_LE_CS_SNR_CONTROL_27DB     = 0x03,    /*!< 27 dB. */
	RTK_BT_LE_CS_SNR_CONTROL_30DB     = 0x04,    /*!< 30 dB. */
	RTK_BT_LE_CS_SNR_CONTROL_NOT_USED = 0xFF,    /*!< SNR control not used. */
} rtk_bt_le_cs_snr_control_t;

/**
 * @typedef   rtk_bt_le_cs_procedure_phy_t
 * @brief     PHY used for CS procedures.
 */
typedef enum {
	RTK_BT_LE_CS_PROCEDURE_PHY_1M       = 0x01,    /*!< LE 1M PHY. */
	RTK_BT_LE_CS_PROCEDURE_PHY_2M       = 0x02,    /*!< LE 2M PHY. */
	RTK_BT_LE_CS_PROCEDURE_PHY_CODED_S8 = 0x03,    /*!< LE Coded PHY with S=8 data coding. */
	RTK_BT_LE_CS_PROCEDURE_PHY_CODED_S2 = 0x04,    /*!< LE Coded PHY with S=2 data coding. */
} rtk_bt_le_cs_procedure_phy_t;

/**
 * @typedef   rtk_bt_le_cs_proc_enable_t
 * @brief     Bluetooth LE Channel Sounding procedure enable state definition.
 */
typedef enum {
	RTK_BT_LE_CS_PROC_DISABLE = 0x00,    /*!< Disable CS procedures. */
	RTK_BT_LE_CS_PROC_ENABLE  = 0x01,    /*!< Enable CS procedures. */
} rtk_bt_le_cs_proc_enable_t;

/**
 * @struct    rtk_bt_le_cs_set_default_settings_param_t
 * @brief     Bluetooth LE Channel Sounding set default settings parameter definition.
 */
typedef struct {
	uint16_t conn_handle;                                                   /*!< Connection handle of the ACL connection.
                                                                             *   Range: 0x0000 to 0x0EFF. */
	bool enable_initiator_role;                                             /*!< Enable the CS initiator role.
                                                                             *   0: Initiator role is disabled.
                                                                             *   1: Initiator role is enabled. */
	bool enable_reflector_role;                                             /*!< Enable the CS reflector role.
                                                                             *   0: Reflector role is disabled.
                                                                             *   1: Reflector role is enabled. */
	rtk_bt_le_cs_sync_antenna_selection_opt_t cs_sync_antenna_selection;    /*!< Antenna identifier used for CS_SYNC packets by the local Controller. */
	int8_t max_tx_power;                                                    /*!< Maximum output power (EIRP) in dBm used for all CS transmissions.
                                                                             *   Range: -127 to 20.
                                                                             *   All other values: Reserved for future use. */
} rtk_bt_le_cs_set_default_settings_param_t;

/**
 * @struct    rtk_bt_le_cs_config_t
 * @brief     Parameters to create or update a CS configuration, passed to @ref rtk_bt_le_cs_create_config.
 */
typedef struct {
	uint8_t id;                                          /*!< CS configuration ID.
                                                          *   Range: 0x00 to 0x03.
                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_main_mode_t main_mode;                  /*!< CS main mode */
	rtk_bt_le_cs_sub_mode_t sub_mode;                    /*!< CS sub mode. */
	uint8_t min_main_mode_steps;                         /*!< Minimum number of CS main mode steps to be executed before a sub mode
                                                          *   step is executed.
                                                          *   Range: 0x01 to 0xFF. Reserved when the sub mode is unused.
                                                          *   All other values: Reserved for future use. */
	uint8_t max_main_mode_steps;                         /*!< Maximum number of CS main mode steps to be executed before a sub mode
                                                          *   step is executed.
                                                          *   Range: 0x01 to 0xFF. Reserved when the sub mode is unused.
                                                          *   All other values: Reserved for future use. */
	uint8_t main_mode_repetition;                        /*!< Number of main mode steps taken from the end of the last CS subevent to be
                                                          *   repeated at the beginning of the current CS subevent, directly after the
                                                          *   last mode-0 step of that subevent.
                                                          *   Range: 0x00 to 0x03.
                                                          *   All other values: Reserved for future use. */
	uint8_t mode_0_steps;                                /*!< Number of CS mode-0 steps to be included at the beginning of each CS subevent.
                                                          *   Range: 0x01 to 0x03.
                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_role_t role;                            /*!< CS role of the local device. */
	rtk_bt_le_cs_rtt_type_t rtt_type;                    /*!< RTT type. */
	rtk_bt_le_cs_sync_phy_t cs_sync_phy;                 /*!< PHY used for CS_SYNC packets. */
	uint8_t channel_map[RTK_BT_LE_CS_CHMAP_LEN];         /*!< Channel map used for CS procedures, RTK_BT_LE_CS_CHMAP_LEN bytes.
                                                          *   Bit n is CS channel index n: 1 means enabled, 0 means disabled.
                                                          *   Channels 0, 1, 23, 24, 25, 77 and 78 shall be set to 0; bit 79 is
                                                          *   reserved and shall be set to 0.
                                                          *   At least 15 channels shall be enabled. */
	uint8_t channel_map_repetition;                      /*!< Number of times the channel map is cycled through for non-mode-0 steps
                                                          *   within a CS procedure.
                                                          *   Range: 0x01 to 0xFF.
                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_chsel_type_t channel_selection_type;    /*!< Channel selection algorithm. */
	rtk_bt_le_cs_ch3c_shape_t ch3c_shape;                /*!< Channel sequence shape of Channel Selection Algorithm #3c. */
	uint8_t ch3c_jump;                                   /*!< Number of channels skipped in each rising and falling sequence, used by
                                                          *   Channel Selection Algorithm #3c.
                                                          *   Range: 0x02 to 0x08, ignored unless channel_selection_type is 1.
                                                          *   All other values: Reserved for future use. */
	uint8_t cs_enhancements_1;                           /*!< CS enhancements 1 bitfield.
                                                          *   Bit 0: IPT enabled in the CS reflector.
                                                          *   All other bits: Reserved for future use. */
} rtk_bt_le_cs_config_t;

/**
 * @struct    rtk_bt_le_cs_create_config_param_t
 * @brief     Bluetooth LE Channel Sounding create config parameter definition.
 */
typedef struct {
	uint16_t conn_handle;      /*!< Connection handle of the ACL connection.
                                *   Range: 0x0000 to 0x0EFF. */
	uint8_t create_context;    /*!< Write CS configuration in local Controller only.
                                *   0x00: Write CS configuration in local Controller only.
                                *   0x01: Write CS configuration in both local and remote Controller using Channel Sounding Configuration procedure.
                                *   All other values: Reserved for future use. */
	rtk_bt_le_cs_config_t config;
} rtk_bt_le_cs_create_config_param_t;

/**
 * @struct    rtk_bt_le_cs_proc_params_t
 * @brief     Bluetooth LE Channel Sounding set procedure parameters parameter definition.
 */
typedef struct {
	uint16_t conn_handle;                                                 /*!< Connection handle of the ACL connection.
                                                                           *   Range: 0x0000 to 0x0EFF. */
	uint8_t  config_id;                                                   /*!< CS configuration ID this parameter set applies to. */
	uint16_t max_procedure_len;                                           /*!< Maximum duration of each CS procedure.
                                                                           *   Units: 0.625 ms. */
	uint16_t min_procedure_interval;                                      /*!< Minimum number of ACL connection events between two consecutive CS procedures.
                                                                           *   Range: 0x0001 to 0xFFFF. */
	uint16_t max_procedure_interval;                                      /*!< Maximum number of ACL connection events between two consecutive CS procedures.
                                                                           *   Range: 0x0001 to 0xFFFF. */
	uint16_t max_procedure_count;                                         /*!< Maximum number of consecutive CS procedures.
                                                                           *   0 means an indefinite number of procedures.
                                                                           *   If 1, min_procedure_interval and max_procedure_interval are ignored. */
	uint32_t min_subevent_len;                                            /*!< Minimum duration of each CS subevent.
                                                                           *   Units: us. */
	uint32_t max_subevent_len;                                            /*!< Maximum duration of each CS subevent.
                                                                           *   Units: us. */
	rtk_bt_le_cs_tone_antenna_config_t  tone_antenna_config_selection;    /*!< Antenna configuration index (ACI) used during the tone phase. */
	rtk_bt_le_cs_procedure_phy_t  phy;                                    /*!< PHY used for the CS tones. */
	int8_t   tx_power_delta;                                              /*!< Transmit power delta, in signed dB, to indicate the recommended difference between the remote
                                                                           *   device’s power level for the CS tones and CS_SYNC packets and the existing power level for the PHY indicated by the PHY parameter. */
	uint8_t  preferred_peer_antenna;                                      /*!< Preferred antenna elements to be used by the peer device.
                                                                           *   The number of bits set shall be greater than or equal to the number of
                                                                           *   antenna elements denoted by tone_antenna_config_selection. */
	rtk_bt_le_cs_snr_control_t  snr_control_initiator;                    /*!< SNR control adjustment for CS_SYNC transmissions of the initiator. */
	rtk_bt_le_cs_snr_control_t  snr_control_reflector;                    /*!< SNR control adjustment for CS_SYNC transmissions of the reflector. */
} rtk_bt_le_cs_proc_params_t;

/**
 * @struct    rtk_bt_le_cs_caps_t
 * @brief     Channel Sounding capabilities of a Controller, used by @ref rtk_bt_le_cs_read_local_caps,
 *            @ref rtk_bt_le_cs_write_cached_remote_caps and @ref RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_IND.
 */
typedef struct {
	uint8_t  num_config_supported;          /*!< Number of CS configurations supported per connection.
                                             *   Range: 0x01 to 0x04.
                                             *   All other values: Reserved for future use. */
	uint16_t max_consecutive_procedures;    /*!< Maximum number of consecutive CS procedures supported.
                                             *   0x0000: both fixed and indefinite numbers of CS procedures are supported.
                                             *   0x0001 to 0xFFFF: maximum number of consecutive CS procedures supported. */
	uint8_t  num_antennas_supported;        /*!< Number of antennas supported.
                                             *   Range: 0x01 to 0x04.
                                             *   All other values: Reserved for future use. */
	uint8_t  max_antenna_paths;             /*!< Maximum number of antenna paths supported.
                                             *   Range: 0x01 to 0x04.
                                             *   All other values: Reserved for future use. */
	uint8_t  roles_supported;               /*!< CS roles supported (bitmask).
                                             *   Bit 0: initiator.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 1: reflector.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   All other bits: Reserved for future use. */
	uint8_t  modes_supported;               /*!< Optional CS modes supported (bitmask).
                                             *   Bit 0: mode-3.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   All other bits: Reserved for future use. */
	uint8_t  rtt_capability;                /*!< RTT time-of-flight accuracy capability (bitmask).
                                             *   Each bit tells whether the matching RTT N field refers to the 150 ns or the 10 ns accuracy requirement.
                                             *   Bit 0 to bit 2 apply to all supported PHYs if bit 5 of subfeatures_supported is 0,
                                             *   otherwise to the LE 1M PHY only.
                                             *   Bit 0: AA-Only. Ignored and shall be 0 if rtt_aa_only_n is 0x00.
                                             *   0: rtt_aa_only_n refers to the 150 ns accuracy requirement.
                                             *   1: rtt_aa_only_n refers to the 10 ns accuracy requirement.
                                             *   Bit 1: sounding sequence. Ignored and shall be 0 if rtt_sounding_n is 0x00.
                                             *   0: rtt_sounding_n refers to the 150 ns accuracy requirement.
                                             *   1: rtt_sounding_n refers to the 10 ns accuracy requirement.
                                             *   Bit 2: random sequence. Ignored and shall be 0 if rtt_random_sequence_n is 0x00.
                                             *   0: rtt_random_sequence_n refers to the 150 ns accuracy requirement.
                                             *   1: rtt_random_sequence_n refers to the 10 ns accuracy requirement.
                                             *   Bit 3 to bit 5 apply to the LE 2M and LE 2M 2BT PHYs, if supported. They are only valid when bit 5 of
                                             *   subfeatures_supported is 1. These bits are always 0 for a v1 controller.
                                             *   The rtt_2m_*_n fields are in @ref rtk_bt_le_cs_caps_v2_t.
                                             *   Bit 3: 2M-AA-Only. Ignored and shall be 0 if rtt_2m_aa_only_n is 0x00
                                             *   or bit 5 of subfeatures_supported is 0.
                                             *   0: rtt_2m_aa_only_n refers to the 150 ns accuracy requirement.
                                             *   1: rtt_2m_aa_only_n refers to the 10 ns accuracy requirement.
                                             *   Bit 4: 2M-sounding sequence. Ignored and shall be 0 if rtt_2m_sounding_n is 0x00
                                             *   or bit 5 of subfeatures_supported is 0.
                                             *   0: rtt_2m_sounding_n refers to the 150 ns accuracy requirement.
                                             *   1: rtt_2m_sounding_n refers to the 10 ns accuracy requirement.
                                             *   Bit 5: 2M-random sequence. Ignored and shall be 0 if rtt_2m_random_sequence_n is 0x00
                                             *   or bit 5 of subfeatures_supported is 0.
                                             *   0: rtt_2m_random_sequence_n refers to the 150 ns accuracy requirement.
                                             *   1: rtt_2m_random_sequence_n refers to the 10 ns accuracy requirement.
                                             *   All other bits: Reserved for future use. */
	uint8_t  rtt_aa_only_n;                 /*!< Number of CS_SYNC exchanges needed to achieve the accuracy requirement of RTT AA-Only.
                                             *   0x00: RTT AA-Only is not supported.
                                             *   0x01 to 0xFF: number of CS_SYNC exchanges needed to satisfy the accuracy requirements. */
	uint8_t  rtt_sounding_n;                /*!< Number of CS_SYNC exchanges needed to achieve the accuracy requirement of RTT Sounding.
                                             *   0x00: RTT Sounding is not supported.
                                             *   0x01 to 0xFF: number of CS_SYNC exchanges needed to satisfy the accuracy requirements. */
	uint8_t  rtt_random_sequence_n;         /*!< Number of CS_SYNC exchanges needed to achieve the accuracy requirement of RTT Random Sequence.
                                             *   0x00: RTT Random Sequence is not supported.
                                             *   0x01 to 0xFF: number of CS_SYNC exchanges needed to satisfy the accuracy requirements. */
	uint16_t nadm_sounding_capability;      /*!< Normalized Attack Detector Metric (NADM) support when a CS_SYNC with sounding sequence is received (bitmask).
                                             *   Bit 0: phase-based NADM.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 1: amplitude-based NADM.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   All other bits: Reserved for future use. */
	uint16_t nadm_random_capability;        /*!< Normalized Attack Detector Metric (NADM) support when a CS_SYNC with random sequence is received (bitmask).
                                             *   Bit 0: phase-based NADM.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 1: amplitude-based NADM.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   All other bits: Reserved for future use. */
	uint8_t  cs_sync_phys_supported;        /*!< PHYs supported for CS_SYNC exchanges (bitmask).
                                             *   Bit 1: LE 2M PHY.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 2: LE 2M 2BT PHY.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   All other bits: Reserved for future use. */
	uint16_t subfeatures_supported;         /*!< Subfeatures supported (bitmask).
                                             *   Bit 1: CS with a Frequency Actuation Error of zero relative to mode-0
                                             *   transmissions in the reflector role.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 2: Channel Selection Algorithm #3c.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 3: phase-based ranging from an RTT sounding sequence.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 4: Interlude Packet Timing (IPT) in the CS reflector.
                                             *   0: not supported.
                                             *   1: supported.
                                             *   Bit 5: CS RTT accuracy specified on a per PHY basis.
                                             *   0: the RTT accuracy requirements apply to all supported PHYs.
                                             *   1: the RTT accuracy requirements apply to the LE 1M PHY only.
                                             *   Shall only be set to 1 when the v2 commands and events are used.
                                             *   All other bits: Reserved for future use. */
	uint16_t t_ip1_times_supported;         /*!< T_IP1 time durations supported during CS steps (bitmask).
                                             *   Bit 0: 10 us.
                                             *   Bit 1: 20 us.
                                             *   Bit 2: 30 us.
                                             *   Bit 3: 40 us.
                                             *   Bit 4: 50 us.
                                             *   Bit 5: 60 us.
                                             *   Bit 6: 80 us.
                                             *   All other bits: Reserved for future use. */
	uint16_t t_ip2_times_supported;         /*!< T_IP2 time durations supported during CS steps (bitmask).
                                             *   Bit 0: 10 us.
                                             *   Bit 1: 20 us.
                                             *   Bit 2: 30 us.
                                             *   Bit 3: 40 us.
                                             *   Bit 4: 50 us.
                                             *   Bit 5: 60 us.
                                             *   Bit 6: 80 us.
                                             *   All other bits: Reserved for future use. */
	uint16_t t_fcs_times_supported;         /*!< T_FCS time durations supported during CS steps (bitmask).
                                             *   Bit 0: 15 us.
                                             *   Bit 1: 20 us.
                                             *   Bit 2: 30 us.
                                             *   Bit 3: 40 us.
                                             *   Bit 4: 50 us.
                                             *   Bit 5: 60 us.
                                             *   Bit 6: 80 us.
                                             *   Bit 7: 100 us.
                                             *   Bit 8: 120 us.
                                             *   All other bits: Reserved for future use. */
	uint16_t t_pm_times_supported;          /*!< T_PM time durations supported during CS steps (bitmask).
                                             *   Bit 0: 10 us.
                                             *   Bit 1: 20 us.
                                             *   All other bits: Reserved for future use. */
	uint8_t  t_sw_time_supported;           /*!< Time in microseconds for the antenna switch period of the CS tones.
                                             *   Valid values: 0x00, 0x01, 0x02, 0x04 or 0x0A.
                                             *   All other values: Reserved for future use. */
	uint8_t  tx_snr_capability;             /*!< Supported SNR levels used in RTT packets (bitmask).
                                             *   Bit 0: 18 dB.
                                             *   Bit 1: 21 dB.
                                             *   Bit 2: 24 dB.
                                             *   Bit 3: 27 dB.
                                             *   Bit 4: 30 dB.
                                             *   All other bits: Reserved for future use. */
} rtk_bt_le_cs_caps_t;

/**
 * @struct    rtk_bt_le_cs_caps_v2_t
 * @brief     Channel Sounding capabilities of a Controller supporting the v2 commands and events, used by
 *            @ref rtk_bt_le_cs_read_local_caps_v2, @ref rtk_bt_le_cs_write_cached_remote_caps_v2 and
 *            @ref RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_V2_IND.
 * @note      The fields after v1 only exist in the v2 commands and events. They are 0 when the capabilities come from a
 *            v1 Controller, and they are not written to the Controller by the v1 commands.
 *            The rtt_2m_*_n fields give the number of CS_SYNC exchanges on the LE 2M and LE 2M 2BT PHYs. Their accuracy
 *            is in bit 3 to bit 5 of v1.rtt_capability, and they are only used when bit 5 of v1.subfeatures_supported
 *            (CS RTT accuracy specified on a per PHY basis) is 1.
 */
typedef struct {
	rtk_bt_le_cs_caps_t v1;                 /*!< Capabilities shared with the v1 commands and events. */
	uint16_t t_ip2_ipt_times_supported;     /*!< T_IP2_IPT time durations supported during CS steps (bitmask).
                                             *   Bit 0: 10 us.
                                             *   Bit 1: 20 us.
                                             *   Bit 2: 30 us.
                                             *   Bit 3: 40 us.
                                             *   Bit 4: 50 us.
                                             *   Bit 5: 60 us.
                                             *   Bit 6: 80 us.
                                             *   All other bits: Reserved for future use. */
	uint8_t  t_sw_ipt_time_supported;       /*!< Time in microseconds for the antenna switch period of the CS tones during IPT.
                                             *   Valid values: 0x00, 0x01, 0x02, 0x04 or 0x0A.
                                             *   All other values: Reserved for future use. */
	uint8_t  rtt_2m_aa_only_n;              /*!< Number of CS_SYNC exchanges needed to satisfy the accuracy requirement of RTT AA-Only
                                             *   on the LE 2M or LE 2M 2BT PHY.
                                             *   0x00: RTT AA-Only is not supported on either of the two PHYs.
                                             *   0x01 to 0xFF: number of CS_SYNC exchanges needed to satisfy the accuracy requirement. */
	uint8_t  rtt_2m_sounding_n;             /*!< Number of CS_SYNC exchanges needed to satisfy the accuracy requirement of RTT Sounding Sequence
                                             *   on the LE 2M or LE 2M 2BT PHY.
                                             *   0x00: RTT Sounding Sequence is not supported on either of the two PHYs.
                                             *   0x01 to 0xFF: number of CS_SYNC exchanges needed to satisfy the accuracy requirement. */
	uint8_t  rtt_2m_random_sequence_n;      /*!< Number of CS_SYNC exchanges needed to satisfy the accuracy requirement of RTT Random Sequence
                                             *   on the LE 2M or LE 2M 2BT PHY.
                                             *   0x00: RTT Random Sequence is not supported on either of the two PHYs.
                                             *   0x01 to 0xFF: number of CS_SYNC exchanges needed to satisfy the accuracy requirement. */
} rtk_bt_le_cs_caps_v2_t;

/**
 * @struct    rtk_bt_le_cs_subevent_step_t
 * @brief     Parsed content of a single CS step.
 */
typedef struct {
	uint8_t mode;           /*!< Mode type of this CS step. */
	uint8_t channel;        /*!< CS channel index used by this CS step. */
	uint8_t data_len;       /*!< Length in octets of the mode and role specific data. */
	const uint8_t *data;    /*!< Mode and role specific data of this CS step.
                             *   Only valid inside the subevent result callback. */
} rtk_bt_le_cs_subevent_step_t;

/**
 * @struct    rtk_bt_le_cs_subevent_result_t
 * @brief     Bluetooth LE Channel Sounding subevent result definition.
 * @note      The buffer pointed to by step_data is only valid while the subevent result callback is
 *            running. It is released as soon as the callback returns. An application that needs to
 *            keep the content shall copy it inside the callback.
 */
typedef struct {
	uint8_t  config_id;                 /*!< CS configuration ID this subevent belongs to. */
	uint16_t start_acl_conn_event;      /*!< ACL connection event counter at the start of this CS procedure. */
	uint16_t procedure_counter;         /*!< Procedure counter of this CS procedure. */
	uint16_t frequency_compensation;    /*!< Frequency compensation value as reported by the Controller, a 15-bit signed integer.
                                         *   Units: 0.01 ppm. Range: -100 ppm (0x58F0) to +100 ppm (0x2710).
                                         *   0xC000 means not available, or the role is not initiator. */
	int8_t   reference_power_level;     /*!< Reference power level.
                                         *   Units: dBm. 0x7F means not available. */
	uint8_t  procedure_done_status;     /*!< Procedure completion status. */
	uint8_t  subevent_done_status;      /*!< Subevent completion status. */
	uint8_t  procedure_abort_reason;    /*!< Reason the CS procedure was aborted. */
	uint8_t  subevent_abort_reason;     /*!< Reason the CS subevent was aborted. */
	uint8_t  num_antenna_paths;         /*!< Number of antenna paths reported in this subevent. */
	uint8_t  num_steps_reported;        /*!< Number of CS steps reported in this subevent. */
	uint8_t  abort_step;                /*!< Index of the first CS step that was aborted in this subevent.
                                         *   Derived by the host from the number of steps received before the abort, it is not reported by the controller.
                                         *   Valid only when subevent_done_status indicates that the subevent was aborted.
                                         *   255: The subevent was not aborted. */
	const uint8_t *step_data;           /*!< Raw step data of this subevent.
                                         *   Only valid inside the subevent result callback. */
	uint16_t step_data_len;             /*!< Length in octets of step_data. */
} rtk_bt_le_cs_subevent_result_t;

/**
 * @struct    rtk_bt_le_cs_security_enable_ind_t
 * @brief     Bluetooth LE Channel Sounding security enable complete event msg.
 */
typedef struct {
	uint16_t conn_handle;    /*!< Connection handle of the ACL connection.
                              *   Range: 0x0000 to 0x0EFF. */
	uint8_t  status;         /*!< 0 on success, otherwise an HCI error code. */
} rtk_bt_le_cs_security_enable_ind_t;

/**
 * @struct    rtk_bt_le_cs_config_complete_ind_t
 * @brief     Bluetooth LE Channel Sounding config create or remove complete event msg.
 */
typedef struct {
	uint16_t conn_handle;            /*!< Connection handle of the ACL connection.
                                      *   Range: 0x0000 to 0x0EFF. */
	uint8_t  status;                 /*!< 0 on success, otherwise an HCI error code. */
	uint8_t  action;                 /*!< Action performed.
                                      *   0x00: configuration removed.
                                      *   0x01: configuration created. */
	rtk_bt_le_cs_config_t config;    /*!< CS configuration that was created or removed.
                                      *   Valid only when status is 0 and action is 1. */
	uint8_t  t_ip1_time_us;          /*!< Interlude time in microseconds between the CS_SYNC packets used in
                                      *   mode-0 and mode-1 steps, as selected by the Controller.
                                      *   Valid only when status is 0 and action is 1. */
	uint8_t  t_ip2_time_us;          /*!< Interlude time in microseconds between the CS tones, as selected by
                                      *   the Controller.
                                      *   Valid only when status is 0 and action is 1. */
	uint8_t  t_fcs_time_us;          /*!< Time in microseconds for frequency changes, as selected by the
                                      *   Controller.
                                      *   Valid only when status is 0 and action is 1. */
	uint8_t  t_pm_time_us;           /*!< Phase measurement period of the CS tones in microseconds, as selected
                                      *   by the Controller.
                                      *   Valid only when status is 0 and action is 1. */
} rtk_bt_le_cs_config_complete_ind_t;

/**
 * @struct    rtk_bt_le_cs_proc_enable_complete_ind_t
 * @brief     Bluetooth LE Channel Sounding procedure enable or disable complete event msg.
 */
typedef struct {
	uint16_t conn_handle;            /*!< Connection handle of the ACL connection.
                                      *   Range: 0x0000 to 0x0EFF. */
	uint8_t  config_id;              /*!< CS configuration ID the state applies to. */
	uint8_t  state;                  /*!< CS procedure state. See @ref rtk_bt_le_cs_proc_enable_t. */
	uint8_t  status;                 /*!< 0 on success, otherwise an HCI error code. */
	int8_t  selected_tx_power;       /*!< Transmit power selected by the controller for CS tones.
                                      *   Units: dBm. */
	uint8_t  subevents_per_event;    /*!< Number of CS subevents per CS event. */
	uint16_t subevent_interval;      /*!< Interval between two consecutive CS subevents.
                                      *   Units: 0.625 ms. */
	uint32_t subevent_len;           /*!< Duration of each CS subevent.
                                      *   Units: us. */
	uint16_t event_interval;         /*!< Number of ACL connection events between consecutive CS event anchor points. */
	uint16_t procedure_interval;     /*!< Number of ACL connection events between consecutive CS procedure anchor points. */
	uint16_t procedure_count;        /*!< Number of consecutive CS procedures scheduled. */
} rtk_bt_le_cs_proc_enable_complete_ind_t;

/**
 * @struct    rtk_bt_le_cs_read_remote_caps_ind_t
 * @brief     Bluetooth LE Channel Sounding read remote capabilities complete event msg (v1 event),
 *            indicated by @ref RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_IND.
 */
typedef struct {
	uint16_t conn_handle;        /*!< Connection handle of the ACL connection.
                                  *   Range: 0x0000 to 0x0EFF. */
	uint8_t  status;             /*!< 0 on success, otherwise an HCI error code. */
	rtk_bt_le_cs_caps_t caps;    /*!< Remote CS capabilities. All zero if status is not 0. */
} rtk_bt_le_cs_read_remote_caps_ind_t;

/**
 * @struct    rtk_bt_le_cs_read_remote_caps_v2_ind_t
 * @brief     Bluetooth LE Channel Sounding read remote capabilities complete event msg (v2 event),
 *            indicated by @ref RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_V2_IND.
 */
typedef struct {
	uint16_t conn_handle;           /*!< Connection handle of the ACL connection.
                                     *   Range: 0x0000 to 0x0EFF. */
	uint8_t  status;                /*!< 0 on success, otherwise an HCI error code. */
	rtk_bt_le_cs_caps_v2_t caps;    /*!< Remote CS capabilities. All zero if status is not 0. */
} rtk_bt_le_cs_read_remote_caps_v2_ind_t;

/**
 * @struct    rtk_bt_le_cs_read_remote_fae_ind_t
 * @brief     Bluetooth LE Channel Sounding read remote FAE table complete event msg.
 */
typedef struct {
	uint16_t conn_handle;                                     /*!< Connection handle of the ACL connection.
                                                               *   Range: 0x0000 to 0x0EFF. */
	uint8_t  status;                                          /*!< 0 on success, otherwise an HCI error code. */
	int8_t   remote_fae_table[RTK_BT_LE_CS_FAE_TABLE_LEN];    /*!< Per-channel mode-0 frequency actuation error table
                                                               *   of the peer device. */
} rtk_bt_le_cs_read_remote_fae_ind_t;

/**
 * @struct    rtk_bt_le_cs_subevent_result_ind_t
 * @brief     Bluetooth LE Channel Sounding subevent result event msg.
 * @note      The buffer pointed to by result.step_data is only valid while the subevent result
 *            callback is running.
 */
typedef struct {
	uint16_t conn_handle;                     /*!< Connection handle of the ACL connection.
                                               *   Range: 0x0000 to 0x0EFF. */
	rtk_bt_le_cs_subevent_result_t result;    /*!< Parsed CS subevent result. */
} rtk_bt_le_cs_subevent_result_ind_t;

/* These structures carry parameters between the API layer and the stack adapter layer.
 * They are private to the two layers and are not exposed to applications.
 * Fixed fields are used instead of pointers to avoid lifetime issues when a command is
 * passed across tasks. */

/**
 * @struct    rtk_bt_le_cs_conn_caps_param_t
 * @brief     Message used to carry the cached remote CS capabilities.
 */
typedef struct {
	uint16_t conn_handle;        /*!< Connection handle of the ACL connection.
                                  *   Range: 0x0000 to 0x0EFF. */
	rtk_bt_le_cs_caps_t caps;    /*!< Peer CS capabilities to be cached. */
} rtk_bt_le_cs_conn_caps_param_t;

/**
 * @struct    rtk_bt_le_cs_conn_caps_v2_param_t
 * @brief     Message used to carry the cached remote CS capabilities (v2 command).
 */
typedef struct {
	uint16_t conn_handle;           /*!< Connection handle of the ACL connection.
                                     *   Range: 0x0000 to 0x0EFF. */
	rtk_bt_le_cs_caps_v2_t caps;    /*!< Peer CS capabilities to be cached. */
} rtk_bt_le_cs_conn_caps_v2_param_t;

/**
 * @struct    rtk_bt_le_cs_remove_config_param_t
 * @brief     Message used to carry the CS configuration ID to remove.
 */
typedef struct {
	uint16_t conn_handle;    /*!< Connection handle of the ACL connection.
                              *   Range: 0x0000 to 0x0EFF. */
	uint8_t  config_id;      /*!< Config id of the CS configuration to remove.
                              *   Range: 0x00 to 0x03. */
} rtk_bt_le_cs_remove_config_param_t;

/**
 * @struct    rtk_bt_le_cs_proc_enable_param_t
 * @brief     Message used to carry the CS procedures enable or disable request.
 */
typedef struct {
	uint16_t conn_handle;    /*!< Connection handle of the ACL connection.
                              *   Range: 0x0000 to 0x0EFF. */
	uint8_t  config_id;      /*!< ID of the CS configuration to enable or disable.
                              *   Range: 0x00 to 0x03. */
	uint8_t  enable;         /*!< CS procedures control.
                              *   0: disable.
                              *   1: enable. */
} rtk_bt_le_cs_proc_enable_param_t;

/**
 * @struct    rtk_bt_le_cs_write_fae_param_t
 * @brief     Message used to carry the cached remote FAE table.
 */
typedef struct {
	uint16_t conn_handle;                              /*!< Connection handle of the ACL connection.
                                                        *   Range: 0x0000 to 0x0EFF. */
	int8_t   fae_table[RTK_BT_LE_CS_FAE_TABLE_LEN];    /*!< Per-channel mode-0 FAE table to be cached,
                                                        *   RTK_BT_LE_CS_FAE_TABLE_LEN bytes. */
} rtk_bt_le_cs_write_fae_param_t;

/**
 * @struct    rtk_bt_le_cs_cb_register_param_t
 * @brief     Message used to carry the callback function pointer of a CS callback registration.
 * @note      The callback pointer is passed as an integer to avoid a cross layer type dependency.
 */
typedef struct {
	uint32_t cb_addr;    /*!< Address of the callback function to register.
                          *   0 unregisters the callback. */
} rtk_bt_le_cs_cb_register_param_t;

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
/**
 * @typedef   rtk_bt_le_cs_test_tone_ext_t
 * @brief     Tone extension option used by the override of T_PM_Tone_Ext in a CS test.
 */
typedef enum {
	RTK_BT_LE_CS_TEST_TONE_EXT_NONE           = 0x00,    /*!< Initiator and reflector tones sent without tone extension. */
	RTK_BT_LE_CS_TEST_TONE_EXT_INITIATOR_ONLY = 0x01,    /*!< Initiator tone sent with extension, reflector tone sent without extension. */
	RTK_BT_LE_CS_TEST_TONE_EXT_REFLECTOR_ONLY = 0x02,    /*!< Initiator tone sent without extension, reflector tone sent with extension. */
	RTK_BT_LE_CS_TEST_TONE_EXT_BOTH           = 0x03,    /*!< Initiator and reflector tones sent with extension. */
	RTK_BT_LE_CS_TEST_TONE_EXT_REPETITIVE     = 0x04,    /*!< Loop through 0x00 to 0x03. Applicable for mode-2 and mode-3 steps only. */
} rtk_bt_le_cs_test_tone_ext_t;

/**
 * @typedef   rtk_bt_le_cs_test_ss_marker_value_t
 * @brief     Sounding sequence marker value used by the override of SS_Marker_Value in a CS test.
 */
typedef enum {
	RTK_BT_LE_CS_TEST_SS_MARKER_VAL_0011 = 0x00,    /*!< Use pattern '0011' (in transmission order) as the sounding sequence marker. */
	RTK_BT_LE_CS_TEST_SS_MARKER_VAL_1100 = 0x01,    /*!< Use pattern '1100' (in transmission order) as the sounding sequence marker. */
	RTK_BT_LE_CS_TEST_SS_MARKER_VAL_LOOP = 0x02,    /*!< Loop through pattern '0011' and '1100' (in transmission order). */
} rtk_bt_le_cs_test_ss_marker_value_t;

/**
 * @typedef   rtk_bt_le_cs_test_payload_pattern_t
 * @brief     CS_SYNC payload pattern used by the override of CS_SYNC_Payload_Pattern in a CS test.
 */
typedef enum {
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_PRBS9 = 0x00,       /*!< PRBS9 sequence '11111111100000111101...' (in transmission order). */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_11110000 = 0x01,    /*!< Repeated '11110000' (in transmission order) sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_10101010 = 0x02,    /*!< Repeated '10101010' (in transmission order) sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_PRBS15 = 0x03,      /*!< PRBS15 sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_11111111 = 0x04,    /*!< Repeated '11111111' (in transmission order) sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_00000000 = 0x05,    /*!< Repeated '00000000' (in transmission order) sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_00001111 = 0x06,    /*!< Repeated '00001111' (in transmission order) sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_01010101 = 0x07,    /*!< Repeated '01010101' (in transmission order) sequence. */
	RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_USER = 0x80,        /*!< Use the user payload provided in ov8_cs_sync_user_payload. */
} rtk_bt_le_cs_test_payload_pattern_t;

/**
 * @struct    rtk_bt_le_cs_test_param_t
 * @brief     Bluetooth LE Channel Sounding test parameter definition.
 * @note      The override fields are effective only when the matching bit of override_config is
 *            set. See Bluetooth Core Specification Vol 4, Part E, Section 7.8.142.
 */
typedef struct {
	rtk_bt_le_cs_main_mode_t main_mode;                                  /*!< CS main mode.
                                                                          *   Range: 0x01 to 0x03 (Mode-1 to Mode-3).
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_sub_mode_t sub_mode;                                    /*!< CS sub mode.
                                                                          *   Range: 0x01 to 0x03 (Mode-1 to Mode-3).
                                                                          *   0xFF: Unused.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  main_mode_repetition;                                       /*!< Number of main mode steps taken from the end of the last CS subevent to be repeated
                                                                          *   at the beginning of the current CS subevent, directly after the last mode-0 step of that event.
                                                                          *   Range: 0x00 to 0x03.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  mode_0_steps;                                               /*!< Number of mode-0 steps to be included at the beginning of each test CS subevent.
                                                                          *   Range: 0x01 to 0x03.
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_role_t role;                                            /*!< CS role of the local Controller.
                                                                          *   Range: 0x00 (initiator) to 0x01 (reflector).
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_rtt_type_t rtt_type;                                    /*!< RTT type and payload length used during the CS procedure.
                                                                          *   Range: 0x00 to 0x06.
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_sync_phy_t cs_sync_phy;                                 /*!< PHY used for CS_SYNC exchanges.
                                                                          *   Range: 0x01 to 0x03 (LE 1M, LE 2M, LE 2M 2BT).
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_test_antenna_selection_t cs_sync_antenna_selection;     /*!< Antenna identifier used for CS_SYNC packets, including mode-0 packets.
                                                                          *   Range: 0x01 to 0x04.
                                                                          *   All other values: Reserved for future use. */
	uint32_t subevent_len;                                               /*!< Maximum length of a CS subevent.
                                                                          *   Range: 1250 to 3999999.
                                                                          *   Units: us. */
	uint16_t subevent_interval;                                          /*!< Gap between the start of two consecutive CS subevents.
                                                                          *   0x0000: Single CS subevent.
                                                                          *   Range: 0x0002 to 0xFFFF, shall be greater than or equal to subevent_len plus
                                                                          *   @ref RTK_BT_LE_CS_T_MES_US.
                                                                          *   Units: 0.625 ms. Ignored if max_num_subevents is 0x00. */
	uint8_t  max_num_subevents;                                          /*!< Maximum number of subevents in the procedure.
                                                                          *   0x00: No restriction.
                                                                          *   Range: 0x01 to 0x20.
                                                                          *   All other values: Reserved for future use. */
	int8_t   transmit_power_level;                                       /*!< Transmit power level used for the CS procedure.
                                                                          *   Range: -127 to +20 dBm, the nearest supported level is used.
                                                                          *   0x7E: Minimum transmit power.
                                                                          *   0x7F: Maximum transmit power.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  t_ip1_time;                                                 /*!< Interlude time between CS_SYNC packets used in mode-0 and mode-1 steps.
                                                                          *   Range: 0x0A, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50 or 0x91.
                                                                          *   Units: us.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  t_ip2_time;                                                 /*!< Interlude time between CS tones.
                                                                          *   Range: 0x0A, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50 or 0x91.
                                                                          *   Units: us.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  t_fcs_time;                                                 /*!< Time for frequency changes.
                                                                          *   Range: 0x0F, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x64, 0x78 or 0x96.
                                                                          *   Units: us.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  t_pm_time;                                                  /*!< Phase measurement period of the CS tones.
                                                                          *   Range: 0x0A, 0x14 or 0x28.
                                                                          *   Units: us.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  t_sw_time;                                                  /*!< Antenna switch period of the CS tones.
                                                                          *   Range: 0x00, 0x01, 0x02, 0x04 or 0x0A.
                                                                          *   Units: us.
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_tone_antenna_config_t tone_antenna_config_selection;    /*!< Antenna configuration index (ACI) used during antenna switching in the tone phases.
                                                                          *   Range: 0x00 to 0x07.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  cs_enhancements_1;                                          /*!< CS enhancements 1 bitfield.
                                                                          *   Bit 0: IPT enabled in the CS reflector. If IPT is enabled, t_ip2_time and t_sw_time indicate the time durations used in CS steps.
                                                                          *   All other bits: Reserved for future use, shall be set to 0. */
	rtk_bt_le_cs_snr_control_t snr_control_initiator;                    /*!< SNR control adjustment for CS_SYNC transmissions of the initiator.
                                                                          *   Range: 0x00 to 0x04 (18 dB to 30 dB in 3 dB steps).
                                                                          *   0xFF: SNR control is not applied.
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_snr_control_t snr_control_reflector;                    /*!< SNR control adjustment for CS_SYNC transmissions of the reflector.
                                                                          *   Range: 0x00 to 0x04 (18 dB to 30 dB in 3 dB steps).
                                                                          *   0xFF: SNR control is not applied.
                                                                          *   All other values: Reserved for future use. */
	uint16_t drbg_nonce;                                                 /*!< Octets 14 and 15 of the initial value of the DRBG nonce.
                                                                          *   Range: 0x0000 to 0xFFFF. */
	uint8_t  channel_map_repetition;                                     /*!< Number of times the channel map (or the override channel list) is cycled through for
                                                                          *   non-mode-0 steps within a CS procedure.
                                                                          *   Range: 0x01 to 0xFF.
                                                                          *   0x00: Reserved for future use. */

	/* ---- Override section, effective only when the matching override_config bit is 1.
	 * The override items are expanded one by one instead of being expressed as a raw payload
	 * pointer, because the host side override_config_N fields are named structures and cannot
	 * be represented by one contiguous byte array. */
	uint16_t override_config;                                            /*!< Override bitmap, indicates which CS parameters are determined by the override fields.
                                                                          *   Bit 0: Channel sequence determined by ov0.set (bit set) or ov0.not_set (bit clear).
                                                                          *   Bit 2: Main_Mode_Steps (ov2), may only be set if sub_mode is not Unused.
                                                                          *   Bit 3: T_PM_Tone_Ext (ov3).
                                                                          *   Bit 4: Antenna_Path_Permutation_Index (ov4).
                                                                          *   Bit 5: CS_SYNC_AA_Initiator and CS_SYNC_AA_Reflector (ov5).
                                                                          *   Bit 6: SS_Marker1_Position and SS_Marker2_Position (ov6).
                                                                          *   Bit 7: SS_Marker_Value (ov7).
                                                                          *   Bit 8: CS_SYNC_Payload_Pattern and CS_SYNC_User_Payload (ov8).
                                                                          *   Bit 10: Replace the procedure with the Stable Phase test, no override field is used.
                                                                          *   Bit 1, bit 9 and all other bits: Reserved for future use, shall be set to 0. */

	/* Bit 0: channel override. Bit 0 set to 1 applies the "set" fields, 0 applies the "not_set" fields.
	 * Only one of them is used at a time, so they share the same storage. */
	union {
		struct {
			uint8_t num_channels;                                        /*!< Override_Config bit 0: Number of channels used in the pattern.
                                                                          *   Range: 0x01 to 0x48.
                                                                          *   All other values: Reserved for future use. */
			uint8_t channels[RTK_BT_LE_CS_MAX_OVERRIDE_CHANNELS];        /*!< List of channels used in the pattern, for both mode-0 and non-mode-0 steps.
                                                                          *   Only the first num_channels entries are read. */
		} set;                                                           /*!< Override_Config bit 0. */
		struct {
			uint8_t channel_map[RTK_BT_LE_CS_CHMAP_LEN];                 /*!< Channel map indicating the channels used and unused in the CS procedure, RTK_BT_LE_CS_CHMAP_LEN bytes.
                                                                          *   Every channel is represented by one bit positioned according to the CS channel index.
                                                                          *   The format is identical to the ChM field of LL_CS_CONFIG_REQ. */
			rtk_bt_le_cs_chsel_type_t channel_selection_type;            /*!< Channel selection algorithm.
                                                                          *   Range: 0x00 (#3b) to 0x01 (#3c).
                                                                          *   All other values: Reserved for future use. */
			rtk_bt_le_cs_ch3c_shape_t ch3c_shape;                        /*!< Channel sequence shape of Channel Selection Algorithm #3c.
                                                                          *   Range: 0x00 (hat shape) to 0x01 (X shape), ignored unless channel_selection_type is 0x01.
                                                                          *   All other values: Reserved for future use. */
			uint8_t ch3c_jump;                                           /*!< CSChannelJump value of Channel Selection Algorithm #3c.
                                                                          *   Range: 0x02 to 0x08, ignored unless channel_selection_type is 0x01.
                                                                          *   All other values: Reserved for future use. */
		} not_set;                                                       /*!< Override_Config bit 0. */
	} ov0;

	uint8_t  ov2_main_mode_steps;                                        /*!< Override_Config bit 2: Number of main mode steps executed before a submode step.
                                                                          *   Range: 0x01 to 0xFF, the bit may only be set if sub_mode is not Unused.
                                                                          *   0x00: Reserved for future use. */
	rtk_bt_le_cs_test_tone_ext_t
	ov3_t_pm_tone_ext;                      /*!< Override_Config bit 3: Whether a physical transmission is present in the CS tone extension slot.
                                                                          *   Range: 0x00 to 0x04, 0x04 is applicable for mode-2 and mode-3 steps only.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  ov4_tone_antenna_permutation;                               /*!< Override_Config bit 4: Antenna path permutation index used during the tone phases.
                                                                          *   Range: 0x00 to 0x17.
                                                                          *   0xFF: Loop through all valid antenna path permutation indices starting from the lowest index.
                                                                          *   All other values: Reserved for future use. */
	uint32_t ov5_cs_sync_aa_initiator;                                   /*!< Override_Config bit 5: Access address used for CS_SYNC packets sent by the initiator.
                                                                          *   Range: 0x00000000 to 0xFFFFFFFF. */
	uint32_t ov5_cs_sync_aa_reflector;                                   /*!< Override_Config bit 5: Access address used for CS_SYNC packets sent by the reflector.
                                                                          *   Range: 0x00000000 to 0xFFFFFFFF. */
	uint8_t  ov6_ss_marker1_position;                                    /*!< Override_Config bit 6: Bit number where the first marker of the sounding sequence starts.
                                                                          *   Range: 0 to 63.
                                                                          *   The bit number shall br between 0 to 28 if rtt_type indicates a 32-bit sounding sequence.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  ov6_ss_marker2_position;                                    /*!< Override_Config bit 6: Bit number where the second marker of the sounding sequence starts.
                                                                          *   Range: 67 to 92.
                                                                          *   The bit number shall br between 67 to 92 is required if rtt_type indicates a 96-bit sounding sequence.
                                                                          *   0xFF: Sounding sequence or second marker is not present.
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_test_ss_marker_value_t ov7_ss_marker_value;             /*!< Override_Config bit 7: Value of the sounding sequence marker.
                                                                          *   Range: 0x00 to 0x02.
                                                                          *   All other values: Reserved for future use. */
	rtk_bt_le_cs_test_payload_pattern_t ov8_cs_sync_payload_pattern;     /*!< Override_Config bit 8: Payload pattern of the CS_SYNC packets.
                                                                          *   Range: 0x00 to 0x07.
                                                                          *   0x80: Use ov8_cs_sync_user_payload.
                                                                          *   All other values: Reserved for future use. */
	uint8_t  ov8_cs_sync_user_payload[16];                               /*!< Override_Config bit 8: Payload for CS_SYNC packets.
                                                                          *   Valid only when ov8_cs_sync_payload_pattern is 0x80, otherwise it shall be all zeros. */
} rtk_bt_le_cs_test_param_t;
#endif /* RTK_BLE_CS_TEST_SUPPORT */

/********************************* Callback definition *********************************/
/**
 * @typedef   rtk_bt_le_cs_subevent_cb_t
 * @brief     Bluetooth LE Channel Sounding subevent result callback definition.
 * @param[in] p_result: Pointer to the parsed CS subevent result.
 *                      The step data it references is only valid inside the callback.
 */
typedef void (*rtk_bt_le_cs_subevent_cb_t)(rtk_bt_le_cs_subevent_result_t *p_result);

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
/**
 * @typedef   rtk_bt_le_cs_test_end_cb_t
 * @brief     Bluetooth LE Channel Sounding test end callback definition.
 */
typedef void (*rtk_bt_le_cs_test_end_cb_t)(void);
#endif

/********************************* Functions Declaration *******************************/
/**
 * @defgroup  bt_le_cs BT LE CS APIs
 * @brief     BT LE Channel Sounding related function APIs.
 * @ingroup   BT_APIs
 * @{
 */

/**
 * @brief     Register the callback that reports CS subevent results. The callback is invoked for
 *            every CS subevent result reported by the controller while CS procedures are enabled.
 * @param[in] cb: Callback invoked for every CS subevent result.
 *                Passing NULL unregisters the callback.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - The step data referenced by p_result is only valid inside the callback. Copy it if it must be kept.
 */
uint16_t rtk_bt_le_cs_subevent_cb_register(rtk_bt_le_cs_subevent_cb_t cb);

/**
 * @brief     Read the CS capabilities supported by the local controller with the v1 command.
 * @param[out] p_caps: Output buffer for the local CS capabilities.
 *                     Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - A v2 controller also supports the v1 command, but the fields that only exist in v2 are not reported.
 *              Use @ref rtk_bt_le_cs_read_local_caps_v2 to get them.
 */
uint16_t rtk_bt_le_cs_read_local_caps(rtk_bt_le_cs_caps_t *p_caps);

/**
 * @brief     Read the CS capabilities supported by the local controller with the v2 command.
 * @param[out] p_caps: Output buffer for the local CS capabilities.
 *                     Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - Returns @ref RTK_BT_ERR_LOWER_STACK_API if the controller does not support the v2 command,
 *              use @ref rtk_bt_le_cs_read_local_caps instead.
 */
uint16_t rtk_bt_le_cs_read_local_caps_v2(rtk_bt_le_cs_caps_v2_t *p_caps);

/**
 * @brief     Read the CS capabilities supported by the peer device. This starts a CS Capabilities Exchange
 *            procedure with the peer controller.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 *                         Range: 0x0000 to 0x0EFF.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_IND or @ref RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_V2_IND.
 *            - The same HCI command is used for both versions. Which event is reported depends on whether the
 *              controller supports the v2 event, so an application shall handle both events.
 */
uint16_t rtk_bt_le_cs_read_remote_caps(uint16_t conn_handle);

/**
 * @brief     Write the cached copy of the CS capabilities supported by the peer device, which skips
 *            the CS Capabilities Exchange procedure.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 *                         Range: 0x0000 to 0x0EFF.
 * @param[in] p_caps: Cached peer CS capabilities.
 *                    Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - @ref RTK_BT_ERR_PARAM_INVALID is returned if a field is outside the range described in
 *              @ref rtk_bt_le_cs_caps_t, if roles_supported is 0, or if a reserved bit is set.
 *            - Bit 5 of subfeatures_supported and bit 3 to bit 5 of rtt_capability shall only be set when the v2 command
 *              is used, so they are rejected here with @ref RTK_BT_ERR_PARAM_INVALID. Use
 *              @ref rtk_bt_le_cs_write_cached_remote_caps_v2 instead.
 *            - @ref RTK_BT_ERR_NO_CONNECTION is returned if conn_handle does not identify an LE connection.
 */
uint16_t rtk_bt_le_cs_write_cached_remote_caps(uint16_t conn_handle, const rtk_bt_le_cs_caps_t *p_caps);

/**
 * @brief     Write the cached copy of the CS capabilities supported by the peer device with the v2 command,
 *            which skips the CS Capabilities Exchange procedure.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 *                         Range: 0x0000 to 0x0EFF.
 * @param[in] p_caps: Cached peer CS capabilities.
 *                    Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - @ref RTK_BT_ERR_PARAM_INVALID is returned if a field is outside the range described in
 *              @ref rtk_bt_le_cs_caps_t and @ref rtk_bt_le_cs_caps_v2_t, if roles_supported is 0, or if a reserved
 *              bit is set.
 *            - rtt_2m_*_n shall be 0 if bit 5 of subfeatures_supported is 0, and bit 3 to bit 5 of rtt_capability
 *              shall be 0 if the matching rtt_2m_*_n is 0, otherwise @ref RTK_BT_ERR_PARAM_INVALID is returned.
 *            - @ref RTK_BT_ERR_LOWER_STACK_API is returned if the controller does not support the v2 command,
 *              use @ref rtk_bt_le_cs_write_cached_remote_caps instead.
 *            - @ref RTK_BT_ERR_NO_CONNECTION is returned if conn_handle does not identify an LE connection.
 */
uint16_t rtk_bt_le_cs_write_cached_remote_caps_v2(uint16_t conn_handle, const rtk_bt_le_cs_caps_v2_t *p_caps);

/**
 * @brief     Enable CS security for the given connection, which starts a CS Security Start procedure
 *            with the peer controller.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 *                         Range: 0x0000 to 0x0EFF.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - The ACL connection shall already be encrypted before this API is called.
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_SECURITY_ENABLE_IND.
 */
uint16_t rtk_bt_le_cs_security_enable(uint16_t conn_handle);

/**
 * @brief     Set the CS default settings used by the local controller, including the CS roles it is
 *            allowed to take and the maximum transmit power.
 * @param[in] p_settings: Default CS settings.
 *                        Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_le_cs_set_default_settings(const rtk_bt_le_cs_set_default_settings_param_t *p_settings);

/**
 * @brief     Create a CS configuration. This starts a CS Configuration procedure to negotiate the
 *            configuration with the peer controller.
 * @param[in] p_config: CS configuration parameter.
 *                      Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_CONFIG_COMPLETE_IND.
 */
uint16_t rtk_bt_le_cs_create_config(rtk_bt_le_cs_create_config_param_t *p_config);

/**
 * @brief     Remove a CS configuration previously created on the given connection.
 * @param[in] rm_config: Connection handle and CS configuration ID to remove.
 *                       Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_CONFIG_COMPLETE_IND.
 */
uint16_t rtk_bt_le_cs_remove_config(rtk_bt_le_cs_remove_config_param_t *rm_config);

/**
 * @brief     Set the CS channel classification used by the local controller. The new classification
 *            applies to all subsequent CS procedures on all connections of the local device.
 * @param[in] p_channel_classification: 10-octet channel classification bitmap.
 *                                      Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_le_cs_set_channel_classification(const uint8_t *p_channel_classification);

/**
 * @brief     Set the parameters used by the local controller to schedule CS procedures for the given
 *            configuration.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 *                         Range: 0x0000 to 0x0EFF.
 * @param[in] p_params: CS procedure parameter.
 *                      Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_le_cs_set_procedure_parameters(const rtk_bt_le_cs_proc_params_t *p_params);

/**
 * @brief     Enable or disable CS procedures for the given configuration. Enabling starts a CS Start
 *            procedure with the peer controller.
 * @param[in] param: Connection handle, configuration ID and the state to apply.
 *                   Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_PROC_ENABLE_COMPLETE_IND.
 */
uint16_t rtk_bt_le_cs_procedure_enable(rtk_bt_le_cs_proc_enable_param_t *param);

/**
 * @brief     Read the per-channel mode-0 frequency actuation error (FAE) table of the peer device.
 *            This starts a CS Mode-0 FAE Table Request procedure.
 * @param[in] conn_handle: Connection handle of the ACL connection.
 *                         Range: 0x0000 to 0x0EFF.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_READ_REMOTE_FAE_IND.
 */
uint16_t rtk_bt_le_cs_read_remote_fae(uint16_t conn_handle);

/**
 * @brief     Write the cached copy of the peer FAE table, which skips the CS Mode-0 FAE Table Request
 *            procedure.
 * @param[in] param: Connection handle and the cached peer FAE table (one octet per CS channel,
 *                   RTK_BT_LE_CS_FAE_TABLE_LEN bytes).
 *                   Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_le_cs_write_cached_remote_fae(rtk_bt_le_cs_write_fae_param_t *param);

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
/**
 * @brief     Register the callback that reports CS test end results.
 * @param[in] cb: Callback invoked when a CS test ends.
 *                Passing NULL unregisters the callback.
 * @return
 *            - @ref rtk_bt_err_common
 */
uint16_t rtk_bt_le_cs_test_end_cb_register(rtk_bt_le_cs_test_end_cb_t cb);

/**
 * @brief     Start a CS test. This API is intended for RF certification and PTS testing only.
 * @param[in] p_param: CS test parameter.
 *                     Must not be NULL.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the test. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_TEST_END_IND.
 */
uint16_t rtk_bt_le_cs_start_test(const rtk_bt_le_cs_test_param_t *p_param);

/**
 * @brief     Stop the ongoing CS test.
 * @return
 *            - @ref rtk_bt_err_common
 * @note
 *            - This API only starts the procedure. The result is reported by event
 *              @ref RTK_BT_LE_CS_EVT_TEST_END_IND.
 */
uint16_t rtk_bt_le_cs_stop_test(void);
#endif /* RTK_BLE_CS_TEST_SUPPORT */

/**
 * @}
 */

#endif /* RTK_BLE_6_0_CS_SUPPORT */

#ifdef __cplusplus
}
#endif

#endif /* __RTK_BT_LE_CS_H__ */
