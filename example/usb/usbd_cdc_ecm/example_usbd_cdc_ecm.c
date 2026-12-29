/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Includes ------------------------------------------------------------------*/

#include <platform_autoconf.h>
#include "platform_stdlib.h"
#include "basic_types.h"
#include "usbd_cdc_ecm.h"
#include "os_wrapper.h"
/* The USB Ethernet interface of the network stack, see usb_eth_itf.h, and its frame path */
#include "usb_eth_adapter.h"
#include "usb_eth_itf.h"
#include "atcmd_service.h"
#include "usb_app.h"
#include "example_usbd_cdc_ecm.h"

/* Private defines -----------------------------------------------------------*/

// Endpoint address
#if defined(CONFIG_AMEBAGREEN2) || defined(CONFIG_RLE1509)
#define CDC_ECM_BULK_IN_EP                        0x82U
#define CDC_ECM_BULK_OUT_EP                       0x02U
#else
#define CDC_ECM_BULK_IN_EP                        0x81U
#define CDC_ECM_BULK_OUT_EP                       0x02U
#endif
#define CDC_ECM_INTR_IN_EP                        0x83U

// This configuration is used to enable a thread to check hotplug event
// and reset USB stack to avoid memory leak, only for example.
// while test suspend/resume, hotplug should be disabled
#define CDC_ECM_HOTPLUG                           1

#define CDC_ECM_TX_DEBUG                          0

// Thread priorities
#define CDC_ECM_INIT_THREAD_PRIORITY              5
#define CDC_ECM_LINK_STATE_THREAD_PRIORITY        4
#define CDC_ECM_HOTPLUG_THREAD_PRIORITY           8

// Thread stack sizes
#define CDC_ECM_INIT_THREAD_STACK_SIZE            1024U
#define CDC_ECM_HOTPLUG_THREAD_STACK_SIZE         1024U
#define CDC_ECM_LINK_STATE_THREAD_STACK_SIZE      1600U
#define CDC_ECM_RX_TASK_STACK_SIZE                1280U

// USB ECM Device IP Configuration
#define CDC_ECM_IP_ADDR0                          192
#define CDC_ECM_IP_ADDR1                          168
#define CDC_ECM_IP_ADDR2                          45
#define CDC_ECM_IP_ADDR3                          1

#define CDC_ECM_NETMASK_ADDR0                     255
#define CDC_ECM_NETMASK_ADDR1                     255
#define CDC_ECM_NETMASK_ADDR2                     255
#define CDC_ECM_NETMASK_ADDR3                     0

#define CDC_ECM_GW_ADDR0                          192
#define CDC_ECM_GW_ADDR1                          168
#define CDC_ECM_GW_ADDR2                          45
#define CDC_ECM_GW_ADDR3                          1

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

static int ecm_eth_transmit(const u8 *buf, u32 len, u8 block);

static int ecm_cb_init(void);
static int ecm_cb_deinit(void);
static int ecm_cb_setup(usb_setup_req_t *req, u8 *buf);
static int ecm_cb_received(u8 *buf, u32 Len);
static void ecm_cb_status_changed(u8 old_status, u8 status);
static int ecm_cmd(u16 argc, char *argv[]);
static void ecm_atcmd(u16 argc, char **argv);

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "ECM";

/* TX of the USB Ethernet interface, registered with the adapter while the app runs */
static const usb_eth_func_ops_t ecm_eth_ops = {
	.transmit = ecm_eth_transmit,
};

static u8 ecm_dhcp_server_started = 0;
/*
 * dongle_mac: MAC address reported to the USB host side of the CDC-ECM link.
 * It is passed in through cdc_ecm_class_cfg and advertised through the ECM functional descriptor
 * (iMACAddress string), so the host's virtual Ethernet adapter is assigned this MAC.
 * In other words, it identifies the "host-facing" end of the USB Ethernet dongle.
 */
static const u8 dongle_mac[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
/*
 * dhcp_server_mac: MAC address of the device's own USB Ethernet interface.
 * It is set with usb_eth_itf_set_mac() in ecm_link_change_thread() before the
 * DHCP server is started, so it is the source MAC for frames the device sends to the
 * host (DHCP offers, ARP replies, gateway traffic). This is the "device-facing" end.
 *
 * Note: dongle_mac and dhcp_server_mac must differ (here only the last byte: 0x55 vs
 * 0x56) so the two ends of the point-to-point USB Ethernet link have distinct MACs.
 */
static const u8 dhcp_server_mac[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x56};
static __IO u8 ecm_link_disconnected = 0;

static const usbd_cdc_ecm_cb_t ecm_cb = {
	.init = ecm_cb_init,
	.deinit = ecm_cb_deinit,
	.setup = ecm_cb_setup,
	.received = ecm_cb_received,
	.status_changed = ecm_cb_status_changed,
};

static const usbd_cdc_ecm_config_t cdc_ecm_class_cfg = {
	.bulk_in_addr  = CDC_ECM_BULK_IN_EP,
	.bulk_out_addr = CDC_ECM_BULK_OUT_EP,
	.intr_in_addr  = CDC_ECM_INTR_IN_EP,
	.mac = dongle_mac,
	/* RX calls the network input synchronously; recheck the stack if its callback path changes. */
	.rx_task_stack_size = CDC_ECM_RX_TASK_STACK_SIZE,
	/* Use class defaults for the remaining fields. */
};

static const usbd_config_t ecm_cfg = {
	.info = {
		.prod_str = "Realtek CDC ECM Device",
	},
	.isr_priority = INT_PRI_MIDDLE,
	.ext_intr_enable = USBD_SOF_INTR,
#if defined(CONFIG_AMEBASMART)
	.nptx_max_epmis_cnt = 1U,
#elif defined(CONFIG_AMEBAGREEN2)
	.rx_fifo_depth = 692U,
	.ptx_fifo_depth = {0U, 256U, 32U, 0U, 0U, },
#elif defined(CONFIG_RLE1509)
	.rx_fifo_depth = 656U,
	.ptx_fifo_depth = {0U, 256U, 32U, 0U, 0U, },
#elif defined (CONFIG_AMEBAPRO3)
	/*DFIFO total 2232 DWORD, resv 8 DWORD for DMA addr and EP0 fixed 256 DWORD*/
	.rx_fifo_depth = 1664U,
	.ptx_fifo_depth = {256U, 32U, 16U, },
#endif
};

#if CDC_ECM_TX_DEBUG
/*
 * USB ECM Network Packet: DHCP Offer
 * Total Size: 368 Bytes
 * Description: A DHCP Offer packet sent from the server (Router) to the client.
 */
static const uint8_t ecm_dhcp_offer_pkt[368] = {
	/* --- Ethernet Header (14 Bytes) --- */
	0x11, 0x22, 0x33, 0x44, 0x55, 0x66,  // Dest MAC: Client (00:11:22:33:44:55)
	0x78, 0x11, 0xDC, 0x55, 0x6A, 0x56, // Src MAC: Server (78:11:DC:55:6A:56)
	0x08, 0x00,                         // EtherType: IPv4 (0x0800)

	/* --- IP Header (20 Bytes) --- */
	0x45,                               // Version (4) & IHL (5)
	0x00,                               // DSCP & ECN
	0x01, 0x62,                         // Total Length: 354 bytes (IP Payload)
	0xBE, 0xCD,                         // Identification
	0x00, 0x00,                         // Flags & Fragment Offset
	0x40,                               // TTL: 64
	0x11,                               // Protocol: UDP (17)
	0xFB, 0x09,                         // Header Checksum
	0xC0, 0xA8, 0x1F, 0x01,             // Src IP: 192.168.31.1
	0xC0, 0xA8, 0x1F, 0x62,             // Dest IP: 192.168.31.98

	/* --- UDP Header (8 Bytes) --- */
	0x00, 0x43,                         // Src Port: 67 (DHCP Server)
	0x00, 0x44,                         // Dest Port: 68 (DHCP Client)
	0x01, 0x4E,                         // Length: 334 bytes
	0xDD, 0xC9,                         // Checksum

	/* --- DHCP Header (Fixed 236 Bytes) --- */
	0x02,                               // Op: DHCP Offer (2)
	0x01,                               // HType: Ethernet
	0x06,                               // HLen: 6
	0x00,                               // Hops: 0
	0x23, 0xEC, 0xE7, 0x3A,             // XID: Transaction ID
	0x00, 0x00,                         // Secs: 0
	0x00, 0x00,                         // Flags: 0
	0xC0, 0xA8, 0x1F, 0x62,             // Client IP (Your IP): 192.168.31.98
	0xC0, 0xA8, 0x1F, 0x01,             // Next Server IP: 192.168.31.1
	0x00, 0x00, 0x00, 0x00,             // Gateway IP: 0.0.0.0
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, // Client MAC Address
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // Padding (Client MAC padding)

	/* --- DHCP sname & file fields (Padding Area) --- */
	/* These 128+ bytes are mostly zero-padding in this packet */
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,

	/* --- DHCP Options (Variable Length) --- */
	0x63, 0x82, 0x53, 0x63,             // Magic Cookie: DHCP Option Start
	0x35, 0x01, 0x02,                   // Option 53: DHCP Offer
	0x36, 0x04, 0xC0, 0xA8, 0x1F, 0x01, // Option 36: Server Identifier (192.168.31.1)
	0x33, 0x04, 0x00, 0x00, 0xA8, 0xC0, // Option 51: Lease Time (43200s / 12h)
	0x3A, 0x04, 0x00, 0x00, 0x54, 0x60, // Option 58: Renewal Time (21600s)
	0x3B, 0x04, 0x00, 0x00, 0x93, 0xA8, // Option 59: Rebinding Time (37800s)
	0x01, 0x04, 0xFF, 0xFF, 0xFF, 0x00, // Option 1: Subnet Mask (255.255.255.0)
	0x1C, 0x04, 0xC0, 0xA8, 0x1F, 0xFF, // Option 28: Broadcast Addr (192.168.31.255)
	0x03, 0x04, 0xC0, 0xA8, 0x1F, 0x01, // Option 3: Router/Gateway (192.168.31.1)
	0x06, 0x04, 0xC0, 0xA8, 0x1F, 0x01, // Option 6: DNS Server (192.168.31.1)

	/* --- Vendor Specific / Hostname Options --- */
	0x2B, 0x11,                         // Option 43: Vendor Specific Info (Len 17)
	0x6D, 0x69, 0x77, 0x69, 0x66, 0x69, // Data: "miwifi"
	0x2D, 0x52, 0x33, 0x2D,             // Data: "-R3-"
	0x32, 0x2E, 0x32, 0x36, 0x2E, 0x33, // Data: "2.26.3"
	0x39,                               // Data: "9"

	0x0C, 0x0D,                         // Option 12: Hostname (Len 13)
	0x4D, 0x69, 0x57, 0x69, 0x46, 0x69, // Data: "MiWiFi"
	0x2D, 0x52, 0x33, 0x2D,             // Data: "-R3-"
	0x73, 0x72, 0x76,                   // Data: "srv"

	0xFF                                // Option 255: End of Options
	// Note: The remaining bytes up to 368 are implicit padding (0x00)
	// required by the USB CDC-ECM frame size or MTU alignment.
};
#endif

#if CDC_ECM_HOTPLUG
static __IO u8 ecm_attach_status = USBD_ATTACH_STATUS_INIT;
static __IO u8 ecm_attach_old_status = USBD_ATTACH_STATUS_INIT;
static rtos_sema_t ecm_attach_status_changed_sema = NULL;
#endif

/* Start/stop state: the link and hotplug threads leave through quit, joined by the stop owner */
static usb_app_ctx_t ecm_app;

/* Serializes the USB stack bring up/tear down against the TX path, taken by the
 * hotplug thread and by ecm_eth_transmit().
 * Created once and never deleted: TX is driven by the network stack thread, which lives as
 * long as the firmware and can not be joined by the example, so there is no point
 * in time at which this mutex is provably unreferenced. ecm_stack_ready is
 * the gate that keeps callers off the stack instead. */
static rtos_mutex_t ecm_state_mutex = NULL;
/* 1: usbd_init() and usbd_cdc_ecm_init() both done, TX allowed. Cleared before any
 * tear down, so a non-zero value also implies ecm_state_mutex is valid.
 * usbd_cdc_ecm_deinit() frees the TX ring buffer, the BULK IN DMA buffer and the
 * TX slot sema, all of which usbd_cdc_ecm_transmit() dereferences; its internal
 * data_alt_setting check only guards the entry and retry points, so under SMP the
 * lwIP thread must be excluded from the whole teardown, not just narrowed. */
static volatile u8 ecm_stack_ready = 0;

/* AT commands "AT+<cmd>=<p1>,<p2>...": the command name is case-sensitive, the parameters are not. Static and used:
   the section, kept by the linker, is the only user, and the name stays local in a usb_drd image */
ATCMD_TABLE_DATA_SECTION
__attribute__((used)) static const log_item_t ecm_cmd_table[] = {
	{"+USBDECM", ecm_atcmd},
};

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/* Take the network down if the link thread brought it up, the netif itself outlives this app */
static void ecm_net_down(void)
{
	if (ecm_dhcp_server_started) {
		RTK_LOGS(TAG, RTK_LOG_INFO, "Stopping USB ECM DHCP Server...\n");

		// 1. Stop DHCP service first
		usb_eth_itf_dhcpd_stop();

		// 2. Bring down network interface (similar to WHC stop ap)
		usb_eth_itf_set_down();
		usb_eth_itf_set_link_down();

		ecm_dhcp_server_started = 0;
		RTK_LOGS(TAG, RTK_LOG_INFO, "DHCP Server stopped\n");
	}
}

static void ecm_link_change_thread(void *param)
{
	bool link_is_up = false;

	UNUSED(param);
	RTK_LOGS(TAG, RTK_LOG_INFO, "Enter link status task!\n");

	while (ecm_app.quit == 0U) {
		link_is_up = usbd_cdc_ecm_get_link_status();

		if (ecm_link_disconnected) {
			ecm_link_disconnected = 0;
			link_is_up = false;
		}

		if (link_is_up && (!ecm_dhcp_server_started)) {
			// RTK_LOGS(TAG, RTK_LOG_INFO, "Starting USB ECM DHCP Server...\n");

			// 1. Set netif MAC address
			usb_eth_itf_set_mac(dhcp_server_mac);
			RTK_LOGS(TAG, RTK_LOG_INFO, "DHCP Server MAC: " USB_ETH_ITF_MAC_FMT "\n", USB_ETH_ITF_MAC_ARG(usb_eth_itf_get_mac()));

			// 2. Set Device IP address
			u32 ip_addr = CONCAT_TO_UINT32(CDC_ECM_IP_ADDR0, CDC_ECM_IP_ADDR1, CDC_ECM_IP_ADDR2, CDC_ECM_IP_ADDR3);
			u32 netmask = CONCAT_TO_UINT32(CDC_ECM_NETMASK_ADDR0, CDC_ECM_NETMASK_ADDR1, CDC_ECM_NETMASK_ADDR2,
										   CDC_ECM_NETMASK_ADDR3);
			u32 gw = CONCAT_TO_UINT32(CDC_ECM_GW_ADDR0, CDC_ECM_GW_ADDR1, CDC_ECM_GW_ADDR2, CDC_ECM_GW_ADDR3);
			usb_eth_itf_set_ip(ip_addr, netmask, gw);

			RTK_LOGS(TAG, RTK_LOG_INFO, "Device IP: %d.%d.%d.%d\n", CDC_ECM_IP_ADDR0, CDC_ECM_IP_ADDR1, CDC_ECM_IP_ADDR2,
					 CDC_ECM_IP_ADDR3);

			// 3. Activate network interface link
			usb_eth_itf_set_link_up();
			usb_eth_itf_set_up();
			usb_eth_itf_set_default(true);

			// 4. Start DHCP server. On failure nothing is marked started,
			//    so the next poll retries the whole sequence: steps 2 and 3 are idempotent
			if (usb_eth_itf_dhcpd_start() != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_ERROR, "DHCP Server start fail\n");
				rtos_time_delay_ms(1000);
				continue;
			}

			ecm_dhcp_server_started = 1;

			RTK_LOGS(TAG, RTK_LOG_INFO, "DHCP Server started\n");
#if CDC_ECM_TX_DEBUG
			/* Task context: the debug DHCP offer goes through the gated TX path */
			if (ecm_eth_transmit((u8 *)ecm_dhcp_offer_pkt, sizeof(ecm_dhcp_offer_pkt), 0) != RTK_SUCCESS) {
				RTK_LOGS(TAG, RTK_LOG_WARN, "DHCP offer TX fail\n");
			}
#endif
		} else if (!link_is_up && ecm_dhcp_server_started) {
			// USB disconnected, stop DHCP server
			ecm_net_down();
		} else {
			rtos_time_delay_ms(1000);
		}
	}

	/* Stop requested: this thread is the only writer of the netif state, so it takes the
	   network down itself before it is joined, i.e. before the USB stack goes away */
	ecm_net_down();
	if (usb_eth_itf_is_default()) {
		/* Hand the default route back to the STA netif, as the USB host examples do on detach */
		usb_eth_itf_set_default(false);
	}
	usb_app_ctx_leave(&ecm_app);
	rtos_task_delete(NULL);
}

/**
  * @brief  Initializes the CDC ECM media layer
  * @retval Status
  */
static int ecm_cb_init(void)
{
	return RTK_SUCCESS;
}

/**
  * @brief  DeInitializes the CDC ECM media layer
  * @retval Status
  */
static int ecm_cb_deinit(void)
{
	return RTK_SUCCESS;
}

/**
  * @brief  Data received over USB OUT endpoint
  * @param  buf: RX buffer
  * @param  length: RX data length (in bytes)
  * @retval Status
  */
static int ecm_cb_received(u8 *buf, u32 length)
{
	/* Forward to network stack. The class only delivers a non-empty frame */
	usb_eth_receive(buf, length);

	return RTK_SUCCESS;
}

/**
  * @brief  Handle the CDC ECM class control requests
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  req: USB setup request
  * @param  buf: Buffer containing command data
  * @retval Status
  */
static int ecm_cb_setup(usb_setup_req_t *req, u8 *buf)
{
	int ret = RTK_SUCCESS;
	UNUSED(buf);

	u8 req_type = req->bmRequestType & USB_REQ_TYPE_MASK;
	u8 req_code = req->bRequest;

	/* A standard request (SET_INTERFACE) needs nothing here. With CDC_ECM_TX_DEBUG the DHCP
	   offer is sent by the link thread once the link is up: TX is not allowed in this ISR context */
	if (req_type == USB_REQ_TYPE_CLASS) {
		switch (req_code) {
		case USB_CDC_SET_ETHERNET_PACKET_FILTER:
			/* CDC Ethernet subclass request (Ref CDC 1.2 Table 13), mandatory for
			 * ECM and carrying no data stage.  Accepted and ignored - this device
			 * does no packet filtering. */
			break;
		case USB_CDC_SET_ETHERNET_MULTICAST_FILTERS:
			/* Accepted and ignored: no multicast filter table on this device. */
			break;
		default:
			/* Anything left here is unsupported and must be answered with a request
			 * error so the core STALLs EP0 (Ref USB 2.0 9.2.7). */
			ret = -RTK_ERR_BADARG;
			break;
		}
	}

	return ret;
}

/**
  * @brief  USB attach status changed callback
  * @note   This function is called within an interrupt service routine (ISR) context;
  *         time-consuming operations (e.g., `malloc`, `rtos_sema_take`) are not permitted.
  * @param  old_status: Previous attach status
  * @param  status: Current attach status
  */
static void ecm_cb_status_changed(u8 old_status, u8 status)
{
	/*
	The scenario of state change is as follows:
		Status 0 to 1: Indicates the initialization of the USB device from a cold boot, transitioning it
		to an attached state.
		Status 1 to 2: Represents transition from attached to detached state; for example, when the device
		is hot-plugged out, the host suspends, or the system enters sleep mode.
		Status 2 to 1: Represents transition from detached to attached state; for example, when the device
		is hot-plugged in, performs a remote wakeup, or the host resumes.
	*/

#if CDC_ECM_HOTPLUG
	ecm_attach_old_status = old_status;
	ecm_attach_status = status;
	if (ecm_attach_status_changed_sema != NULL) {
		rtos_sema_give(ecm_attach_status_changed_sema);
	}
#else
	UNUSED(status);
	UNUSED(old_status);
#endif

	if (status == USBD_ATTACH_STATUS_DETACHED) {
		ecm_link_disconnected = 1;
	}
}

#if CDC_ECM_HOTPLUG
/**
  * @brief  USB hotplug detection and handling thread
  * @param  param: Thread parameter (unused)
  */
static void ecm_hotplug_thread(void *param)
{
	int ret = 0;
	u8 current_status;
	u8 fatal = 0U;
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* C-2: the USB OTG ISR is delivered on CPU0 (GIC ITARGETSR pins every SPI to
	   core 0). Pinning the hotplug thread to CPU0 makes its deinit/reinit single-core
	   against the ISR, so deinit's local interrupt disable is meaningful under SMP.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	for (;;) {
		// Wait for attach status change notification
		if (rtos_sema_take(ecm_attach_status_changed_sema, RTOS_SEMA_MAX_COUNT) != RTK_SUCCESS) {
			continue;
		}
		if (ecm_app.quit != 0U) {
			/* Stop requested: the stack is left as it is, the stop entry tears it down */
			break;
		}

		RTK_LOGS(TAG, RTK_LOG_INFO, "Status change %d -> %d \n", ecm_attach_old_status, ecm_attach_status);
		current_status = ecm_attach_status;

		if (current_status == USBD_ATTACH_STATUS_DETACHED) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "DETACHED\n");

			/* Close the gate before tearing down. ecm_eth_transmit() contends
			 * for the same mutex, so no TX is in flight here and any later one sees
			 * ecm_stack_ready == 0 and gives up. */
			rtos_mutex_take(ecm_state_mutex, RTOS_MAX_TIMEOUT);
			ecm_stack_ready = 0;

			// Deinitialize CDC ECM
			usbd_cdc_ecm_deinit();

			// Deinitialize USB device
			usbd_deinit();
			rtos_mutex_give(ecm_state_mutex);

			// Small delay to ensure proper cleanup
			rtos_time_delay_ms(100);

			RTK_LOGS(TAG, RTK_LOG_INFO, "Free heap 0x%x\n", rtos_mem_get_free_heap_size());
			if (ecm_app.quit != 0U) {
				/* Stop requested while the stack is down: skip the re-init, ecm_stack_ready stays 0 */
				break;
			}

			rtos_mutex_take(ecm_state_mutex, RTOS_MAX_TIMEOUT);

			// Re-initialize USB device
			ret = usbd_init(&ecm_cfg);
			if (ret != RTK_SUCCESS) {
				rtos_mutex_give(ecm_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Init fail %d\n", ret);
				fatal = 1U;
				break;
			}

			// Re-initialize CDC ECM
			ret = usbd_cdc_ecm_init(&ecm_cb, &cdc_ecm_class_cfg);
			if (ret != RTK_SUCCESS) {
				usbd_deinit();
				rtos_mutex_give(ecm_state_mutex);
				RTK_LOGS(TAG, RTK_LOG_ERROR, "Init ECM fail %d\n", ret);
				fatal = 1U;
				break;
			}
			ret = usbd_cdc_ecm_set_link_status(1U);
			if (ret != RTK_SUCCESS) {
				/* The host only sees the uplink down, the USB link itself is fine */
				RTK_LOGS(TAG, RTK_LOG_WARN, "Set link fail %d\n", ret);
			}

			/* Open the gate at the very last step, so that no TX runs before the
			 * re-init is fully done. */
			ecm_stack_ready = 1;
			rtos_mutex_give(ecm_state_mutex);

			RTK_LOGS(TAG, RTK_LOG_INFO, "Reinit done\n");

		} else if (current_status == USBD_ATTACH_STATUS_ATTACHED) {
			RTK_LOGS(TAG, RTK_LOG_INFO, "Attached\n");
		}
	}

	RTK_LOGS(TAG, RTK_LOG_INFO, "Thread exit\n");
	if (fatal != 0U) {
		/* A re-init failed: the stack is fully deinited, no ISR callback can give the sema
		   any more and ecm_stack_ready stays 0, so TX is kept out for good */
		if (usb_app_ctx_claim_stop(&ecm_app) != 0U) {
			/* No stop is in flight: this thread finishes the teardown on its own. The link
			   thread polls quit, set by the claim, and takes the network down as it leaves */
			if (usb_app_ctx_join(&ecm_app, 1U) != RTK_SUCCESS) {
				/* The link thread may still run: leak the shared objects */
				rtos_task_delete(NULL);
			}
			rtos_sema_delete(ecm_attach_status_changed_sema);
			ecm_attach_status_changed_sema = NULL;
			usb_eth_func_unregister(&ecm_eth_ops);
			usb_app_ctx_end(&ecm_app);
			rtos_task_delete(NULL);
		}
	}
	usb_app_ctx_leave(&ecm_app);
	rtos_task_delete(NULL);
}
#endif // CDC_ECM_HOTPLUG

/**
  * @brief  Bring the stack and the worker threads up
  * @retval RTK_SUCCESS, or the first error, with everything already created rolled back
  */
static int ecm_start(void)
{
	int ret;
	u32 workers = 0U;
	rtos_task_t task = NULL;

	ret = usb_app_ctx_begin(&ecm_app);
	if (ret != RTK_SUCCESS) {
		return ret;
	}

	ecm_link_disconnected = 0;
#if CDC_ECM_HOTPLUG
	ecm_attach_status = USBD_ATTACH_STATUS_INIT;
	ecm_attach_old_status = USBD_ATTACH_STATUS_INIT;
#endif

	/* The network interface of the app: the frames reach it once the app registers its TX below */
	ret = usb_eth_itf_init(NULL);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USB eth itf init fail %d\n", ret);
		goto exit_cleanup;
	}

	/* The interface sends through this app from here on, refused while another network app runs */
	ret = usb_eth_func_register(&ecm_eth_ops);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "USB eth register fail %d\n", ret);
		goto exit_cleanup;
	}

	/* Created before the stack comes up and never deleted, see the declaration */
	if (ecm_state_mutex == NULL) {
		ret = rtos_mutex_create(&ecm_state_mutex);
		if (ret != RTK_SUCCESS) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Create state mutex fail\n");
			goto exit_cleanup;
		}
	}

#if CDC_ECM_HOTPLUG
	// Create semaphore for hotplug detection
	ret = rtos_sema_create(&ecm_attach_status_changed_sema, 0U, 1U);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create attach sema fail\n");
		goto exit_cleanup;
	}
#endif

	// Initialize USB device
	ret = usbd_init(&ecm_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Init fail %d\n", ret);
		goto exit_usbd_init_fail;
	}

	// Initialize CDC ECM
	ret = usbd_cdc_ecm_init(&ecm_cb, &cdc_ecm_class_cfg);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Init ECM fail %d\n", ret);
		goto exit_usbd_cdc_ecm_init_fail;
	}
	/* The class starts with the uplink down; this example serves the host locally
	 * (DHCP server on the device), so report it up. AT+USBDECM=link,<0|1> can
	 * still change it to exercise the link notification. */
	ret = usbd_cdc_ecm_set_link_status(1U);
	if (ret != RTK_SUCCESS) {
		/* The host only sees the uplink down, the USB link itself is fine */
		RTK_LOGS(TAG, RTK_LOG_WARN, "Set link fail %d\n", ret);
	}

	/* The stack is fully up: allow TX */
	ecm_stack_ready = 1;

	ret = rtos_task_create(&task,
						   "usbd_cdc_ecm_link_change_thread",
						   ecm_link_change_thread,
						   NULL,
						   CDC_ECM_LINK_STATE_THREAD_STACK_SIZE,
						   CDC_ECM_LINK_STATE_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create monitor_link thread fail\n");
		goto exit_create_task_fail;
	}
	workers++;

#if CDC_ECM_HOTPLUG
	/* Created last: it owns the stack once running, so nothing after it can fail */
	ret = rtos_task_create(&task,
						   "usbd_cdc_ecm_hotplug_thread",
						   ecm_hotplug_thread,
						   NULL,
						   CDC_ECM_HOTPLUG_THREAD_STACK_SIZE,
						   CDC_ECM_HOTPLUG_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		goto exit_create_task_fail;
	}
#endif

	return RTK_SUCCESS;

exit_create_task_fail:
	/* The link thread polls quit and takes the network down as it leaves */
	ecm_app.quit = 1U;
	if (usb_app_ctx_join(&ecm_app, workers) != RTK_SUCCESS) {
		/* The link thread may still run on the netif: keep everything, the app stays not idle */
		ecm_app.state = USB_APP_STATE_STOPPING;
		return -RTK_ERR_TIMEOUT;
	}
	/* The gate was already opened above, so the lwIP thread may be inside
	 * usbd_cdc_ecm_transmit() right now: take the lock here too, exactly as the
	 * hotplug thread does, instead of only closing the gate. */
	rtos_mutex_take(ecm_state_mutex, RTOS_MAX_TIMEOUT);
	ecm_stack_ready = 0;
	usbd_cdc_ecm_deinit();
	rtos_mutex_give(ecm_state_mutex);

exit_usbd_cdc_ecm_init_fail:
	usbd_deinit();

exit_usbd_init_fail:
#if CDC_ECM_HOTPLUG
	if (ecm_attach_status_changed_sema != NULL) {
		rtos_sema_delete(ecm_attach_status_changed_sema);
		ecm_attach_status_changed_sema = NULL;
	}
#endif
	/* ecm_state_mutex is deliberately kept, see its declaration */
exit_cleanup:
	usb_eth_func_unregister(&ecm_eth_ops);
	usb_app_ctx_end(&ecm_app);
	RTK_LOGS(TAG, RTK_LOG_ERROR, "USBD CDC ECM demo aborted\n");

	return ret;
}

/**
  * @brief  USB CDC ECM initialization thread
  * @param  param: Thread parameter (unused)
  */
static void ecm_init_thread(void *param)
{
	UNUSED(param);

#if defined(RTOS_NUM_CORES) && (RTOS_NUM_CORES > 1)
	/* A start that fails rolls back through usbd_deinit(), which waits for no ISR on another
	   core: run it on CPU0, where the USB IRQ is delivered, as the hotplug thread does.
	   Done by the thread itself, first: a created thread may already run on another core, and its
	   creator pinning it afterwards could come too late or reach a task that has deleted itself. */
	rtos_task_set_affinity(rtos_task_handle_get(), 0);
#endif

	if (ecm_start() != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Start fail\n");
	}
	rtos_task_delete(NULL);
}

/**
  * @brief  Parse a boolean AT parameter
  * @param  arg: Parameter, 0|1|on|off, case-insensitive
  * @param  val: Parsed value, 0 or 1
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG for anything else
  */
static int ecm_parse_bool(const char *arg, u8 *val)
{
	if (arg == NULL) {
		return -RTK_ERR_BADARG;
	}
	if ((_stricmp(arg, "1") == 0) || (_stricmp(arg, "on") == 0)) {
		*val = 1U;
	} else if ((_stricmp(arg, "0") == 0) || (_stricmp(arg, "off") == 0)) {
		*val = 0U;
	} else {
		return -RTK_ERR_BADARG;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Print the AT+USBDECM usage
  * @retval None
  */
static void ecm_cmd_usage(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "Usage: AT+USBDECM=<cmd>[,<args>]\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  link,<0|1|on|off>  Report the upper-layer network link to the host, edge-triggered\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  status             Print the host and link state\n");
	RTK_LOGS(TAG, RTK_LOG_INFO, "  help               Print this help\n");
}

/**
  * @brief  AT+USBDECM handler
  * @note   link wraps usbd_cdc_ecm_set_link_status(), which only notifies the host when the state changes. It
  *         sends the NETWORK_CONNECTION notification only and leaves the DHCP/lwIP path of the example alone.
  * @param  argc: Parameter count
  * @param  argv: Parameters, argv[0] is the sub command
  * @retval RTK_SUCCESS or a negated RTK error code
  */
static int ecm_cmd(u16 argc, char *argv[])
{
	const char *cmd = (argc != 0U) ? argv[0] : NULL;
	u8 link_up;
	int ret;

	if ((cmd == NULL) || (_stricmp(cmd, "help") == 0) || (_stricmp(cmd, "?") == 0)) {
		ecm_cmd_usage();
		return (cmd == NULL) ? -RTK_ERR_BADARG : RTK_SUCCESS;
	}

	if ((ecm_app.state != USB_APP_STATE_RUNNING) || (ecm_app.quit != 0U)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Not running\n");
		return -RTK_ERR_IO;
	}

	if (_stricmp(cmd, "status") == 0) {
		if (argc != 1U) {
			RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDECM=status\n");
			return -RTK_ERR_BADARG;
		}
		RTK_LOGS(TAG, RTK_LOG_INFO, "host: %s\n", (usbd_get_attach_status() == USBD_ATTACH_STATUS_ATTACHED) ? "attached" : "detached");
		RTK_LOGS(TAG, RTK_LOG_INFO, "link: %s\n", usbd_cdc_ecm_get_link_status() ? "up" : "down");
		RTK_LOGS(TAG, RTK_LOG_INFO, "dhcp: %s\n", (ecm_dhcp_server_started != 0U) ? "on" : "off");
		return RTK_SUCCESS;
	}

	if (_stricmp(cmd, "link") != 0) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Invalid cmd: %s, try AT+USBDECM=help\n", cmd);
		return -RTK_ERR_BADARG;
	}

	if ((argc != 2U) || (ecm_parse_bool(argv[1], &link_up) != RTK_SUCCESS)) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Usage: AT+USBDECM=link,<0|1|on|off>\n");
		return -RTK_ERR_BADARG;
	}

	ret = usbd_cdc_ecm_set_link_status(link_up);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Link fail %d\n", ret);
		return -RTK_ERR_IO;
	}
	RTK_LOGS(TAG, RTK_LOG_INFO, "Link %s\n", (link_up != 0U) ? "up" : "down");

	return RTK_SUCCESS;
}

/* AT entry: argv[0] is reserved by the AT parser and argv[1] holds the first parameter */
static void ecm_atcmd(u16 argc, char **argv)
{
	int ret = ecm_cmd((argc != 0U) ? (u16)(argc - 1U) : 0U, &argv[1]);

	if (ret == RTK_SUCCESS) {
		at_printf(ATCMD_OK_END_STR);
	} else {
		at_printf(ATCMD_ERROR_END_STR, (int)ret);
	}
}

/* Exported functions --------------------------------------------------------*/

static int ecm_eth_transmit(const u8 *buf, u32 len, u8 block)
{
	int ret;

	/* Gate on ecm_stack_ready BEFORE touching the mutex: it is still NULL if
	 * the example was never started, and already cleared if the init failed or the
	 * stack is gone for good. A hotplug right after this check is harmless, the
	 * mutex stays valid and the re-check below skips the TX. quit: a stop is
	 * tearing the example down, no new TX */
	if ((ecm_stack_ready == 0U) || (ecm_app.quit != 0U)) {
		return -RTK_ERR_IO;
	}

	/* Never enter the gated section, nor give, without the mutex */
	ret = rtos_mutex_take(ecm_state_mutex, RTOS_MAX_TIMEOUT);
	if (ret != RTK_SUCCESS) {
		return -RTK_ERR_BUSY;
	}
	if ((ecm_stack_ready == 0U) || (ecm_app.quit != 0U)) {
		/* Lost the race against a hotplug or stop tear down */
		ret = -RTK_ERR_IO;
	} else {
		ret = usbd_cdc_ecm_transmit(buf, len, block);
	}
	rtos_mutex_give(ecm_state_mutex);

	return ret;
}

/**
  * @brief  Start the CDC ECM device, used by the USB app manager
  * @note   Task context only
  * @retval RTK_SUCCESS, -RTK_ERR_BUSY if already running, or the init error
  */
int example_usbd_cdc_ecm_start(void)
{
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD CDC ECM demo start\n");

	return ecm_start();
}

/**
  * @brief  Stop the CDC ECM device and release everything it owns
  * @note   Task context only. Safe to call when not running. The netif and the lwIP TX
  *         mutex are kept, they outlive this app.
  * @retval RTK_SUCCESS once idle, -RTK_ERR_TIMEOUT if a worker did not leave in time
  */
int example_usbd_cdc_ecm_stop(void)
{
	u32 workers = 1U;

	if (usb_app_ctx_claim_stop(&ecm_app) == 0U) {
		/* Idle, or the hotplug thread found the stack dead and finishes the teardown itself */
		return usb_app_ctx_wait_idle(&ecm_app);
	}

	/* The link thread polls quit: it stops the DHCP server and takes the netif down
	   before it leaves, so lwIP stops sending to this app before the stack goes away */
#if CDC_ECM_HOTPLUG
	rtos_sema_give(ecm_attach_status_changed_sema);
	workers++;
#endif
	if (usb_app_ctx_join(&ecm_app, workers) != RTK_SUCCESS) {
		/* A worker is still on the stack: keep everything, the app stays STOPPING */
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Stop timeout\n");
		return -RTK_ERR_TIMEOUT;
	}

	/* Every worker is gone. The stack is still up unless a hotplug left it down, the mutex
	   keeps an in-flight lwIP TX out of the class API while the gate closes */
	if (ecm_stack_ready != 0U) {
		rtos_mutex_take(ecm_state_mutex, RTOS_MAX_TIMEOUT);
		ecm_stack_ready = 0;
		usbd_cdc_ecm_deinit();
		usbd_deinit();
		rtos_mutex_give(ecm_state_mutex);
	}
#if CDC_ECM_HOTPLUG
	rtos_sema_delete(ecm_attach_status_changed_sema);
	ecm_attach_status_changed_sema = NULL;
#endif
	/* ecm_state_mutex and the lwIP TX mutex are deliberately kept, see the declaration */
	usb_eth_func_unregister(&ecm_eth_ops);
	usb_app_ctx_end(&ecm_app);
	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD CDC ECM demo stop\n");

	return RTK_SUCCESS;
}

/**
  * @brief  Example entry: start the CDC ECM device from its own thread
  * @retval None
  */
void example_usbd_cdc_ecm(void)
{
	int ret;
	rtos_task_t init_task = NULL;

	RTK_LOGS(TAG, RTK_LOG_INFO, "USBD CDC ECM demo start\n");

	ret = rtos_task_create(&init_task,
						   "usbd_cdc_ecm_init_thread",
						   ecm_init_thread,
						   NULL,
						   CDC_ECM_INIT_THREAD_STACK_SIZE,
						   CDC_ECM_INIT_THREAD_PRIORITY);
	if (ret != RTK_SUCCESS) {
		RTK_LOGS(TAG, RTK_LOG_ERROR, "Create thread fail\n");
	}
}
