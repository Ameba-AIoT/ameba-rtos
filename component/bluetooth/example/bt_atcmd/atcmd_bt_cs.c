/*
 *******************************************************************************
 * Copyright(c) 2025, Realtek Semiconductor Corporation. All rights reserved.
 *******************************************************************************
 */

/**
 * @file      atcmd_bt_cs.c
 * @brief     Channel Sounding sub-commands of AT+BLEGAP=cs,....
 *
 * The commands are attached to AT+BLEGAP and dispatched through a secondary table, e.g.:
 *   AT+BLEGAP=cs,cs_local_caps
 *   AT+BLEGAP=cs,cs_local_caps_v2
 *   AT+BLEGAP=cs,cs_remote_caps,<conn>
 *   AT+BLEGAP=cs,cs_wr_caps,<conn>,<num_cfg>,<max_proc>,<num_ant>,<max_paths>,<roles>[,...]
 *   AT+BLEGAP=cs,cs_wr_fae,<conn>[,<fae_hex>]
 *   AT+BLEGAP=cs,cs_cfg,<conn>,<context>,<id>,<main>,<sub>,<role>,<rtt>,<phy>[,<mode0>[,<chmap>]]
 *
 * Note: atcmd_bt_excute() strips the command name itself before calling a handler, so inside
 * a handler argv[0] is the first argument and argc is the number of arguments.
 */

#include <string.h>
#include <basic_types.h>
#include <bt_api_config.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT

#include <bt_debug.h>
#include <rtk_bt_def.h>
#include <rtk_bt_common.h>
#include <rtk_bt_le_cs.h>
#include "atcmd_bt_impl.h"
#include "bt_utils.h"

/* Default cached remote capabilities, the same values as the upstream Zephyr shell command
 * write_cached_remote_supported_capabilities. T_PM and the IPT subfeature are not set upstream either, so they are 0. */
static const rtk_bt_le_cs_caps_t default_caps = {
	.num_config_supported = 1,
	.max_consecutive_procedures = 0,
	.num_antennas_supported = 1,
	.max_antenna_paths = 1,
	.roles_supported = 0x03,                /* initiator and reflector */
	.modes_supported = 0x01,                /* mode-3 */
	.rtt_capability = 0x07,                 /* AA-only, sounding and random sequence all meet 10 ns */
	.rtt_aa_only_n = 5,
	.rtt_sounding_n = 6,
	.rtt_random_sequence_n = 7,
	.nadm_sounding_capability = 0x01,       /* phase-based */
	.nadm_random_capability = 0x01,         /* phase-based */
	.cs_sync_phys_supported = 0x06,         /* LE 2M and LE 2M 2BT */
	.subfeatures_supported = 0x0006,        /* no TX FAE, channel selection #3c */
	.t_ip1_times_supported = 0x0001,        /* 10 us */
	.t_ip2_times_supported = 0x0001,        /* 10 us */
	.t_fcs_times_supported = 0x0080,        /* 100 us */
	.t_sw_time_supported = 0x04,
	.tx_snr_capability = 0x01,              /* 18 dB */
};

static rtk_bt_le_cs_config_t default_config = {
	.id = 0,
	.main_mode = RTK_BT_LE_CS_MAIN_MODE_2,
	.sub_mode = RTK_BT_LE_CS_SUB_MODE_1,
	.min_main_mode_steps = 2,
	.max_main_mode_steps = 10,
	.main_mode_repetition = 0,
	.mode_0_steps = 1,
	.role = RTK_BT_LE_CS_ROLE_INITIATOR,
	.rtt_type = RTK_BT_LE_CS_RTT_TYPE_AA_ONLY,
	.cs_sync_phy = RTK_BT_LE_CS_SYNC_PHY_1M,
	.channel_map_repetition = 1,
	.channel_selection_type = RTK_BT_LE_CS_CHSEL_TYPE_3B,
	.ch3c_shape = RTK_BT_LE_CS_CH3C_SHAPE_HAT,
	.ch3c_jump = 0,
	.cs_enhancements_1 = 0,
};

static rtk_bt_le_cs_proc_params_t default_proc_param = {
	.config_id = 0,
	.max_procedure_len = 0xffff,
	.min_procedure_interval = 100,
	.max_procedure_interval = 100,
	.max_procedure_count = 0,
	/* Use a relatively large subevent_len to make sure the CS procedure
	    * will terminate due to running out of unused channels in the channel map
	    * (and channel map repetitions) in the first CS subevent of the CS procedure.
	    * This will limit the number of CS subevents per CS procedure to 1, which is
	    * required by the design of the sample.
	    */
	.min_subevent_len = 50000,
	.max_subevent_len = 50000,
	.tone_antenna_config_selection = RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A1_B1,
	.phy = RTK_BT_LE_CS_PROCEDURE_PHY_1M,
	.tx_power_delta = 0x80,
	.preferred_peer_antenna = 0x01,     /* bit 0: antenna 1 */
	.snr_control_initiator = RTK_BT_LE_CS_SNR_CONTROL_NOT_USED,
	.snr_control_reflector = RTK_BT_LE_CS_SNR_CONTROL_NOT_USED,
};

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
/* Default CS test parameters, based on the values used by the Zephyr channel_sounding
 * sample (samples/bluetooth/channel_sounding/include/cs_test_params.h).
 * The fields driven by the AT command arguments (role, main mode, sub mode, subevent
 * length, max number of subevents) are left out and filled in by the handler. */
static rtk_bt_le_cs_test_param_t default_cs_test_param = {
	.main_mode_repetition = 1,
	.mode_0_steps = 3,
	.rtt_type = RTK_BT_LE_CS_RTT_TYPE_AA_ONLY,
	.cs_sync_phy = RTK_BT_LE_CS_SYNC_PHY_1M,
	.cs_sync_antenna_selection = RTK_BT_LE_CS_TEST_ANTENNA_SEL_ONE,
	.subevent_len = 5000,
	.subevent_interval = 0,
	.max_num_subevents = 1,
	.transmit_power_level = 0x7F,       /* maximum transmit power */
	.t_ip1_time = 145,
	.t_ip2_time = 145,
	.t_fcs_time = 150,
	.t_pm_time = 40,
	.t_sw_time = 0,
	.tone_antenna_config_selection = RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A1_B1,
	.snr_control_initiator = RTK_BT_LE_CS_SNR_CONTROL_NOT_USED,
	.snr_control_reflector = RTK_BT_LE_CS_SNR_CONTROL_NOT_USED,
	.drbg_nonce = 0x1234,
	.channel_map_repetition = 1,
	/* Bit 2: override the main mode steps. Bit 5: override the CS_SYNC access address. */
	.override_config = 0x0024,
	.ov0 = {
		.not_set = {
			/* Enable CS channel 40 to 74. */
			.channel_map = { 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x07 },
			.channel_selection_type = RTK_BT_LE_CS_CHSEL_TYPE_3B,
			.ch3c_shape = RTK_BT_LE_CS_CH3C_SHAPE_HAT,
			.ch3c_jump = 2,
		},
	},
	.ov2_main_mode_steps = 8,
	.ov5_cs_sync_aa_initiator = 0x4D7B8A2F,
	.ov5_cs_sync_aa_reflector = 0x96F93DB1,
};
#endif
/* ============================ Utilities ============================ */

/* Default channel map: enable CS channel 0 to 78 except the ones reserved by the
 * specification. Channels 0, 1, 23, 24, 25, 77 and 78 shall be set to 0, see
 * Vol 4 Part E 7.8.137 Channel_Map and 7.8.139 Channel_Classification. */
static void cs_default_chmap(uint8_t map[RTK_BT_LE_CS_CHMAP_LEN])
{
	int i;

	memset(map, 0, RTK_BT_LE_CS_CHMAP_LEN);
	for (i = 0; i <= 78; i++) {
		if (i == 0 || i == 1 || i == 23 || i == 24 || i == 25 || i == 77 || i == 78) {
			continue;
		}
		map[i >> 3] |= (uint8_t)(1u << (i & 7));
	}
}

/* ============================ Parameter trace ============================ */
/* TEST(CS): log the arguments exactly as typed, one line per command, with the parameter names
 * used by the CS AT command test plan (bt_cs_atcmd_test_plan.txt). This is the AT layer of the
 * plan: it can be compared with [CSAPI] (rtk_bt_le_cs.c) and CS-HCI (vhci_if_sdn.c).
 * Set to 0 after the test. */
#if 1
/* Argument names, one NULL terminated list per sub-command, in the order of the arguments. */
static const char *const cs_n_none[] = {NULL};
static const char *const cs_n_conn[] = {"conn_handle", NULL};
static const char *const cs_n_caps[] = {
	"conn_handle", "num_cfg", "max_proc", "num_ant", "max_paths", "roles", "modes", "rtt_cap",
	"rtt_aa_n", "rtt_snd_n", "rtt_rnd_n", "nadm_snd", "nadm_rnd", "sync_phys", "subfeat",
	"t_ip1", "t_ip2", "t_fcs", "t_pm", "t_sw", "tx_snr", NULL
};
static const char *const cs_n_caps_v2[] = {
	"conn_handle", "num_cfg", "max_proc", "num_ant", "max_paths", "roles", "modes", "rtt_cap",
	"rtt_aa_n", "rtt_snd_n", "rtt_rnd_n", "nadm_snd", "nadm_rnd", "sync_phys", "subfeat",
	"t_ip1", "t_ip2", "t_fcs", "t_pm", "t_sw", "tx_snr",
	"t_ip2_ipt", "t_sw_ipt", "rtt2m_aa_n", "rtt2m_snd_n", "rtt2m_rnd_n", NULL
};
static const char *const cs_n_def_settings[] = {"conn_handle", "role", "ant", "power", NULL};
static const char *const cs_n_cfg[] = {
	"conn_handle", "context", "id", "main", "sub", "role", "rtt", "phy", "mode0", "chmap", NULL
};
static const char *const cs_n_rmcfg[] = {"conn_handle", "id", NULL};
static const char *const cs_n_chmap[] = {"chmap", NULL};
static const char *const cs_n_proc_params[] = {
	"conn_handle", "cfgid", "max_len", "min_int", "max_int", "max_cnt", "min_sub", "max_sub",
	"aci", "phy", "tx_delta", "ant", "snr_init", "snr_refl", NULL
};
static const char *const cs_n_proc_enable[] = {"conn_handle", "cfgid", "on", NULL};
static const char *const cs_n_wr_fae[] = {"conn_handle", "fae_hex", NULL};

static void cs_at_trace(const char *sub, const char *const *names, int argc, char **argv)
{
	/* Long commands (cs_wr_caps with 21 or 26 arguments) do not fit in one line, the list is
	 * continued on a second line with the same sub-command tag. */
	char line[192];
	int i = 0;
	uint16_t n, need;

	n = (uint16_t)DiagSnPrintf(line, sizeof(line), "[ATCS] %s: argc=%d", sub, argc);
	while ((i < argc) && names[i]) {
		need = (uint16_t)(strlen(names[i]) + strlen(argv[i]) + 3);
		if ((uint16_t)(n + need) >= (uint16_t)sizeof(line)) {
			BT_LOGA("%s\r\n", line);
			n = (uint16_t)DiagSnPrintf(line, sizeof(line), "[ATCS] %s: (cont)", sub);
		}
		n += (uint16_t)DiagSnPrintf(line + n, (uint16_t)sizeof(line) - n, " %s=%s", names[i], argv[i]);
		i++;
	}
	if (i < argc) {
		if ((uint16_t)(n + 26) >= (uint16_t)sizeof(line)) {
			BT_LOGA("%s\r\n", line);
			n = (uint16_t)DiagSnPrintf(line, sizeof(line), "[ATCS] %s: (cont)", sub);
		}
		(void)DiagSnPrintf(line + n, (uint16_t)sizeof(line) - n, " ...(%s%d more args)",
						   names[i] ? "truncated, " : "invalid, ", argc - i);
	}
	BT_LOGA("%s\r\n", line);
}
#endif /* TEST(CS) */

/* ============================ Capability and security ============================ */

/* AT+BLEGAP=cs,cs_local_caps */
static int atcmd_ble_cs_read_local_caps(int argc, char **argv)
{
	rtk_bt_le_cs_caps_t caps = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_local_caps", cs_n_none, argc, argv);

	ret = rtk_bt_le_cs_read_local_caps(&caps);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS read local capabilities fail, err: 0x%x\r\n", ret);
		return -1;
	}

#if 1 /* TEST ONLY (PART 3 of the CS test plan): BT_AT_PRINT is compiled out unless
       * CONFIG_ATCMD_HOST_CONTROL is enabled, so dump the parsed capabilities here to make
       * the event -> host parse -> app value path observable. */
	/* All fields in hex so each value lines up with the HCI payload bytes (16-bit fields
	 * are still little endian on the wire, e.g. bytes "34 12" print as 1234). */
	BT_LOGA("CSAPI-CAPS: %02x %04x %02x %02x %02x %02x %02x %02x %02x %02x %04x %04x %02x %04x %04x %04x %04x %04x %02x %02x\r\n",
			caps.num_config_supported, caps.max_consecutive_procedures,
			caps.num_antennas_supported, caps.max_antenna_paths, caps.roles_supported,
			caps.modes_supported, caps.rtt_capability, caps.rtt_aa_only_n,
			caps.rtt_sounding_n, caps.rtt_random_sequence_n, caps.nadm_sounding_capability,
			caps.nadm_random_capability, caps.cs_sync_phys_supported, caps.subfeatures_supported,
			caps.t_ip1_times_supported, caps.t_ip2_times_supported, caps.t_fcs_times_supported,
			caps.t_pm_times_supported, caps.t_sw_time_supported, caps.tx_snr_capability);
#endif

	BT_AT_PRINT("+BLECS:local-cscaps,%d,%d,%d,%d,0x%02x,0x%02x,0x%02x,%d,%d,%d,0x%04x,0x%04x,0x%02x,0x%04x,0x%04x,0x%04x,0x%04x,0x%04x,0x%02x,0x%02x\r\n",
				caps.num_config_supported,
				caps.max_consecutive_procedures,
				caps.num_antennas_supported,
				caps.max_antenna_paths,
				caps.roles_supported,
				caps.modes_supported,
				caps.rtt_capability,
				caps.rtt_aa_only_n,
				caps.rtt_sounding_n,
				caps.rtt_random_sequence_n,
				caps.nadm_sounding_capability,
				caps.nadm_random_capability,
				caps.cs_sync_phys_supported,
				caps.subfeatures_supported,
				caps.t_ip1_times_supported,
				caps.t_ip2_times_supported,
				caps.t_fcs_times_supported,
				caps.t_pm_times_supported,
				caps.t_sw_time_supported,
				caps.tx_snr_capability);
	return 0;
}

/* AT+BLEGAP=cs,cs_local_caps_v2 */
static int atcmd_ble_cs_read_local_caps_v2(int argc, char **argv)
{
	rtk_bt_le_cs_caps_v2_t caps = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_local_caps_v2", cs_n_none, argc, argv);

	ret = rtk_bt_le_cs_read_local_caps_v2(&caps);
	if (ret != RTK_BT_OK) {
		BT_LOGE("GAP CS read local capabilities v2 fail, err: 0x%x\r\n", ret);
		return -1;
	}

#if 1 /* TEST ONLY (PART 3 of the CS test plan): same as CSAPI-CAPS, for the v2 capability set */
	/* All fields in hex, same convention as CSAPI-CAPS above. */
	BT_LOGA("CSAPI-CAPS-V2: %02x %04x %02x %02x %02x %02x %02x %02x %02x %02x %04x %04x %02x %04x %04x %04x %04x %04x %02x %02x "
			"%04x %02x %02x %02x %02x\r\n",
			caps.v1.num_config_supported, caps.v1.max_consecutive_procedures,
			caps.v1.num_antennas_supported, caps.v1.max_antenna_paths, caps.v1.roles_supported,
			caps.v1.modes_supported, caps.v1.rtt_capability, caps.v1.rtt_aa_only_n,
			caps.v1.rtt_sounding_n, caps.v1.rtt_random_sequence_n, caps.v1.nadm_sounding_capability,
			caps.v1.nadm_random_capability, caps.v1.cs_sync_phys_supported, caps.v1.subfeatures_supported,
			caps.v1.t_ip1_times_supported, caps.v1.t_ip2_times_supported, caps.v1.t_fcs_times_supported,
			caps.v1.t_pm_times_supported, caps.v1.t_sw_time_supported, caps.v1.tx_snr_capability,
			caps.t_ip2_ipt_times_supported, caps.t_sw_ipt_time_supported,
			caps.rtt_2m_aa_only_n, caps.rtt_2m_sounding_n, caps.rtt_2m_random_sequence_n);
#endif

	BT_AT_PRINT("+BLECS:local-cscaps-v2,%d,%d,%d,%d,0x%02x,0x%02x,0x%02x,%d,%d,%d,0x%04x,0x%04x,0x%02x,0x%04x,0x%04x,0x%04x,0x%04x,0x%04x,0x%02x,0x%02x,"
				"0x%04x,0x%02x,%d,%d,%d\r\n",
				caps.v1.num_config_supported,
				caps.v1.max_consecutive_procedures,
				caps.v1.num_antennas_supported,
				caps.v1.max_antenna_paths,
				caps.v1.roles_supported,
				caps.v1.modes_supported,
				caps.v1.rtt_capability,
				caps.v1.rtt_aa_only_n,
				caps.v1.rtt_sounding_n,
				caps.v1.rtt_random_sequence_n,
				caps.v1.nadm_sounding_capability,
				caps.v1.nadm_random_capability,
				caps.v1.cs_sync_phys_supported,
				caps.v1.subfeatures_supported,
				caps.v1.t_ip1_times_supported,
				caps.v1.t_ip2_times_supported,
				caps.v1.t_fcs_times_supported,
				caps.v1.t_pm_times_supported,
				caps.v1.t_sw_time_supported,
				caps.v1.tx_snr_capability,
				caps.t_ip2_ipt_times_supported,
				caps.t_sw_ipt_time_supported,
				caps.rtt_2m_aa_only_n,
				caps.rtt_2m_sounding_n,
				caps.rtt_2m_random_sequence_n);
	return 0;
}

/* AT+BLEGAP=cs,cs_remote_caps,<conn_handle> */
static int atcmd_ble_cs_read_remote_caps(int argc, char **argv)
{
	uint16_t conn_handle = 0;
	uint16_t ret = 0;

	cs_at_trace("cs_remote_caps", cs_n_conn, argc, argv);

	if (argc != 1) {
		BT_LOGE("CS read remote capbility failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}
	conn_handle = str_to_int(argv[0]);

	ret = rtk_bt_le_cs_read_remote_caps(conn_handle);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS read remote capabilities fail, err: 0x%x\r\n", ret);
		return -1;
	}
	/* The result is reported by RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_IND or RTK_BT_LE_GAP_EVT_CS_REMOTE_CAPS_V2_IND. */
	return 0;
}

/* Parse the optional capability arguments shared by the v1 and v2 write commands. argv[0] is the first argument after
 * <conn_handle>, argc counts from there. The remaining fields keep the values of default_caps. Returns the number of
 * arguments consumed. */
static int atcmd_ble_cs_parse_caps(int argc, char **argv, rtk_bt_le_cs_caps_t *caps)
{
	int n = 0;

	memcpy(caps, &default_caps, sizeof(*caps));

	caps->num_config_supported = str_to_int(argv[0]);
	caps->max_consecutive_procedures = str_to_int(argv[1]);
	caps->num_antennas_supported = str_to_int(argv[2]);
	caps->max_antenna_paths = str_to_int(argv[3]);
	caps->roles_supported = str_to_int(argv[4]);
	n = 5;

	if (argc >= 10) {
		caps->modes_supported = str_to_int(argv[5]);
		caps->rtt_capability = str_to_int(argv[6]);
		caps->rtt_aa_only_n = str_to_int(argv[7]);
		caps->rtt_sounding_n = str_to_int(argv[8]);
		caps->rtt_random_sequence_n = str_to_int(argv[9]);
		n = 10;
	}

	if (argc >= 14) {
		caps->nadm_sounding_capability = str_to_int(argv[10]);
		caps->nadm_random_capability = str_to_int(argv[11]);
		caps->cs_sync_phys_supported = str_to_int(argv[12]);
		caps->subfeatures_supported = str_to_int(argv[13]);
		n = 14;
	}

	if (argc >= 20) {
		caps->t_ip1_times_supported = str_to_int(argv[14]);
		caps->t_ip2_times_supported = str_to_int(argv[15]);
		caps->t_fcs_times_supported = str_to_int(argv[16]);
		caps->t_pm_times_supported = str_to_int(argv[17]);
		caps->t_sw_time_supported = str_to_int(argv[18]);
		caps->tx_snr_capability = str_to_int(argv[19]);
		n = 20;
	}

	return n;
}

/* AT+BLEGAP=cs,cs_wr_caps,<conn_handle>,<num_cfg>,<max_proc>,<num_ant>,<max_paths>,<roles>
 *                         [,<modes>,<rtt_cap>,<rtt_aa_n>,<rtt_snd_n>,<rtt_rnd_n>]
 *                         [,<nadm_snd>,<nadm_rnd>,<sync_phys>,<subfeat>]
 *                         [,<t_ip1>,<t_ip2>,<t_fcs>,<t_pm>,<t_sw>,<tx_snr>]
 *   Write the cached remote capabilities with the v1 command. Omitted groups keep the values of default_caps.
 *   num_cfg 1 to 4, num_ant 1 to 4, max_paths 1 to 4, roles: bit 0 initiator, bit 1 reflector.
 *   rtt_cap bit 3 to 5 (LE 2M accuracy) are only valid for the v2 command, see cs_wr_caps_v2.
 *   Each optional group must be given completely, the values are decimal or 0x hex. */
static int atcmd_ble_cs_write_cached_caps(int argc, char **argv)
{
	rtk_bt_le_cs_caps_t caps;
	uint16_t conn_handle;
	uint16_t ret;

	cs_at_trace("cs_wr_caps", cs_n_caps, argc, argv);

	if (argc != 6 && argc != 11 && argc != 15 && argc != 21) {
		BT_LOGE("CS write cached caps failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	conn_handle = str_to_int(argv[0]);
	atcmd_ble_cs_parse_caps(argc - 1, &argv[1], &caps);

	ret = rtk_bt_le_cs_write_cached_remote_caps(conn_handle, &caps);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS write cached caps fail, err: 0x%x\r\n", ret);
		return -1;
	}
	return 0;
}

/* AT+BLEGAP=cs,cs_wr_caps_v2,<same arguments as cs_wr_caps>
 *                            [,<t_ip2_ipt>,<t_sw_ipt>,<rtt2m_aa_n>,<rtt2m_snd_n>,<rtt2m_rnd_n>]
 *   Write the cached remote capabilities with the v2 command. The v2 group needs all the groups before it.
 *   The v2 only fields are 0 when omitted, so Subfeatures bit 5 (RTT accuracy per PHY) and rtt_cap bit 3 to 5
 *   shall not be set then. With bit 5 set, rtt_cap bit 3 to 5 are the LE 2M accuracy of the matching <rtt2m_*_n>. */
static int atcmd_ble_cs_write_cached_caps_v2(int argc, char **argv)
{
	rtk_bt_le_cs_caps_v2_t caps = {0};
	uint16_t conn_handle;
	uint16_t ret;
	int n;

	cs_at_trace("cs_wr_caps_v2", cs_n_caps_v2, argc, argv);

	if (argc != 6 && argc != 11 && argc != 15 && argc != 21 && argc != 26) {
		BT_LOGE("CS write cached caps v2 failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	conn_handle = str_to_int(argv[0]);
	n = atcmd_ble_cs_parse_caps(argc - 1, &argv[1], &caps.v1);

	if (argc == 26) {
		caps.t_ip2_ipt_times_supported = str_to_int(argv[1 + n]);
		caps.t_sw_ipt_time_supported = str_to_int(argv[2 + n]);
		caps.rtt_2m_aa_only_n = str_to_int(argv[3 + n]);
		caps.rtt_2m_sounding_n = str_to_int(argv[4 + n]);
		caps.rtt_2m_random_sequence_n = str_to_int(argv[5 + n]);
	}

	ret = rtk_bt_le_cs_write_cached_remote_caps_v2(conn_handle, &caps);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS write cached caps v2 fail, err: 0x%x\r\n", ret);
		return -1;
	}
	return 0;
}

/* AT+BLEGAP=cs,cs_def_settings,<conn_handle>,<role>,<ant>[,<power>]
 *   role: 0x00 = initiator, 0x01 = reflector, 0x02 = both
 *   ant:  antenna identifier 1 to 4, or 0xFD / 0xFE / 0xFF
 *   power: maximum TX power in dBm, -127 to 20 (optional)
 */
static int atcmd_ble_cs_set_def_settings(int argc, char **argv)
{
	rtk_bt_le_cs_set_default_settings_param_t settings = {0};
	int role = 0;
	uint16_t ret = 0;

	cs_at_trace("cs_def_settings", cs_n_def_settings, argc, argv);

	if (argc < 3) {
		BT_LOGE("Set default parameters failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	role = str_to_int(argv[1]);

	/* role = 0 means initiator enabled; role = 1 means reflector enabled; role = 2 means initiator & reflector  enabled; */
	if (role < 0 || role > 2) {
		BT_LOGE("Set default parameters failed! wrong args role %d!\r\n", role);
		return BT_AT_ERR_PARAM_INVALID;
	}

	settings.conn_handle = str_to_int(argv[0]);
	settings.enable_initiator_role = (role == 0 || role == 2) ? 1 : 0;
	settings.enable_reflector_role = (role == 1 || role == 2) ? 1 : 0;
	settings.cs_sync_antenna_selection = (uint8_t)str_to_int(argv[2]);
	if (argc >= 4) {
		settings.max_tx_power = (int8_t)str_to_int(argv[3]);
	}
	ret = rtk_bt_le_cs_set_default_settings(&settings);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS set default settings fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

/* AT+BLEGAP=cs,cs_sec_enable,<conn_handle> */
static int atcmd_ble_cs_sec_enable(int argc, char **argv)
{
	uint16_t conn_handle = 0;
	uint16_t ret = 0;

	cs_at_trace("cs_sec_enable", cs_n_conn, argc, argv);

	if (argc != 1) {
		BT_LOGE("CS security enable failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	conn_handle = str_to_int(argv[0]);
	ret = rtk_bt_le_cs_security_enable(conn_handle);

	if (ret != RTK_BT_OK) {
		BT_LOGE("CS security enable fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

/* ============================ Configuration management ============================ */

/* AT+BLEGAP=cs,cs_cfg,<conn_handle>,<context>,<id>,<main>,<sub>,<role>,<rtt>,<phy>[,<mode0>[,<chmap>]]
 *   context: 0x00 = write to local Controller only, 0x01 = negotiate with the peer
 *   mode0:   number of mode-0 steps, 1 to 3 (optional)
 *   chmap:   20 hex characters = 10 octets channel map (optional)
 */
static int atcmd_ble_cs_create_cfg(int argc, char **argv)
{
	rtk_bt_le_cs_create_config_param_t cfg = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_cfg", cs_n_cfg, argc, argv);

	if (argc < 8) {
		BT_LOGE("CS create config failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	memcpy(&cfg.config, &default_config, sizeof(rtk_bt_le_cs_config_t));
	cs_default_chmap(cfg.config.channel_map);

	cfg.conn_handle = (uint16_t)str_to_int(argv[0]);
	cfg.create_context = str_to_int(argv[1]);
	cfg.config.id = str_to_int(argv[2]);
	cfg.config.main_mode = (rtk_bt_le_cs_main_mode_t)str_to_int(argv[3]);
	cfg.config.sub_mode = (rtk_bt_le_cs_sub_mode_t)str_to_int(argv[4]);
	cfg.config.role = (rtk_bt_le_cs_role_t)str_to_int(argv[5]);
	cfg.config.rtt_type = (rtk_bt_le_cs_rtt_type_t)str_to_int(argv[6]);
	cfg.config.cs_sync_phy = (rtk_bt_le_cs_sync_phy_t)str_to_int(argv[7]);


	/* Optional mode-0 steps. */
	if (argc >= 9) {
		cfg.config.mode_0_steps = str_to_int(argv[8]);
	}
	/* Optional chmap: 20 hex characters = 10 octets. */
	if (argc >= 10) {
		if ((strlen(argv[9]) != RTK_BT_LE_CS_CHMAP_LEN) ||
			(!hexdata_str_to_array(argv[9], cfg.config.channel_map, RTK_BT_LE_CS_CHMAP_LEN))) {
			BT_LOGE("CS create config: channel map must be %d hex bytes\r\n", RTK_BT_LE_CS_CHMAP_LEN);
			return BT_AT_ERR_PARAM_INVALID;
		}
	}

	ret = rtk_bt_le_cs_create_config(&cfg);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS create config fail, err: 0x%x\r\n", ret);
		return -1;
	}
	return 0;
}

/* AT+BLEGAP=cs,cs_rmcfg,<conn_handle>,<id> */
static int atcmd_ble_cs_remove_cfg(int argc, char **argv)
{
	rtk_bt_le_cs_remove_config_param_t rm_config = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_rmcfg", cs_n_rmcfg, argc, argv);

	if (argc != 2) {
		BT_LOGE("CS remove config failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	rm_config.conn_handle = str_to_int(argv[0]);
	rm_config.config_id = str_to_int(argv[1]);

	ret = rtk_bt_le_cs_remove_config(&rm_config);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS remove config fail, err: 0x%x\r\n", ret);
		return -1;
	}
	return 0;
}

/* AT+BLEGAP=cs,cs_chmap,<hex20> */
static int atcmd_ble_cs_set_channel_classification(int argc, char **argv)
{
	uint8_t channel_map[RTK_BT_LE_CS_CHMAP_LEN] = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_chmap", cs_n_chmap, argc, argv);

	if (argc != 1) {
		BT_LOGE("CS set channel classification failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	if (!hexdata_str_to_array(argv[0], channel_map, RTK_BT_LE_CS_CHMAP_LEN) ||
		strlen(argv[0]) != RTK_BT_LE_CS_CHMAP_LEN * 2) {
		BT_LOGE("GAP CS set channel classification: channel map must be %d hex bytes\r\n", RTK_BT_LE_CS_CHMAP_LEN);
		return -1;
	}

	ret = rtk_bt_le_cs_set_channel_classification(channel_map);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS set channel classification fail, err: 0x%x\r\n", ret);
		return -1;
	}
	return 0;
}

/* ============================ Procedure and FAE ============================ */

/* AT+BLEGAP=cs,cs_proc_params,<conn_handle>,<cfgid>,<max_len>,<min_int>,<max_int>,<max_cnt>
 *                              [,<min_sub_us>,<max_sub_us>[,<aci>,<phy>,<tx_delta>,<ant>]]
 *                              [,<snr_init>,<snr_refl>]
 *   max_len: units of 0.625 ms
 *   min_int / max_int: number of ACL connection events
 *   max_cnt: 0 = repeat until disabled
 *   min_sub_us / max_sub_us:     subevent length in us, 1250 to 3999999
 */
static int atcmd_ble_gap_cs_set_proc_params(int argc, char **argv)
{
	rtk_bt_le_cs_proc_params_t params = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_proc_params", cs_n_proc_params, argc, argv);

	if (argc < 6) {
		BT_LOGE("CS set procedure parameters failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	memcpy(&params, &default_proc_param, sizeof(rtk_bt_le_cs_proc_params_t));

	params.conn_handle = str_to_int(argv[0]);
	params.config_id = str_to_int(argv[1]);
	/* Default: max procedure length 100 ms, interval 5~100 ms, repeat indefinitely. */
	params.max_procedure_len = str_to_int(argv[2]);
	params.min_procedure_interval = str_to_int(argv[3]);
	params.max_procedure_interval = str_to_int(argv[4]);
	params.max_procedure_count = str_to_int(argv[5]);

	if (argc >= 8) {
		params.min_subevent_len = str_to_int(argv[6]);
		params.max_subevent_len = str_to_int(argv[7]);
	}

	if (argc >= 12) {
		params.tone_antenna_config_selection = str_to_int(argv[8]);
		params.phy = str_to_int(argv[9]);
		params.tx_power_delta = str_to_int(argv[10]);
		params.preferred_peer_antenna = str_to_int(argv[11]);
	}

	if (argc >= 14) {
		params.snr_control_initiator = str_to_int(argv[12]);
		params.snr_control_reflector = str_to_int(argv[13]);
	}

	ret = rtk_bt_le_cs_set_procedure_parameters(&params);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS set procedure parameters fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

/* AT+BLEGAP=cs,cs_proc_enable,<conn_handle>,<cfgid>,<on>   on: 0 = disable, 1 = enable */
static int atcmd_ble_gap_cs_proc_enable(int argc, char **argv)
{
	rtk_bt_le_cs_proc_enable_param_t param;
	uint16_t ret = 0;

	cs_at_trace("cs_proc_enable", cs_n_proc_enable, argc, argv);

	if (argc != 3) {
		BT_LOGE("CS procedure enable or disbale failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	param.conn_handle = str_to_int(argv[0]);
	param.config_id = str_to_int(argv[1]);
	param.enable = str_to_int(argv[2]);

	ret = rtk_bt_le_cs_procedure_enable(&param);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS procedure enable or disable fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

/* AT+BLEGAP=cs,cs_read_remote_fae,<conn_handle> */
static int atcmd_ble_cs_read_remote_fae_table(int argc, char **argv)
{
	uint16_t conn_handle = 0;
	uint16_t ret = 0;

	cs_at_trace("cs_read_remote_fae", cs_n_conn, argc, argv);

	if (argc != 1) {
		BT_LOGE("CS read remote FAE failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	conn_handle = str_to_int(argv[0]);

	ret = rtk_bt_le_cs_read_remote_fae(conn_handle);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS read remote FAE fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

/* AT+BLEGAP=cs,cs_wr_fae,<conn_handle>[,<fae_hex>]
 *   Write the cached remote FAE table. Without <fae_hex> the table is all zero (no frequency actuation error), which
 *   is consistent with default_caps reporting "no TX FAE". The upstream Zephyr has no default for this table.
 *   fae_hex: RTK_BT_LE_CS_FAE_TABLE_LEN bytes as 144 hex characters, one signed byte per channel. */
static int atcmd_ble_cs_write_cached_fae(int argc, char **argv)
{
	rtk_bt_le_cs_write_fae_param_t param = {0};
	uint16_t ret;

	cs_at_trace("cs_wr_fae", cs_n_wr_fae, argc, argv);

	if (argc != 1 && argc != 2) {
		BT_LOGE("CS write cached FAE failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}

	param.conn_handle = str_to_int(argv[0]);
	if (argc == 2) {
		if (strlen(argv[1]) != RTK_BT_LE_CS_FAE_TABLE_LEN * 2 ||
			!hexdata_str_to_array(argv[1], (uint8_t *)param.fae_table, RTK_BT_LE_CS_FAE_TABLE_LEN)) {
			BT_LOGE("CS write cached FAE: FAE table must be %d hex bytes\r\n", RTK_BT_LE_CS_FAE_TABLE_LEN);
			return -1;
		}
	}

	ret = rtk_bt_le_cs_write_cached_remote_fae(&param);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS write cached FAE fail, err: 0x%x\r\n", ret);
		return -1;
	}
	return 0;
}

/* ============================ CS Test ============================ */

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT

/* AT+BLEGAP=cs,cs_test_start,<main_mode>,<sub_mode>,<main_mode_repetition>,<mode_0_steps>,<role>, <rtt_type>,
                             <cs_sync_phy>,<cs_sync_antenna_selection>,<subevent_len>,<subevent_interval>,
                             <max_num_subevents>
 */
static const char *const cs_n_test_start[] = {
	"main_mode", "sub_mode", "main_rep", "mode0_steps", "role", "rtt_type", "phy", "ant",
	"sub_len", "sub_interval", "max_num_subevents", NULL
};

static int atcmd_ble_cs_test(int argc, char **argv)
{
	rtk_bt_le_cs_test_param_t param = {0};
	uint16_t ret = 0;

	cs_at_trace("cs_test_start", cs_n_test_start, argc, argv);

	if (argc < 11) {
		BT_LOGE("CS start test failed! wrong args num!\r\n");
		return BT_AT_ERR_PARAM_INVALID;
	}
	memcpy(&param, &default_cs_test_param, sizeof(rtk_bt_le_cs_test_param_t));

	param.main_mode = (rtk_bt_le_cs_main_mode_t)str_to_int(argv[0]);
	param.sub_mode = (rtk_bt_le_cs_sub_mode_t)str_to_int(argv[1]);
	param.main_mode_repetition = str_to_int(argv[2]);
	param.mode_0_steps = str_to_int(argv[3]);
	param.role = (rtk_bt_le_cs_role_t)str_to_int(argv[4]);
	param.rtt_type = (rtk_bt_le_cs_rtt_type_t)str_to_int(argv[5]);

	param.cs_sync_phy = (rtk_bt_le_cs_sync_phy_t)str_to_int(argv[6]);
	param.cs_sync_antenna_selection =
		(rtk_bt_le_cs_test_antenna_selection_t)str_to_int(argv[7]);
	param.subevent_len = str_to_int(argv[8]);
	param.subevent_interval = str_to_int(argv[9]);
	param.max_num_subevents = str_to_int(argv[10]);

	ret = rtk_bt_le_cs_start_test(&param);
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS start test fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

/* AT+BLEGAP=cs,cs_test_stop */
static int atcmd_ble_cs_teststop(int argc, char **argv)
{
	uint16_t ret = 0;

	cs_at_trace("cs_test_stop", cs_n_none, argc, argv);

	ret = rtk_bt_le_cs_stop_test();
	if (ret != RTK_BT_OK) {
		BT_LOGE("CS stop test fail, err: 0x%x\r\n", ret);
		return -1;
	}

	return 0;
}

#endif /* RTK_BLE_CS_TEST_SUPPORT */

/* ============================ Secondary dispatch ============================ */

int atcmd_ble_cs_dispatch(int argc, char **argv)
{
	static const cmd_table_t cs_cmd_table[] = {
		{"cs_local_caps",      atcmd_ble_cs_read_local_caps,                   1, 1},
		{"cs_local_caps_v2",   atcmd_ble_cs_read_local_caps_v2,                1, 1},
		{"cs_remote_caps",     atcmd_ble_cs_read_remote_caps,                  2, 2},
		{"cs_wr_caps",         atcmd_ble_cs_write_cached_caps,                 7, 22},
		{"cs_wr_caps_v2",      atcmd_ble_cs_write_cached_caps_v2,              7, 27},
		{"cs_def_settings",    atcmd_ble_cs_set_def_settings,                  4, 5},
		{"cs_sec_enable",      atcmd_ble_cs_sec_enable,                        2, 2},
		{"cs_cfg",             atcmd_ble_cs_create_cfg,                        9, 11},
		{"cs_rmcfg",           atcmd_ble_cs_remove_cfg,                        3, 3},
		{"cs_chmap",           atcmd_ble_cs_set_channel_classification,        2, 2},
		{"cs_proc_params",     atcmd_ble_gap_cs_set_proc_params,               7, 15},
		{"cs_proc_enable",     atcmd_ble_gap_cs_proc_enable,                   4, 4},
		{"cs_read_remote_fae", atcmd_ble_cs_read_remote_fae_table,             2, 2},
		{"cs_wr_fae",          atcmd_ble_cs_write_cached_fae,                  2, 3},
#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
		{"cs_test_start",      atcmd_ble_cs_test,                              12, 12},
		{"cs_test_stop",       atcmd_ble_cs_teststop,                          1, 1},
#endif
		{NULL,},
	};

	/* argv[0] is the sub-command name, the arguments start from argv[1]. */
	return atcmd_bt_excute(argc, argv, cs_cmd_table, "[AT+BLEGAP]");
}

#endif /* RTK_BLE_6_0_CS_SUPPORT */
