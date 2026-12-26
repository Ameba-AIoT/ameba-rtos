/*
 *******************************************************************************
 * Copyright(c) 2025, Realtek Semiconductor Corporation. All rights reserved.
 *******************************************************************************
 */

/**
 * @file      rtk_bt_le_cs.c
 * @brief     Bluetooth LE Channel Sounding (CS) API implementation.
 *
 * This layer is a thin wrapper: it only validates the parameters and packs them into a
 * rtk_bt_send_cmd() call. The actual procedure is driven by the CS adapter in zephyr_stack,
 * which in turn calls the host implementation in cs.c.
 */

#include <string.h>
#include <osif.h>
#include <bt_api_config.h>

#if defined(RTK_BLE_6_0_CS_SUPPORT) && RTK_BLE_6_0_CS_SUPPORT

#include <rtk_bt_le_cs.h>
#include <rtk_bt_common.h>
#include <rtk_bt_device.h>

/* ============================ Parameter validation ============================ */
/* The valid ranges below are taken from Bluetooth Core Specification Vol 4, Part E,
 * Section 7.8.13x and Vol 6, Part H. Validation is centralised in this layer so that the
 * upper layers (AT commands, sample applications) only need to supply meaningful values. */

/* Connection_Handle is 12 bits wide，range 0x0000 to 0x0EFF. */
static bool cs_is_valid_conn_handle(uint16_t conn_handle)
{
	return conn_handle <= 0x0EFF;
}

/* Count the number of bits set in the channel map. */
static uint8_t cs_chmap_count(const uint8_t *p_chmap)
{
	uint8_t i;
	uint8_t cnt = 0;

	for (i = 0; i < RTK_BT_LE_CS_CHMAP_LEN; i++) {
		uint8_t b = p_chmap[i];

		while (b) {
			cnt += (uint8_t)(b & 1u);
			b >>= 1;
		}
	}
	return cnt;
}

/* Validate the channel map: at least 15 channels shall be enabled, the reserved
 * channels and bit 79 shall be 0. See Vol 4 Part E 7.8.137 Channel_Map and
 * 7.8.139 Channel_Classification. */
static bool cs_is_valid_chmap(const uint8_t *p_chmap)
{
	uint8_t i;
	/* CS channel 0, 1, 23, 24, 25, 77 and 78 are not allowed to use. */
	static const uint8_t rfu_ch[] = { 0, 1, 23, 24, 25, 77, 78 };

	if (p_chmap == NULL) {
		return false;
	}
	if (cs_chmap_count(p_chmap) < 15) {
		return false;
	}
	for (i = 0; i < sizeof(rfu_ch); i++) {
		if (p_chmap[rfu_ch[i] >> 3] & (uint8_t)(1u << (rfu_ch[i] & 7))) {
			return false;
		}
	}
	/* Bit 79 is reserved and shall be set to 0. */
	if (p_chmap[9] & 0x80) {
		return false;
	}
	return true;
}

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
/* Valid T_IP1_Time / T_IP2_Time values: 0x0A, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x91. */
static bool cs_is_valid_t_ip_time(uint8_t v)
{
	static const uint8_t valid[] = { 0x0A, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x91 };
	uint8_t i;

	for (i = 0; i < sizeof(valid); i++) {
		if (v == valid[i]) {
			return true;
		}
	}
	return false;
}

/* Valid T_FCS_Time values: 0x0F, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x64, 0x78, 0x96. */
static bool cs_is_valid_t_fcs_time(uint8_t v)
{
	static const uint8_t valid[] = { 0x0F, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x64, 0x78, 0x96 };
	uint8_t i;

	for (i = 0; i < sizeof(valid); i++) {
		if (v == valid[i]) {
			return true;
		}
	}
	return false;
}

/* Valid T_PM_Time values: 0x0A, 0x14, 0x28. */
static bool cs_is_valid_t_pm_time(uint8_t v)
{
	return (v == 0x0A || v == 0x14 || v == 0x28);
}

/* Valid T_SW_Time values: 0x00, 0x01, 0x02, 0x04, 0x0A. */
static bool cs_is_valid_t_sw_time(uint8_t v)
{
	return (v == 0x00 || v == 0x01 || v == 0x02 || v == 0x04 || v == 0x0A);
}
#endif /* RTK_BLE_CS_TEST_SUPPORT */

/* ============================ Parameter trace ============================ */
/* TEST(CS): dump the parameters handed to SDN, used by the CS AT command test plan
 * (bt_cs_atcmd_test_plan.txt). Every field is printed with its name so the API log can be
 * compared field by field with the AT command arguments and with the "CS-HCI" decode in
 * vhci_if_sdn.c. Set to 0 after the test. */
#if 1
static void cs_trace_caps(const char *api, const rtk_bt_le_cs_caps_t *c)
{
	BT_LOGA("[CSAPI] %s: num_cfg=%d max_proc=%d num_ant=%d max_paths=%d roles=0x%02x modes=0x%02x\r\n",
			api, c->num_config_supported, c->max_consecutive_procedures,
			c->num_antennas_supported, c->max_antenna_paths, c->roles_supported, c->modes_supported);
	BT_LOGA("[CSAPI] %s: rtt_cap=0x%02x aa_n=%d snd_n=%d rnd_n=%d nadm_snd=0x%04x nadm_rnd=0x%04x sync_phy=0x%02x subfeat=0x%04x\r\n",
			api, c->rtt_capability, c->rtt_aa_only_n, c->rtt_sounding_n, c->rtt_random_sequence_n,
			c->nadm_sounding_capability, c->nadm_random_capability, c->cs_sync_phys_supported,
			c->subfeatures_supported);
	BT_LOGA("[CSAPI] %s: t_ip1=0x%04x t_ip2=0x%04x t_fcs=0x%04x t_pm=0x%04x t_sw=0x%02x tx_snr=0x%02x\r\n",
			api, c->t_ip1_times_supported, c->t_ip2_times_supported, c->t_fcs_times_supported,
			c->t_pm_times_supported, c->t_sw_time_supported, c->tx_snr_capability);
}

static void cs_trace_caps_v2(const char *api, const rtk_bt_le_cs_caps_v2_t *c)
{
	cs_trace_caps(api, &c->v1);
	BT_LOGA("[CSAPI] %s: t_ip2_ipt=0x%04x t_sw_ipt=0x%02x rtt2m_aa_n=%d rtt2m_snd_n=%d rtt2m_rnd_n=%d\r\n",
			api, c->t_ip2_ipt_times_supported, c->t_sw_ipt_time_supported, c->rtt_2m_aa_only_n,
			c->rtt_2m_sounding_n, c->rtt_2m_random_sequence_n);
}

static void cs_trace_config(const char *api, const rtk_bt_le_cs_create_config_param_t *p)
{
	const rtk_bt_le_cs_config_t *g = &p->config;

	BT_LOGA("[CSAPI] %s: conn_handle=%d create_context=%d config_id=%d main_mode=%d sub_mode=%d min_steps=%d max_steps=%d\r\n",
			api, p->conn_handle, p->create_context, g->id, g->main_mode, g->sub_mode,
			g->min_main_mode_steps, g->max_main_mode_steps);
	BT_LOGA("[CSAPI] %s: main_rep=%d mode0_steps=%d role=%d rtt=%d phy=%d\r\n",
			api, g->main_mode_repetition, g->mode_0_steps, g->role, g->rtt_type, g->cs_sync_phy);
	BT_LOGA("[CSAPI] %s: chmap=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x chmap_rep=%d chsel=%d ch3c_shape=%d ch3c_jump=%d cs_enhance=0x%02x\r\n",
			api, g->channel_map[0], g->channel_map[1], g->channel_map[2], g->channel_map[3], g->channel_map[4],
			g->channel_map[5], g->channel_map[6], g->channel_map[7], g->channel_map[8], g->channel_map[9],
			g->channel_map_repetition, g->channel_selection_type, g->ch3c_shape, g->ch3c_jump, g->cs_enhancements_1);
}

static void cs_trace_proc_params(const char *api, const rtk_bt_le_cs_proc_params_t *p)
{
	BT_LOGA("[CSAPI] %s: conn_handle=%d config_id=%d max_proc_len=%d min_int=%d max_int=%d max_cnt=%d\r\n",
			api, p->conn_handle, p->config_id, p->max_procedure_len, p->min_procedure_interval,
			p->max_procedure_interval, p->max_procedure_count);
	BT_LOGA("[CSAPI] %s: min_sub=%u max_sub=%u aci=%d phy=%d tx_delta=%d peer_ant=0x%02x snr_i=%d snr_r=%d\r\n",
			api, (uint32_t)p->min_subevent_len, (uint32_t)p->max_subevent_len, p->tone_antenna_config_selection,
			p->phy, (int)p->tx_power_delta, p->preferred_peer_antenna,
			p->snr_control_initiator, p->snr_control_reflector);
}

/* 10 octet channel map, channel 0 is the lowest bit of byte 0. */
static void cs_trace_chmap(const char *api, const uint8_t *chmap)
{
	BT_LOGA("[CSAPI] %s: chmap=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\r\n", api,
			chmap[0], chmap[1], chmap[2], chmap[3], chmap[4], chmap[5], chmap[6], chmap[7], chmap[8], chmap[9]);
}

/* 72 entry FAE table, one signed dB value per channel, dumped 24 entries per line. */
static void cs_trace_fae(const char *api, const int8_t *fae)
{
	uint16_t i;

	for (i = 0; i < 72; i += 24) {
		BT_LOGA("[CSAPI] %s: fae[%d..%d]=%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\r\n",
				api, i, i + 23, (int)fae[i], (int)fae[i + 1], (int)fae[i + 2], (int)fae[i + 3], (int)fae[i + 4],
				(int)fae[i + 5], (int)fae[i + 6], (int)fae[i + 7], (int)fae[i + 8], (int)fae[i + 9],
				(int)fae[i + 10], (int)fae[i + 11], (int)fae[i + 12], (int)fae[i + 13], (int)fae[i + 14],
				(int)fae[i + 15], (int)fae[i + 16], (int)fae[i + 17], (int)fae[i + 18], (int)fae[i + 19],
				(int)fae[i + 20], (int)fae[i + 21], (int)fae[i + 22], (int)fae[i + 23]);
	}
}
#endif /* TEST(CS) */

/* ============================ Callback registration ============================ */

uint16_t rtk_bt_le_cs_subevent_cb_register(rtk_bt_le_cs_subevent_cb_t cb)
{
	rtk_bt_le_cs_cb_register_param_t param;

	param.cb_addr = (uint32_t)cb;
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_REG_SUBEVENT_CB,
						   (void *)&param, sizeof(param));
}

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
uint16_t rtk_bt_le_cs_test_end_cb_register(rtk_bt_le_cs_test_end_cb_t cb)
{
	rtk_bt_le_cs_cb_register_param_t param;

	param.cb_addr = (uint32_t)cb;
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_REG_TEST_END_CB,
						   (void *)&param, sizeof(param));
}
#endif

/* ============================ Capability query ============================ */

uint16_t rtk_bt_le_cs_read_local_caps(rtk_bt_le_cs_caps_t *p_caps)
{
	uint16_t ret;

	if (!p_caps) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	ret = rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_READ_LOCAL_CAPS,
						  (void *)p_caps, sizeof(rtk_bt_le_cs_caps_t));
#if 1 /* TEST(CS) */
	/* No input parameter: the result filled by the stack is what has to be verified. */
	if (ret == RTK_BT_OK) {
		cs_trace_caps("read_local_caps", p_caps);
	}
#endif
	return ret;
}

uint16_t rtk_bt_le_cs_read_local_caps_v2(rtk_bt_le_cs_caps_v2_t *p_caps)
{
	uint16_t ret;

	if (!p_caps) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	ret = rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_READ_LOCAL_CAPS_V2,
						  (void *)p_caps, sizeof(rtk_bt_le_cs_caps_v2_t));
#if 1 /* TEST(CS) */
	if (ret == RTK_BT_OK) {
		cs_trace_caps_v2("read_local_caps_v2", p_caps);
	}
#endif
	return ret;
}

uint16_t rtk_bt_le_cs_read_remote_caps(uint16_t conn_handle)
{
	if (!cs_is_valid_conn_handle(conn_handle)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] read_remote_caps: conn_handle=%d\r\n", conn_handle);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_READ_REMOTE_CAPS,
						   (void *)&conn_handle, sizeof(conn_handle));
}

/* Validate the fields shared by the v1 and v2 capabilities. subfeatures_mask is the set of Subfeatures_Supported bits the command may carry:
 * bit 5 (RTT accuracy per PHY) shall only be set when the v2 command is used, see Vol 4 Part E 7.8.130 and 7.8.132. */
static uint16_t cs_check_caps(const rtk_bt_le_cs_caps_t *p_caps, uint16_t subfeatures_mask)
{
	/* Num_Config_Supported: 0x01 to 0x04, see Vol 4 Part E 7.8.130. */
	if (p_caps->num_config_supported < 0x01 || p_caps->num_config_supported > 0x04) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Num_Antennae_Supported and Max_Antenna_Paths_Supported: 0x01 to 0x04. */
	if (p_caps->num_antennas_supported < 0x01 || p_caps->num_antennas_supported > 0x04) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	if (p_caps->max_antenna_paths < 0x01 || p_caps->max_antenna_paths > 0x04) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Roles_Supported: only bit 0 and bit 1 are valid, at least one role shall be set. */
	if (p_caps->roles_supported == 0 || (p_caps->roles_supported & ~0x03) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Modes_Supported: only bit 0 is valid. */
	if ((p_caps->modes_supported & ~0x01) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* RTT_Capability: only bit 0 to bit 5 are valid. */
	if ((p_caps->rtt_capability & ~0x3F) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* CS_SYNC_PHYs_Supported: only bit 1 and bit 2 are valid. */
	if ((p_caps->cs_sync_phys_supported & ~0x06) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Subfeatures_Supported: bit 0 is RFU, the other bits depend on the command version. */
	if ((p_caps->subfeatures_supported & ~subfeatures_mask) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_SW_Time_Supported: 0x00, 0x01, 0x02, 0x04 or 0x0A. */
	if (!cs_is_valid_t_sw_time(p_caps->t_sw_time_supported)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* TX_SNR_Capability: only bit 0 to bit 4 are valid. */
	if ((p_caps->tx_snr_capability & ~0x1F) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* RTT_Capability bit 3 to bit 5 (LE 2M accuracy) are only valid when Subfeatures_Supported bit 5 is set, which the
	 * v1 command cannot carry. */
	if ((p_caps->subfeatures_supported & 0x0020) == 0 && (p_caps->rtt_capability & 0x38) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	return RTK_BT_OK;
}

uint16_t rtk_bt_le_cs_write_cached_remote_caps(uint16_t conn_handle,
											   const rtk_bt_le_cs_caps_t *p_caps)
{
	rtk_bt_le_cs_conn_caps_param_t param;
	uint16_t ret;

	if (!p_caps) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	if (!cs_is_valid_conn_handle(conn_handle)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Subfeatures_Supported bit 1 to bit 4 only. */
	ret = cs_check_caps(p_caps, 0x001E);
	if (ret != RTK_BT_OK) {
		return ret;
	}

	BT_LOGA("[CSAPI] write_cached_caps: conn_handle=%d\r\n", conn_handle);
	cs_trace_caps("write_cached_caps", p_caps);

	memset(&param, 0, sizeof(param));
	param.conn_handle = conn_handle;
	memcpy(&param.caps, p_caps, sizeof(param.caps));

	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_WRITE_CACHED_REMOTE_CAPS,
						   (void *)&param, sizeof(param));
}

uint16_t rtk_bt_le_cs_write_cached_remote_caps_v2(uint16_t conn_handle,
												  const rtk_bt_le_cs_caps_v2_t *p_caps)
{
	rtk_bt_le_cs_conn_caps_v2_param_t param;
	uint16_t ret;

	if (!p_caps) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	if (!cs_is_valid_conn_handle(conn_handle)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Subfeatures_Supported bit 1 to bit 5. */
	ret = cs_check_caps(&p_caps->v1, 0x003E);
	if (ret != RTK_BT_OK) {
		return ret;
	}
	/* RTT_2M_*_N are only valid when Subfeatures_Supported bit 5 is set. */
	if ((p_caps->v1.subfeatures_supported & 0x0020) == 0 &&
		(p_caps->rtt_2m_aa_only_n != 0 || p_caps->rtt_2m_sounding_n != 0 || p_caps->rtt_2m_random_sequence_n != 0)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* A 2M accuracy bit shall be 0 when the matching RTT_2M_*_N is 0, see Vol 6 Part B 2.4.2.44. */
	if (((p_caps->v1.rtt_capability & 0x08) && p_caps->rtt_2m_aa_only_n == 0) ||
		((p_caps->v1.rtt_capability & 0x10) && p_caps->rtt_2m_sounding_n == 0) ||
		((p_caps->v1.rtt_capability & 0x20) && p_caps->rtt_2m_random_sequence_n == 0)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_IP2_IPT_Times_Supported: only bit 0 to bit 6 are valid. */
	if ((p_caps->t_ip2_ipt_times_supported & ~0x007F) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_SW_IPT_Times_Supported: 0x00, 0x01, 0x02, 0x04 or 0x0A. */
	if (p_caps->t_sw_ipt_time_supported != 0x00 && p_caps->t_sw_ipt_time_supported != 0x01 &&
		p_caps->t_sw_ipt_time_supported != 0x02 && p_caps->t_sw_ipt_time_supported != 0x04 &&
		p_caps->t_sw_ipt_time_supported != 0x0A) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] write_cached_caps_v2: conn_handle=%d\r\n", conn_handle);
	cs_trace_caps_v2("write_cached_caps_v2", p_caps);

	memset(&param, 0, sizeof(param));
	param.conn_handle = conn_handle;
	memcpy(&param.caps, p_caps, sizeof(param.caps));

	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_WRITE_CACHED_REMOTE_CAPS_V2,
						   (void *)&param, sizeof(param));
}

/* ============================ Security and default settings ============================ */

uint16_t rtk_bt_le_cs_security_enable(uint16_t conn_handle)
{
	if (!cs_is_valid_conn_handle(conn_handle)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] sec_enable: conn_handle=%d\r\n", conn_handle);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_SECURITY_ENABLE,
						   (void *)&conn_handle, sizeof(conn_handle));
}

uint16_t rtk_bt_le_cs_set_default_settings(const rtk_bt_le_cs_set_default_settings_param_t *p_settings)
{
	if (!p_settings) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (!p_settings->enable_initiator_role && !p_settings->enable_reflector_role) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Role_Enable: only bit 0 and bit 1 are valid, see Vol 4 Part E 7.8.134. */
	if ((p_settings->enable_initiator_role & ~0x01) ||
		(p_settings->enable_reflector_role & ~0x01)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (!((p_settings->cs_sync_antenna_selection >= 0x01 &&
		   p_settings->cs_sync_antenna_selection <= 0x04) ||
		  p_settings->cs_sync_antenna_selection == 0xFD ||
		  p_settings->cs_sync_antenna_selection == 0xFE ||
		  p_settings->cs_sync_antenna_selection == 0xFF)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Max_TX_Power：-127 ~ 20 dBm */
	if (p_settings->max_tx_power < -127 || p_settings->max_tx_power > 20) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] def_settings: conn_handle=%d initiator=%d reflector=%d ant_sel=0x%02x max_tx_power=%d\r\n",
			p_settings->conn_handle, (int)p_settings->enable_initiator_role, (int)p_settings->enable_reflector_role,
			p_settings->cs_sync_antenna_selection, (int)p_settings->max_tx_power);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_SET_DEFAULT_SETTINGS,
						   (void *)p_settings, sizeof(*p_settings));
}

/* ============================ Configuration management ============================ */

uint16_t rtk_bt_le_cs_create_config(rtk_bt_le_cs_create_config_param_t *p_config)
{
	if (!p_config) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Create_Context：0x00 local only, 0x01 local and remote, see Vol 4 Part E 7.8.137 */
	if (p_config->create_context > 0x01) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Config_ID: 0 to 3, see Vol 4 Part E 7.8.137. */
	if (p_config->config.id >= RTK_BT_LE_CS_MAX_CONFIG_NUM) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Main_Mode_Type：0x01 ~ 0x03 */
	if (p_config->config.main_mode < RTK_BT_LE_CS_MAIN_MODE_1 || p_config->config.main_mode > RTK_BT_LE_CS_MAIN_MODE_3) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Sub_Mode_Type: 0x01 to 0x03, 0xFF means unused. */
	if (p_config->config.sub_mode != RTK_BT_LE_CS_SUB_MODE_UNUSED &&
		(p_config->config.sub_mode < RTK_BT_LE_CS_SUB_MODE_1 || p_config->config.sub_mode > RTK_BT_LE_CS_SUB_MODE_3)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* The main mode and sub mode combination shall follow Vol 6 Part H Table 4.11. */
	if (!((p_config->config.main_mode == RTK_BT_LE_CS_MAIN_MODE_1 && p_config->config.sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED) ||
		  (p_config->config.main_mode == RTK_BT_LE_CS_MAIN_MODE_2 &&
		   (p_config->config.sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED ||
			p_config->config.sub_mode == RTK_BT_LE_CS_SUB_MODE_1 ||
			p_config->config.sub_mode == RTK_BT_LE_CS_SUB_MODE_3)) ||
		  (p_config->config.main_mode == RTK_BT_LE_CS_MAIN_MODE_3 &&
		   (p_config->config.sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED ||
			p_config->config.sub_mode == RTK_BT_LE_CS_SUB_MODE_2)))) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* when sub_mode is set to 0xFF,the min_main_mode_steps and max_main_mode_steps are reserved for future. */
	if (p_config->config.sub_mode == 0xFF && ((p_config->config.min_main_mode_steps != 0) || (p_config->config.max_main_mode_steps != 0))) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Min/Max_Main_Mode_Steps: 0x01 to 0xFF, and min shall not exceed max. */
	if (p_config->config.min_main_mode_steps < 0x01 || p_config->config.max_main_mode_steps < 0x01) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (p_config->config.min_main_mode_steps > p_config->config.max_main_mode_steps) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* Main_Mode_Repetition：0x00 ~ 0x03 */
	if (p_config->config.main_mode_repetition > 0x03) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Mode_0_Steps：0x01 ~ 0x03 */
	if (p_config->config.mode_0_steps < 0x01 || p_config->config.mode_0_steps > 0x03) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Role：0x00 ~ 0x01 */
	if (p_config->config.role > RTK_BT_LE_CS_ROLE_REFLECTOR) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* RTT_Type：0x00 ~ 0x06 */
	if (p_config->config.rtt_type > RTK_BT_LE_CS_RTT_TYPE_128BIT_RANDOM) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* CS_SYNC_PHY: 0x01 to 0x03 (1M / 2M / 2M 2BT), see Vol 4 Part E 7.8.137. */
	if (p_config->config.cs_sync_phy < RTK_BT_LE_CS_SYNC_PHY_1M ||
		p_config->config.cs_sync_phy > RTK_BT_LE_CS_SYNC_PHY_2M_2BT) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Channel_Map: at least 15 channels shall be enabled, the reserved channels shall be 0. */
	if (!cs_is_valid_chmap(p_config->config.channel_map)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Channel_Map_Repetition：0x01 ~ 0xFF */
	if (p_config->config.channel_map_repetition < 0x01) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Channel_Selection_Type：0x00 ~ 0x01 */
	if (p_config->config.channel_selection_type > RTK_BT_LE_CS_CHSEL_TYPE_3C) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Ch3c_Shape: 0x00 to 0x01, only effective when channel selection type is #3c. */
	if (p_config->config.channel_selection_type == RTK_BT_LE_CS_CHSEL_TYPE_3C &&
		(p_config->config.ch3c_shape > RTK_BT_LE_CS_CH3C_SHAPE_X)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Ch3c_Jump: 0x02 to 0x08, only effective when channel selection type is #3c,
	   Otherwise, the field is reserved for future use. */
	if (p_config->config.channel_selection_type == RTK_BT_LE_CS_CHSEL_TYPE_3C &&
		(p_config->config.ch3c_jump < 0x02 || p_config->config.ch3c_jump > 0x08)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* CS_Enhancements: only bit 0 (IPT) is valid. */
	if ((p_config->config.cs_enhancements_1 & ~0x01) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	cs_trace_config("create_config", p_config);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_CREATE_CONFIG,
						   (void *)p_config, sizeof(rtk_bt_le_cs_create_config_param_t));
}

uint16_t rtk_bt_le_cs_remove_config(rtk_bt_le_cs_remove_config_param_t *rm_config)
{
	if (!rm_config) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Config_ID: 0 to 3, see Vol 4 Part E 7.8.138. */
	if (rm_config->config_id >= RTK_BT_LE_CS_MAX_CONFIG_NUM) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] remove_config: conn_handle=%d config_id=%d\r\n", rm_config->conn_handle, rm_config->config_id);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_REMOVE_CONFIG,
						   (void *)rm_config, sizeof(rtk_bt_le_cs_remove_config_param_t));
}

uint16_t rtk_bt_le_cs_set_channel_classification(const uint8_t *p_channel_classification)
{
	if (!p_channel_classification) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* At least 15 channels shall be enabled and the reserved channels and bit 79 shall be 0,
	 * see Vol 4 Part E 7.8.139. */
	if (!cs_is_valid_chmap(p_channel_classification)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	cs_trace_chmap("set_channel_classification", p_channel_classification);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_SET_CHANNEL_CLASSIFICATION,
						   (void *)p_channel_classification, RTK_BT_LE_CS_CHMAP_LEN);
}

/* ============================ Procedure ============================ */

uint16_t rtk_bt_le_cs_set_procedure_parameters(const rtk_bt_le_cs_proc_params_t *p_params)
{
	if (!p_params) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (p_params->config_id >= RTK_BT_LE_CS_MAX_CONFIG_NUM) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (p_params->max_procedure_len < 0x0001) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* Min_Procedure_Interval and Max_Procedure_Interval shall be ignored by the Controller when
	 * Max_Procedure_Count is 1, so they are only checked otherwise, see Vol 4 Part E 7.8.140. */
	if (p_params->max_procedure_count != 1 &&
		(p_params->min_procedure_interval < 0x0001 ||
		 p_params->min_procedure_interval > p_params->max_procedure_interval)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (p_params->min_subevent_len < 1250 ||
		p_params->min_subevent_len > p_params->max_subevent_len ||
		p_params->max_subevent_len > 3999999) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* Tone_Antenna_Config_Selection: A1_B1 (0) to A2_B2 (7), see Vol 4 Part E 7.8.140. */
	if (p_params->tone_antenna_config_selection > RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A2_B2) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* PHY: 1M (0x01) to CODED_S2 (0x04), see Vol 4 Part E 7.8.140. */
	if (p_params->phy < RTK_BT_LE_CS_PROCEDURE_PHY_1M ||
		p_params->phy > RTK_BT_LE_CS_PROCEDURE_PHY_CODED_S2) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* Tx_Power_Delta is a signed dB delta between the peer CS tone / CS_SYNC power and the
	 * existing power level of the selected PHY. 0x80 means no recommendation. The whole
	 * int8_t range is valid, so no range check is required, see Vol 4 Part E 7.8.140. */

	/* Preferred_Peer_Antenna: only bit 0 to bit 3 are valid. */
	if ((p_params->preferred_peer_antenna & ~0x0F) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* SNR_Control: 18 dB (0) to 30 dB (4), or NOT_USED (0xFF). */
	if (p_params->snr_control_initiator > RTK_BT_LE_CS_SNR_CONTROL_30DB &&
		p_params->snr_control_initiator != RTK_BT_LE_CS_SNR_CONTROL_NOT_USED) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	if (p_params->snr_control_reflector > RTK_BT_LE_CS_SNR_CONTROL_30DB &&
		p_params->snr_control_reflector != RTK_BT_LE_CS_SNR_CONTROL_NOT_USED) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	cs_trace_proc_params("set_proc_params", p_params);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_SET_PROCEDURE_PARAMETERS,
						   (void *)p_params, sizeof(*p_params));
}

uint16_t rtk_bt_le_cs_procedure_enable(rtk_bt_le_cs_proc_enable_param_t *param)
{
	/* Config_ID: 0 to 3, see Vol 4 Part E 7.8.141. */
	if (param->config_id >= RTK_BT_LE_CS_MAX_CONFIG_NUM) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Parameters_Enable: 0x00 disables, 0x01 enables. */
	if (param->enable != RTK_BT_LE_CS_PROC_ENABLE && param->enable != RTK_BT_LE_CS_PROC_DISABLE) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] proc_enable: conn_handle=%d config_id=%d enable=%d\r\n",
			param->conn_handle, param->config_id, param->enable);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_PROCEDURE_ENABLE,
						   (void *)param, sizeof(rtk_bt_le_cs_proc_enable_param_t));
}

/* ============================ FAE ============================ */

uint16_t rtk_bt_le_cs_read_remote_fae(uint16_t conn_handle)
{
	BT_LOGA("[CSAPI] read_remote_fae: conn_handle=%d\r\n", conn_handle);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_READ_REMOTE_FAE,
						   (void *)&conn_handle, sizeof(conn_handle));
}

uint16_t rtk_bt_le_cs_write_cached_remote_fae(rtk_bt_le_cs_write_fae_param_t *param)
{
	if (!param) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] write_cached_fae: conn_handle=%d\r\n", param->conn_handle);
	cs_trace_fae("write_cached_fae", param->fae_table);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_WRITE_CACHED_REMOTE_FAE,
						   (void *)param, sizeof(rtk_bt_le_cs_write_fae_param_t));
}

/* ============================ CS Test ============================ */

#if defined(RTK_BLE_CS_TEST_SUPPORT) && RTK_BLE_CS_TEST_SUPPORT
uint16_t rtk_bt_le_cs_start_test(const rtk_bt_le_cs_test_param_t *p_param)
{
	if (!p_param) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	/* Main_Mode_Type: 0x01 to 0x03, see Vol 4 Part E 7.8.142. */
	if (p_param->main_mode < RTK_BT_LE_CS_MAIN_MODE_1 || p_param->main_mode > RTK_BT_LE_CS_MAIN_MODE_3) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Sub_Mode_Type: 0x01 to 0x03, 0xFF means unused. */
	if (p_param->sub_mode != RTK_BT_LE_CS_SUB_MODE_UNUSED &&
		(p_param->sub_mode < RTK_BT_LE_CS_SUB_MODE_1 || p_param->sub_mode > RTK_BT_LE_CS_SUB_MODE_3)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* The main mode and sub mode combination shall follow Vol 6 Part H Table 4.11. */
	if (!((p_param->main_mode == RTK_BT_LE_CS_MAIN_MODE_1 && p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED) ||
		  (p_param->main_mode == RTK_BT_LE_CS_MAIN_MODE_2 &&
		   (p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED ||
			p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_1 ||
			p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_3)) ||
		  (p_param->main_mode == RTK_BT_LE_CS_MAIN_MODE_3 &&
		   (p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED ||
			p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_2)))) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Main_Mode_Repetition：0x00 ~ 0x03 */
	if (p_param->main_mode_repetition > 0x03) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Mode_0_Steps：0x01 ~ 0x03 */
	if (p_param->mode_0_steps < 0x01 || p_param->mode_0_steps > 0x03) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Role：0x00 ~ 0x01 */
	if (p_param->role > RTK_BT_LE_CS_ROLE_REFLECTOR) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* RTT_Type：0x00 ~ 0x06 */
	if (p_param->rtt_type > RTK_BT_LE_CS_RTT_TYPE_128BIT_RANDOM) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* CS_SYNC_PHY: 0x01 to 0x03 (1M / 2M / 2M 2BT), see Vol 4 Part E 7.8.142. */
	if (p_param->cs_sync_phy < RTK_BT_LE_CS_SYNC_PHY_1M ||
		p_param->cs_sync_phy > RTK_BT_LE_CS_SYNC_PHY_2M_2BT) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* CS_SYNC_Antenna_Selection: only antenna identifier 0x01 to 0x04 is valid for a CS test,
	 * see Vol 4 Part E 7.8.142. */
	if (p_param->cs_sync_antenna_selection < RTK_BT_LE_CS_TEST_ANTENNA_SEL_ONE ||
		p_param->cs_sync_antenna_selection > RTK_BT_LE_CS_TEST_ANTENNA_SEL_FOUR) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Subevent_Len：1250 us ~ 3.999999 s */
	if (p_param->subevent_len < 1250 || p_param->subevent_len > 3999999) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Subevent_Interval: 0x0000 means a single subevent, otherwise 0x0002 to 0xFFFF. */
	if (p_param->subevent_interval == 0x0001) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Max_Num_Subevents: 0x00 means no restriction, otherwise 0x01 to 0x20. */
	if (p_param->max_num_subevents > 0x20) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Subevent_Interval (0.625 ms units) shall be >= Subevent_Len (us) + T_MES, see
	 * Vol 6 Part B 4.1.4. It is ignored if Max_Num_Subevents is 0x00. */
	if (p_param->subevent_interval != 0 && p_param->max_num_subevents != 0 &&
		(uint32_t)p_param->subevent_interval * 625 < p_param->subevent_len + RTK_BT_LE_CS_T_MES_US) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Transmit_Power_Level: -127 to 20 dBm, 0x7E / 0x7F means minimum / maximum. */
	if (!((p_param->transmit_power_level >= -127 && p_param->transmit_power_level <= 20) ||
		  p_param->transmit_power_level == 0x7E ||
		  p_param->transmit_power_level == 0x7F)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_IP1_Time / T_IP2_Time：0x0A, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x91 */
	if (!cs_is_valid_t_ip_time(p_param->t_ip1_time) || !cs_is_valid_t_ip_time(p_param->t_ip2_time)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_FCS_Time：0x0F, 0x14, 0x1E, 0x28, 0x32, 0x3C, 0x50, 0x64, 0x78, 0x96 */
	if (!cs_is_valid_t_fcs_time(p_param->t_fcs_time)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_PM_Time：0x0A, 0x14, 0x28 */
	if (!cs_is_valid_t_pm_time(p_param->t_pm_time)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* T_SW_Time：0x00, 0x01, 0x02, 0x04, 0x0A */
	if (!cs_is_valid_t_sw_time(p_param->t_sw_time)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Tone_Antenna_Config_Selection: A1_B1 (0) to A2_B2 (7), see Vol 4 Part E 7.8.142. */
	if (p_param->tone_antenna_config_selection > RTK_BT_LE_CS_TONE_ANTENNA_CONFIG_A2_B2) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* CS_Enhancements: only bit 0 (IPT) is valid. */
	if ((p_param->cs_enhancements_1 & ~0x01) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* SNR_Control: 0x00 to 0x04, 0xFF means not used. */
	if ((p_param->snr_control_initiator > RTK_BT_LE_CS_SNR_CONTROL_30DB &&
		 p_param->snr_control_initiator != RTK_BT_LE_CS_SNR_CONTROL_NOT_USED) ||
		(p_param->snr_control_reflector > RTK_BT_LE_CS_SNR_CONTROL_30DB &&
		 p_param->snr_control_reflector != RTK_BT_LE_CS_SNR_CONTROL_NOT_USED)) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Channel_Map_Repetition：0x01 ~ 0xFF */
	if (p_param->channel_map_repetition < 0x01) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Override_Config: only bit 0, bit 2 to bit 8 and bit 10 are valid, bit 1 and bit 9 are reserved. */
	if ((p_param->override_config & ~0x05FD) != 0) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	if (p_param->override_config & 0x0001) {
		/* Channel_Length: 0x01 to 0x48. */
		if (p_param->ov0.set.num_channels < 0x01 ||
			p_param->ov0.set.num_channels > RTK_BT_LE_CS_MAX_OVERRIDE_CHANNELS) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
	} else {
		/* Channel_Map: same format as the ChM field of LL_CS_CONFIG_REQ. */
		if (!cs_is_valid_chmap(p_param->ov0.not_set.channel_map)) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
		/* Channel_Selection_Type: 0x00 to 0x01. */
		if (p_param->ov0.not_set.channel_selection_type > RTK_BT_LE_CS_CHSEL_TYPE_3C) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
		/* Ch3c_Shape and Ch3c_Jump are ignored unless the selection type is #3c. */
		if (p_param->ov0.not_set.channel_selection_type == RTK_BT_LE_CS_CHSEL_TYPE_3C &&
			(p_param->ov0.not_set.ch3c_shape > RTK_BT_LE_CS_CH3C_SHAPE_X ||
			 p_param->ov0.not_set.ch3c_jump < 0x02 || p_param->ov0.not_set.ch3c_jump > 0x08)) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
	}
	/* Bit 2: Main_Mode_Steps 0x01 to 0xFF, the bit may only be set if Sub_Mode_Type is not Unused. */
	if (p_param->override_config & 0x0004) {
		if (p_param->sub_mode == RTK_BT_LE_CS_SUB_MODE_UNUSED || p_param->ov2_main_mode_steps < 0x01) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
	}
	/* Bit 3: T_PM_Tone_Ext 0x00 to 0x04. */
	if ((p_param->override_config & 0x0008) && p_param->ov3_t_pm_tone_ext > RTK_BT_LE_CS_TEST_TONE_EXT_REPETITIVE) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Bit 4: Antenna_Path_Permutation_Index 0x00 to 0x17, 0xFF means loop through all indices. */
	if ((p_param->override_config & 0x0010) &&
		p_param->ov4_tone_antenna_permutation > 0x17 && p_param->ov4_tone_antenna_permutation != 0xFF) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	if (p_param->override_config & 0x0040) {
		/* Bit 6: SS_Marker1_Position 0 to 63 (0 to 28 for a 32-bit sounding sequence). */
		if (p_param->ov6_ss_marker1_position > 63 ||
			(p_param->rtt_type == RTK_BT_LE_CS_RTT_TYPE_32BIT_SOUNDING && p_param->ov6_ss_marker1_position > 28)) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
		/* SS_Marker2_Position 67 to 92, 0xFF means not present (67 to 92 is required for a 96-bit sounding sequence). */
		if ((p_param->ov6_ss_marker2_position < 67 || p_param->ov6_ss_marker2_position > 92) &&
			(p_param->ov6_ss_marker2_position != 0xFF || p_param->rtt_type == RTK_BT_LE_CS_RTT_TYPE_96BIT_SOUNDING)) {
			return RTK_BT_ERR_PARAM_INVALID;
		}
	}
	/* Bit 7: SS_Marker_Value 0x00 to 0x02. */
	if ((p_param->override_config & 0x0080) && p_param->ov7_ss_marker_value > RTK_BT_LE_CS_TEST_SS_MARKER_VAL_LOOP) {
		return RTK_BT_ERR_PARAM_INVALID;
	}
	/* Bit 8: CS_SYNC_Payload_Pattern 0x00 to 0x07, 0x80 means use CS_SYNC_User_Payload. */
	if ((p_param->override_config & 0x0100) &&
		p_param->ov8_cs_sync_payload_pattern > RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_01010101 &&
		p_param->ov8_cs_sync_payload_pattern != RTK_BT_LE_CS_TEST_PAYLOAD_PATTERN_USER) {
		return RTK_BT_ERR_PARAM_INVALID;
	}

	BT_LOGA("[CSAPI] start_test: main_mode=%d sub_mode=%d main_rep=%d mode0_steps=%d role=%d rtt=%d phy=%d ant=%d\r\n",
			p_param->main_mode, p_param->sub_mode, p_param->main_mode_repetition, p_param->mode_0_steps,
			p_param->role, p_param->rtt_type, p_param->cs_sync_phy, p_param->cs_sync_antenna_selection);
	BT_LOGA("[CSAPI] start_test: subevent_len=%u subevent_interval=%d max_num_subevents=%d tx_power=%d\r\n",
			(uint32_t)p_param->subevent_len, p_param->subevent_interval, p_param->max_num_subevents,
			(int)p_param->transmit_power_level);
	BT_LOGA("[CSAPI] start_test: t_ip1=0x%02x t_ip2=0x%02x t_fcs=0x%02x t_pm=0x%02x t_sw=0x%02x tone_ant=%d enh=0x%02x snr_i=%d snr_r=%d\r\n",
			p_param->t_ip1_time, p_param->t_ip2_time, p_param->t_fcs_time, p_param->t_pm_time,
			p_param->t_sw_time, p_param->tone_antenna_config_selection, p_param->cs_enhancements_1,
			p_param->snr_control_initiator, p_param->snr_control_reflector);
	BT_LOGA("[CSAPI] start_test: drbg_nonce=0x%04x chmap_rep=%d override_config=0x%04x\r\n",
			p_param->drbg_nonce, p_param->channel_map_repetition, p_param->override_config);
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_START_TEST,
						   (void *)p_param, sizeof(*p_param));
}

uint16_t rtk_bt_le_cs_stop_test(void)
{
	BT_LOGA("[CSAPI] stop_test: no parameter\r\n");
	return rtk_bt_send_cmd(RTK_BT_LE_GP_CS, RTK_BT_LE_CS_ACT_STOP_TEST, NULL, 0);
}
#endif /* RTK_BLE_CS_TEST_SUPPORT */

#endif /* RTK_BLE_6_0_CS_SUPPORT */
