#if defined(CONFIG_BT_DTM_TEST)
#include <string.h>
#include <errno.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/net/buf.h>
#include <zephyr/sys/byteorder.h>

int le_dtm_receiver_test_v1(uint8_t rx_channel)
{
	struct bt_hci_cp_le_rx_test *rx_test_v1 = NULL;
	struct net_buf *buf;

	if (rx_channel > 0x27) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_RX_TEST, sizeof(*rx_test_v1));
	if (!buf) {
		return -ENOBUFS;
	}

	rx_test_v1 = net_buf_add(buf, sizeof(*rx_test_v1));
	rx_test_v1->rx_ch = rx_channel;

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_RX_TEST, buf, NULL);
}

int le_dtm_receiver_test_v2(uint8_t rx_channel,
							uint8_t phy,
							uint8_t modulation_index)
{
	struct bt_hci_cp_le_enh_rx_test *rx_test_v2 = NULL;
	struct net_buf *buf;

	if (rx_channel > 0x27) {
		return -EINVAL;
	}

	if (phy < 0x1 || phy > 0x3) {
		return -EINVAL;
	}

	if (modulation_index > 0x1) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_ENH_RX_TEST, sizeof(*rx_test_v2));
	if (!buf) {
		return -ENOBUFS;
	}

	rx_test_v2 = net_buf_add(buf, sizeof(*rx_test_v2));
	rx_test_v2->rx_ch = rx_channel;
	rx_test_v2->phy = phy;
	rx_test_v2->mod_index = modulation_index;

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_ENH_RX_TEST, buf, NULL);
}

int le_dtm_receiver_test_v3(uint8_t rx_channel,
							uint8_t phy,
							uint8_t modulation_index,
							uint8_t expected_cte_length,
							uint8_t expected_cte_type,
							uint8_t slot_durations,
							uint8_t switching_pattern_length,
							uint8_t *p_antenna_ids)
{
	struct bt_hci_cp_le_rx_test_v3 *rx_test_v3 = NULL;
	struct net_buf *buf;

	if (!p_antenna_ids) {
		return -EINVAL;
	}

	if (rx_channel > 0x27) {
		return -EINVAL;
	}

	if (phy < 0x1 || phy > 0x3) {
		return -EINVAL;
	}

	if (modulation_index > 0x1) {
		return -EINVAL;
	}

	/* The Constant Tone Extension shall only be present on the LE Uncoded PHYs
	 * (Core Spec Vol 6 Part F 4.1.7), so CTE is invalid on LE Coded PHY. */
	if (expected_cte_length != 0x0 && phy > 0x02) {
		return -EINVAL;
	}

	if (expected_cte_length != 0x0 && (expected_cte_length < 0x2 || expected_cte_length > 0x14)) {
		return -EINVAL;
	}

	if (expected_cte_type > 0x2) {
		return -EINVAL;
	}

	if (slot_durations == 0x0 || slot_durations > 0x2) {
		return -EINVAL;
	}

	if (switching_pattern_length < 0x2 || switching_pattern_length > 0x4B) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_RX_TEST_V3, sizeof(*rx_test_v3) + switching_pattern_length);
	if (!buf) {
		return -ENOBUFS;
	}

	rx_test_v3 = net_buf_add(buf, sizeof(*rx_test_v3));
	rx_test_v3->rx_ch = rx_channel;
	rx_test_v3->phy = phy;
	rx_test_v3->mod_index = modulation_index;
	rx_test_v3->expected_cte_len = expected_cte_length;
	rx_test_v3->expected_cte_type = expected_cte_type;
	rx_test_v3->slot_durations = slot_durations;
	rx_test_v3->switch_pattern_len = switching_pattern_length;

	uint8_t *ant_ids = net_buf_add(buf, switching_pattern_length);
	memcpy(ant_ids, p_antenna_ids, switching_pattern_length);

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_RX_TEST_V3, buf, NULL);
}

int le_dtm_transmitter_test_v1(uint8_t tx_channel,
							   uint8_t test_data_length,
							   uint8_t packet_payload)
{
	struct bt_hci_cp_le_tx_test *tx_test_v1 = NULL;
	struct net_buf *buf;

	if (tx_channel > 0x27) {
		return -EINVAL;
	}

	if (packet_payload > 0x07) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_TX_TEST, sizeof(*tx_test_v1));
	if (!buf) {
		return -ENOBUFS;
	}

	tx_test_v1 = net_buf_add(buf, sizeof(*tx_test_v1));
	tx_test_v1->tx_ch = tx_channel;
	tx_test_v1->test_data_len = test_data_length;
	tx_test_v1->pkt_payload = packet_payload;

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_TX_TEST, buf, NULL);
}

int le_dtm_transmitter_test_v2(uint8_t tx_channel,
							   uint8_t test_data_length,
							   uint8_t packet_payload,
							   uint8_t phy)
{
	struct bt_hci_cp_le_enh_tx_test *tx_test_v2 = NULL;
	struct net_buf *buf;

	if (tx_channel > 0x27) {
		return -EINVAL;
	}

	if (packet_payload > 0x07) {
		return -EINVAL;
	}

	if (phy == 0 || phy > 0x04) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_ENH_TX_TEST, sizeof(*tx_test_v2));
	if (!buf) {
		return -ENOBUFS;
	}

	tx_test_v2 = net_buf_add(buf, sizeof(*tx_test_v2));
	tx_test_v2->tx_ch = tx_channel;
	tx_test_v2->test_data_len = test_data_length;
	tx_test_v2->pkt_payload = packet_payload;
	tx_test_v2->phy = phy;

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_ENH_TX_TEST, buf, NULL);
}

int le_dtm_transmitter_test_v3(uint8_t tx_channel,
							   uint8_t test_data_length,
							   uint8_t packet_payload,
							   uint8_t phy,
							   uint8_t cte_length,
							   uint8_t cte_type,
							   uint8_t switching_pattern_length,
							   uint8_t *p_antenna_ids)
{
	struct bt_hci_cp_le_tx_test_v3 *tx_test_v3 = NULL;
	struct net_buf *buf;

	if (!p_antenna_ids) {
		return -EINVAL;
	}

	if (tx_channel > 0x27) {
		return -EINVAL;
	}

	if (packet_payload > 0x07) {
		return -EINVAL;
	}

	if (phy == 0 || phy > 0x04) {
		return -EINVAL;
	}

	/* The Constant Tone Extension shall only be present on the LE Uncoded PHYs
	 * (Core Spec Vol 6 Part F 4.1.7), so CTE is invalid on LE Coded PHY. */
	if (cte_length != 0x0 && phy > 0x02) {
		return -EINVAL;
	}

	if (cte_length != 0x0 && (cte_length < 0x2 || cte_length > 0x14)) {
		return -EINVAL;
	}

	if (cte_type > 0x2) {
		return -EINVAL;
	}

	if (switching_pattern_length < 0x2 || switching_pattern_length > 0x4B) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_TX_TEST_V3, sizeof(*tx_test_v3) + switching_pattern_length);
	if (!buf) {
		return -ENOBUFS;
	}

	tx_test_v3 = net_buf_add(buf, sizeof(*tx_test_v3));
	tx_test_v3->tx_ch = tx_channel;
	tx_test_v3->test_data_len = test_data_length;
	tx_test_v3->pkt_payload = packet_payload;
	tx_test_v3->phy = phy;
	tx_test_v3->cte_len = cte_length;
	tx_test_v3->cte_type = cte_type;
	tx_test_v3->switch_pattern_len = switching_pattern_length;

	uint8_t *ant_ids = net_buf_add(buf, switching_pattern_length);
	memcpy(ant_ids, p_antenna_ids, switching_pattern_length);

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_TX_TEST_V3, buf, NULL);
}

int le_dtm_transmitter_test_v4(uint8_t tx_channel,
							   uint8_t test_data_length,
							   uint8_t packet_payload,
							   uint8_t phy,
							   uint8_t cte_length,
							   uint8_t cte_type,
							   uint8_t switching_pattern_length,
							   uint8_t *p_antenna_ids,
							   int8_t tx_power_level)
{
	struct bt_hci_cp_le_tx_test_v4 *tx_test_v4 = NULL;
	struct net_buf *buf;

	if (!p_antenna_ids) {
		return -EINVAL;
	}

	if (tx_channel > 0x27) {
		return -EINVAL;
	}

	if (packet_payload > 0x07) {
		return -EINVAL;
	}

	if (phy == 0 || phy > 0x04) {
		return -EINVAL;
	}

	/* The Constant Tone Extension shall only be present on the LE Uncoded PHYs
	 * (Core Spec Vol 6 Part F 4.1.7), so CTE is invalid on LE Coded PHY. */
	if (cte_length != 0x0 && phy > 0x02) {
		return -EINVAL;
	}

	if (cte_length != 0x0 && (cte_length < 0x2 || cte_length > 0x14)) {
		return -EINVAL;
	}

    if (cte_type > 0x2) {
		return -EINVAL;
	}

	if (switching_pattern_length < 0x2 || switching_pattern_length > 0x4B) {
		return -EINVAL;
	}

	buf = bt_hci_cmd_create(BT_HCI_OP_LE_TX_TEST_V4,
							sizeof(*tx_test_v4) + switching_pattern_length +
							sizeof(struct bt_hci_cp_le_tx_test_v4_tx_power));
	if (!buf) {
		return -ENOBUFS;
	}

	tx_test_v4 = net_buf_add(buf, sizeof(*tx_test_v4));
	tx_test_v4->tx_ch = tx_channel;
	tx_test_v4->test_data_len = test_data_length;
	tx_test_v4->pkt_payload = packet_payload;
	tx_test_v4->phy = phy;
	tx_test_v4->cte_len = cte_length;
	tx_test_v4->cte_type = cte_type;
	tx_test_v4->switch_pattern_len = switching_pattern_length;

	uint8_t *ant_ids = net_buf_add(buf, switching_pattern_length);
	memcpy(ant_ids, p_antenna_ids, switching_pattern_length);

	/* TX_Power_Level follows the variable length antenna IDs */
	struct bt_hci_cp_le_tx_test_v4_tx_power *tx_power = net_buf_add(buf, sizeof(*tx_power));
	tx_power->tx_power = tx_power_level;

	return bt_hci_cmd_send_sync(BT_HCI_OP_LE_TX_TEST_V4, buf, NULL);
}

int le_dtm_test_end(uint16_t *num_packets)
{
	int err;
	struct net_buf *rsp;
	struct bt_hci_rp_le_test_end *end;

	if (!num_packets) {
		return -EINVAL;
	}

	err = bt_hci_cmd_send_sync(BT_HCI_OP_LE_TEST_END, NULL, &rsp);
	if (err) {
		return err;
	}

	if (rsp->len < sizeof(*end)) {
		net_buf_unref(rsp);
		return -EIO;
	}

	end = (void *)rsp->data;
	*num_packets = sys_le16_to_cpu(end->rx_pkt_count);

	net_buf_unref(rsp);

	return 0;
}
#endif
