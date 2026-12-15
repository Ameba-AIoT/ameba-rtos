#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include <string.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <signal.h>
#include <poll.h>

#include <rtw_cli_api.h>
#include <rtw_cli_wifi_types.h>
#include <rtw_cli_netlink.h>
#include <whc_def.h>
#include <whc_host_rtw_cli_api.h>
#include <whc_host_netlink.h>

int num_of_ap = 0;
int num_of_ap_index = 0;
struct rtw_scan_result *scan_results = NULL;
int direct_cli_cmd = 0;

static uint8_t mpfrag_buf[WHC_MP_FRAG_NUM * WHC_MP_FRAG_SIZE];
static int mpfrag_received = 0;

struct rtw_cli_netlink_global *global = NULL;


/* Define API handler */
const struct cmd_func_t rtw_cli_cmd_handlers[] = {
	{"getmac",          rtw_cli_cmd_getmac, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_GET_MAC_ADDR},
	{"setmac",          rtw_cli_cmd_setmac, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_MAC_ADDR},
	{"phy_stats",       rtw_cli_cmd_phy_stats, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_GET_PHY_STATS},
	{"traffic_stats",   rtw_cli_cmd_traffic_stats, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_GET_TRAFFIC_STATS},
	{"set_network",     rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"list_networks",   rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"select_network",  rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"remove_network",  rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"disconnect",      rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"status",          rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"wpas_cmd",        rtw_cli_cmd_set_network, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_UTIL, WHC_WPA_OPS_UTIL_SET_NETWORK},
	{"scan",            rtw_cli_cmd_scan, API_WIFI_DO_SCAN, WHC_WPA_OPS_CUSTOM_API, WHC_WPA_OPS_CUSTOM_API_SCAN},
	{"scan_result",     rtw_cli_cmd_scan_result, API_WIFI_SCAN_RESULT, 0, 0},
	{"join_event",      rtw_cli_cmd_get_join_status, API_WIFI_GET_JOIN_EVENT, 0, 0},
	{"wpason",          rtw_cli_cmd_wpas_on, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_CUSTOM_API, WHC_WPA_OPS_CUSTOM_API_INIT_WPAS_STD},
	{"wifion",          rtw_cli_cmd_wifi_on, API_WIFI_SEND_TO_DEV, WHC_WPA_OPS_CUSTOM_API, WHC_WPA_OPS_CUSTOM_API_WIFION},
	{"iwpriv",          rtw_cli_cmd_mp, API_WIFI_MP, 0, 0},
	{"dbg",             rtw_cli_cmd_dbg, API_WIFI_DBG, 0, 0},
	{NULL, NULL, 0, 0},
};


/* Define EVENT */
const struct event_func_t rtw_cli_event_handlers[] = {
	{WHC_WPA_OPS_EVENT_SCANING, MSG_EVENT_SCANING, NULL},
	{WHC_WPA_OPS_EVENT_SCAN_COMPLETE, MSG_EVENT_SCAN_COMPLETE, event_handler_scan_complete},
	{WHC_WPA_OPS_EVENT_JOIN_STATUS, MSG_EVENT_JOIN_STATUS, event_handler_join_status},
	{0, 0, NULL},
};


void parse_arguments(char *input, char args[MAX_ARG_COUNT][MAX_ARG_LENGTH], int *arg_count)
{
	char *token;
	*arg_count = 0;

	token = strtok(input, " ");
	while (token != NULL) {
		if (*arg_count < MAX_ARG_COUNT) {
			strncpy(args[*arg_count], token, MAX_ARG_LENGTH - 1);
			args[*arg_count][MAX_ARG_LENGTH - 1] = '\0';
			(*arg_count)++;
		}
		token = strtok(NULL, " ");
	}
}


void rtw_cli_host_cmd_hdl(char *input)
{
	char *args[MAX_INPUT_SIZE / 2];
	int arg_count = 0;
	uint8_t idx = 0;
	char *ptr = input;
	char *space;

	while (*ptr != '\0') {
		while (*ptr == ' ') {
			ptr++;
		}

		if (*ptr == '\0') {
			break;
		}

		if (arg_count >= (MAX_INPUT_SIZE / 2)) {
			break;
		}

		args[arg_count++] = ptr;

		space = strchr(ptr, ' ');

		if (space != NULL) {
			*space = '\0';
			ptr = space + 1;
		} else {
			break;
		}
	}

	if (arg_count == 0) {
		return;
	}

	for (int idx = 0; rtw_cli_cmd_handlers[idx].cmd != NULL; idx++) {
		if (strcmp(args[0], rtw_cli_cmd_handlers[idx].cmd) == 0) {
			if (rtw_cli_cmd_handlers[idx].handler) {
				u8 api_id = rtw_cli_cmd_handlers[idx].api_id;
				u32 cmd_category = rtw_cli_cmd_handlers[idx].cmd_category;
				u8 cmd_id = rtw_cli_cmd_handlers[idx].cmd_id;

				rtw_cli_cmd_handlers[idx].handler(arg_count, args, api_id,
												  cmd_category, cmd_id);
			} else {
				printf("Command '%s' is not implemented.\n", args[0]);
			}
			return;
		}
	}

	printf("Unknown command: %s\n", args[0]);

}


/* enum rtw_rate code: legacy = 500 kbps units, 0x70/0x80/0x90 + n = HT/VHT/HE MCSn, 0 = not available */
static void rate_to_str(uint8_t rate, char *out, size_t size)
{
	if (rate == 0) {
		snprintf(out, size, "-");
	} else if (rate < 0x70) {
		snprintf(out, size, "%d.%dM", rate / 2, (rate % 2) * 5);
	} else if (rate < 0x80) {
		snprintf(out, size, "MCS%d", rate - 0x70);
	} else if (rate < 0x90) {
		snprintf(out, size, "VHT-MCS%d", rate - 0x80);
	} else if (rate < 0xa0) {
		snprintf(out, size, "HE-MCS%d", rate - 0x90);
	} else {
		snprintf(out, size, "0x%02x", rate);
	}
}

void whc_cmd_handle_rx_payload(char *pos, int len, int api_id,
							   int chunk_index, char last_chunk)
{
	uint32_t whc_event;
	int idx = 0;
	uint8_t mpfrag_idx;

	if (api_id == API_WIFI_SCAN_RESULT) {
		whc_cmd_handle_rx_print_scan_result(pos, chunk_index, last_chunk);

	} else {
		whc_event = *(uint32_t *)pos;
		if (whc_event == WHC_WPA_OPS_UTIL) {
			pos = pos + sizeof(uint32_t);
			switch (*pos) {
			case WHC_WPA_OPS_UTIL_GET_MAC_ADDR:
				printf("\nMACADDR(idx: %d) %02x:%02x:%02x:%02x:%02x:%02x\n",
					   (u8)pos[1], (u8)pos[2], (u8)pos[3], (u8)pos[4],
					   (u8)pos[5], (u8)pos[6], (u8)pos[7]);
				break;
			case WHC_WIFI_TEST_GET_IP:
				printf("\nIP ADDR %d.%d.%d.%d\n", pos[1], pos[2], pos[3], pos[4]);
				break;
			case WHC_WPA_OPS_UTIL_LIST_NETWORK:
				whc_cmd_handle_rx_list_network(pos);
				break;
			case WHC_WPA_OPS_UTIL_GET_STATUS:
				whc_cmd_handle_rx_get_status(pos);
				break;
			case WHC_WPA_OPS_UTIL_GET_PHY_STATS:
				/* pos: [cmd_id][idx][ret][rssi][data_rssi][beacon_rssi][snr] */
				if (pos[2]) {
					printf("\nPHY_STATS(idx: %d) get fail\n", (u8)pos[1]);
				} else if ((u8)pos[1] == RTW_CLI_PHY_STATS_COMMON_IDX) {
					/* common: [cca_clm][edcca_clm][clm_channel][idle_noise] */
					printf("\nPHY_STATS(common) cca_clm %u edcca_clm %u clm_channel %u idle_noise %d\n",
						   (u8)pos[3], (u8)pos[4], (u8)pos[5], (int8_t)pos[6]);
				} else {
					printf("\nPHY_STATS(idx: %d) rssi %d data_rssi %d beacon_rssi %d snr %d\n",
						   (u8)pos[1], (int8_t)pos[3], (int8_t)pos[4], (int8_t)pos[5], (int8_t)pos[6]);
				}
				break;
			case WHC_WPA_OPS_UTIL_GET_TRAFFIC_STATS:
				/* pos: [cmd_id][idx][ret][rx_packets(4)][tx_packets(4)][rx_rate][tx_rate] */
				if (pos[2]) {
					printf("\nTRAFFIC_STATS(idx: %d) get fail\n", (u8)pos[1]);
				} else {
					uint32_t rx_pkts, tx_pkts;
					char rx_rate[16], tx_rate[16];

					memcpy(&rx_pkts, pos + 3, 4);
					memcpy(&tx_pkts, pos + 7, 4);
					rate_to_str((u8)pos[11], rx_rate, sizeof(rx_rate));
					rate_to_str((u8)pos[12], tx_rate, sizeof(tx_rate));
					printf("\nTRAFFIC_STATS(idx: %d) rx_packets %u tx_packets %u rx_rate %s tx_rate %s\n",
						   (u8)pos[1], rx_pkts, tx_pkts, rx_rate, tx_rate);
				}
				break;
			case WHC_WPA_OPS_UTIL_OFLD_RESULT:
				whc_cmd_handle_wpas_ofld_result(pos, len);
			default:
				break;
			}
		} else if (whc_event == WHC_WPA_OPS_EVENT) {
			pos = pos + sizeof(uint32_t);
			for (idx = 0; rtw_cli_event_handlers[idx].wifi_event != 0; idx++) {
				if (*pos == rtw_cli_event_handlers[idx].wifi_event) {
					if (rtw_cli_event_handlers[idx].event_msg != NULL) {
						printf("\n%s \n", rtw_cli_event_handlers[idx].event_msg);
					}

					if (rtw_cli_event_handlers[idx].handler) {
						rtw_cli_event_handlers[idx].handler(pos + 1);
					}
				}
			}
		} else if (whc_event == WHC_WIFI_TEST) {
			pos = pos + sizeof(uint32_t);
			if (*pos == WHC_WIFI_TEST_MP) {
				mpfrag_idx = *(uint8_t *)(pos + 1);
				if (mpfrag_idx >= WHC_MP_FRAG_NUM) {
					printf("mp result: invalid mpfrag_idx %d\n", mpfrag_idx);
				} else {
					memcpy(mpfrag_buf + mpfrag_idx * WHC_MP_FRAG_SIZE, pos + 2, WHC_MP_FRAG_SIZE);
					mpfrag_received++;
					if (mpfrag_received >= WHC_MP_FRAG_NUM) {
						printf("%s\n", (char *)mpfrag_buf);
					}
				}
			}
		} //End WHC_WPA_OPS_EVENT


	}

}

void sigint_handler(int sig)
{
	printf("\n[INFO] Caught SIGINT (Ctrl+C), cleaning up...\n");

	rtw_cli_deinit_nl_global(global);

	if (global != NULL) {
		free(global);
	}

	exit(0);
}

int main(int argc, char *argv[])
{
	char input_buf[MAX_INPUT_SIZE] = {0};
	int rx_len;
	struct pollfd fds[2];
	int ret = 0;


	global = malloc(sizeof(*global));
	if (global == NULL) {
		return 0;
	}

	memset(global, 0, sizeof(*global));

	ret = rtw_cli_init_nl_global(global);
	if (ret < 0) {
		printf("Failed to create netlink socket");
		return -1;
	}

	signal(SIGINT, sigint_handler);

	fds[0].fd = nl_socket_get_fd(global->nl);
	fds[0].events = POLLIN;  // Monitor for incoming Netlink messages
	fds[1].fd = STDIN_FILENO;
	fds[1].events = POLLIN;  // Monitor for standard input

	if (argc > 1) {
		for (int i = 1; i < argc; i++) {
			strcat(input_buf, argv[i]);
			if (i < argc - 1) {
				strcat(input_buf, " ");
			}
		}
		direct_cli_cmd = 1;

		if (strncmp(input_buf, "iwpriv", 6) == 0) {
			mpfrag_received = 0;
			memset(mpfrag_buf, 0, sizeof(mpfrag_buf));
		}

		printf("CLI: %s\n", input_buf);
		rtw_cli_host_cmd_hdl(input_buf);


		/* iwpriv (mp cmd) loops until all fragments received; other cmds use a single poll with no extra delay. */
		if (strncmp(input_buf, "iwpriv", 6) == 0) {
			while (mpfrag_received < WHC_MP_FRAG_NUM) {
				if (poll(fds, 1, 500) > 0) {
					if (fds[0].revents & POLLIN) {
						rtw_cli_nl_recv(global);
					}
				} else {
					break;
				}
			}
			mpfrag_received = 0;
			memset(mpfrag_buf, 0, sizeof(mpfrag_buf));
		} else {
			if (poll(fds, 1, 500) > 0) {
				if (fds[0].revents & POLLIN) {
					rtw_cli_nl_recv(global);
				}
			}
		}

		rtw_cli_deinit_nl_global(global);
		free(global);

		return 0;
	}

	printf("Waiting for message from kernel or input command from user space\n");

	printf("> ");
	fflush(stdout);

	while (1) {

		int ret = poll(fds, 2, -1);  // Block until a file descriptor is ready
		if (ret > 0) {
			if (fds[0].revents & POLLIN) {
				rtw_cli_nl_recv(global);
			}
			if (fds[1].revents & POLLIN) {
				if (fgets(input_buf, sizeof(input_buf), stdin) != NULL) {
					input_buf[strcspn(input_buf, "\n")] = 0; // Remove newline
					if (strcmp(input_buf, "exit") == 0) {
						break;
					}
					if (strncmp(input_buf, "iwpriv", 6) == 0) {
						mpfrag_received = 0;
						memset(mpfrag_buf, 0, sizeof(mpfrag_buf));
					}
					rtw_cli_host_cmd_hdl(input_buf);
					printf("> ");
					fflush(stdout);
				}
			}
		} else {
			perror("poll error");
			break;
		}
		memset(input_buf, 0, MAX_INPUT_SIZE);
	}

	rtw_cli_deinit_nl_global(global);
	free(global);

	return 0;
}
