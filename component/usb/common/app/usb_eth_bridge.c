/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * PLATFORM FILE: the lwIP implementation of the Ameba SDK. nuwa has its own file of this name on the
 * Zephyr network stack, usb_eth_bridge.h is shared. See PLATFORM_FILES.rst of nuwa.
 */

/*
 * usb_eth_bridge.h on lwIP: the input function of pnetif_sta and pnetif_usb_eth is replaced while
 * the bridge runs, each hook rewrites the frame and sends it out with linkoutput of the other netif.
 */

/* Includes ------------------------------------------------------------------*/

#include "platform_stdlib.h"
#include "basic_types.h"
#include "lwip_netconf.h"
#include "lwip/tcpip.h"
#include "lwip/prot/etharp.h"
#include "os_wrapper.h"
#include "usb_eth_bridge.h"

/* Private defines -----------------------------------------------------------*/

/* Offsets of the ARP sender and target hardware address in an Ethernet frame */
#define USB_ETH_BRIDGE_ARP_SHA_OFFSET   (ETH_HLEN + 8U)
#define USB_ETH_BRIDGE_ARP_THA_OFFSET   (ETH_HLEN + 18U)

/* DHCP request of the peer, bytes from the start of the UDP header */
#define USB_ETH_BRIDGE_DHCP_CLIENT_PORT 68U
#define USB_ETH_BRIDGE_DHCP_SERVER_PORT 67U
#define USB_ETH_BRIDGE_UDP_CHKSUM       6U    /* UDP checksum */
#define USB_ETH_BRIDGE_BOOTP_OP         8U    /* BOOTP op, 1 for BOOTREQUEST */
#define USB_ETH_BRIDGE_BOOTP_FLAGS      18U   /* BOOTP flags, bit 15 broadcast */
#define USB_ETH_BRIDGE_BOOTREQUEST      1U
#define USB_ETH_BRIDGE_BOOTP_BROADCAST  0x80U /* High byte of the flags */

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

static const char *const TAG = "USBEB";

/* MAC of the peer behind the USB link, learned from the source of every frame it sends. Written by the USB to
   Wi-Fi hook and by start, read by the Wi-Fi to USB hook, which may run on another core: both are changed and read
   together under RTOS_CRITICAL_LWIP */
static struct eth_addr usb_eth_bridge_peer_mac;
/* 1: usb_eth_bridge_peer_mac is learned */
static u8 usb_eth_bridge_has_peer;

/* The lwIP input functions the hooks replace, put back by usb_eth_bridge_stop() */
static netif_input_fn usb_eth_bridge_sta_input;
static netif_input_fn usb_eth_bridge_usb_input;

/* 1: both hooks are installed. Changed under the tcpip core lock only */
static u8 usb_eth_bridge_is_started;

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/**
  * @brief  Read the EtherType of a frame and check it is long enough for the bridge
  * @note   The hooks replace netif->input and so bypass the ethernet_input length check: p->len comes
  *         straight from the driver and shall cover every offset rewritten here, the Ethernet header
  *         and for ARP the target hardware address. Only the first pbuf is touched, hence p->len.
  * @param  p: Received frame
  * @param  protocol: EtherType in network order, valid on RTK_SUCCESS only
  * @retval RTK_SUCCESS, -RTK_ERR_BADARG for a frame too short, to be dropped
  */
static int usb_eth_bridge_get_protocol(const struct pbuf *p, u16_t *protocol)
{
	if (p->len < (u16_t)ETH_HLEN) {
		return -RTK_ERR_BADARG;
	}

	*protocol = ((const struct eth_hdr *)p->payload)->type;
	if ((*protocol == PP_HTONS(ETHTYPE_ARP)) && (p->len < (u16_t)SIZEOF_ETHARP_PACKET)) {
		return -RTK_ERR_BADARG;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Ask the DHCP server to broadcast its reply to a DHCP request of the peer
  * @note   The request leaves with the STA MAC while its chaddr is the peer MAC: a reply unicast to chaddr is not
  *         delivered to the STA by the AP. Setting the BOOTP broadcast flag (RFC 2131 4.1) makes the server
  *         broadcast it. The UDP checksum is cleared, which IPv4 allows (RFC 768); the IP header is unchanged.
  *         Any other frame, or one too short for the fields, is left as it is.
  * @param  p: Frame of the peer, IPv4
  * @retval None
  */
static void usb_eth_bridge_set_dhcp_broadcast(struct pbuf *p)
{
	u8 *ip = (u8 *)p->payload + ETH_HLEN;
	u8 *udp;
	u32 ip_hlen;

	/* Bytes are read one by one: the IP header sits 14 bytes in, not word aligned */
	if (p->len < (u16_t)(ETH_HLEN + IP_HLEN)) {
		return;
	}
	ip_hlen = (u32)(ip[0] & 0x0FU) * 4U;
	if (((ip[0] >> 4) != 4U) || (ip_hlen < IP_HLEN) || (ip[9] != IP_PROTO_UDP)) {
		return;
	}
	/* A fragment carries no UDP header, or not the one of this datagram */
	if (((((u32)ip[6] << 8) | ip[7]) & (IP_MF | IP_OFFMASK)) != 0U) {
		return;
	}
	if ((u32)p->len < (ETH_HLEN + ip_hlen + USB_ETH_BRIDGE_BOOTP_FLAGS + 2U)) {
		return;
	}

	udp = ip + ip_hlen;
	if (((((u32)udp[0] << 8) | udp[1]) != USB_ETH_BRIDGE_DHCP_CLIENT_PORT) ||
		((((u32)udp[2] << 8) | udp[3]) != USB_ETH_BRIDGE_DHCP_SERVER_PORT) ||
		(udp[USB_ETH_BRIDGE_BOOTP_OP] != USB_ETH_BRIDGE_BOOTREQUEST)) {
		return;
	}

	udp[USB_ETH_BRIDGE_BOOTP_FLAGS] |= USB_ETH_BRIDGE_BOOTP_BROADCAST;
	udp[USB_ETH_BRIDGE_UDP_CHKSUM] = 0U;
	udp[USB_ETH_BRIDGE_UDP_CHKSUM + 1U] = 0U;
}

/**
  * @brief  Input hook of the USB netif: the frame goes out on the Wi-Fi STA, from the STA MAC
  * @param  p: Received frame, freed here
  * @param  netif: USB netif
  * @retval ERR_OK once p is freed, ERR_VAL for a NULL argument
  */
static err_t usb_eth_bridge_usb_to_sta(struct pbuf *p, struct netif *netif)
{
	u8 *frame;
	u16_t protocol;

	if ((p == NULL) || (netif == NULL)) {
		return ERR_VAL;
	}

	/* A runt frame or IPv6 is dropped. The caller frees p on an error, so a path that freed it returns ERR_OK */
	if ((usb_eth_bridge_get_protocol(p, &protocol) != RTK_SUCCESS) || (protocol == PP_HTONS(ETHTYPE_IPV6))) {
		pbuf_free(p);
		return ERR_OK;
	}

	frame = (u8 *)p->payload;
	/* Learn the peer from any frame: the first one of a DHCP client is its DISCOVER, not an ARP. A
	   multicast source is invalid, keep the MAC learned before. This hook is the only writer once started,
	   so the compare needs no lock: the lock is taken only when the peer changes, not on every frame */
	if (((frame[ETH_ALEN] & 0x01U) == 0U) &&
		((usb_eth_bridge_has_peer == 0U) || (memcmp((const void *)&usb_eth_bridge_peer_mac, (const void *)(frame + ETH_ALEN), ETH_ALEN) != 0))) {
		rtos_critical_enter(RTOS_CRITICAL_LWIP);
		memcpy((void *)&usb_eth_bridge_peer_mac, (const void *)(frame + ETH_ALEN), ETH_ALEN);
		usb_eth_bridge_has_peer = 1U;
		rtos_critical_exit(RTOS_CRITICAL_LWIP);
	}
	if (protocol == PP_HTONS(ETHTYPE_ARP)) {
		memcpy((void *)(frame + USB_ETH_BRIDGE_ARP_SHA_OFFSET), (const void *)pnetif_sta->hwaddr, ETH_ALEN);
	} else if (protocol == PP_HTONS(ETHTYPE_IP)) {
		usb_eth_bridge_set_dhcp_broadcast(p);
	} else {
		/* Forwarded as it is */
	}
	memcpy((void *)(frame + ETH_ALEN), (const void *)pnetif_sta->hwaddr, ETH_ALEN);

	/* Dropped like on any bridge when it can not be sent. DEBUG on purpose: a log per frame would flood the console */
	if (pnetif_sta->linkoutput(pnetif_sta, p) != ERR_OK) {
		RTK_LOGS(TAG, RTK_LOG_DEBUG, "To WiFi drop\n");
	}
	pbuf_free(p);

	return ERR_OK;
}

/**
  * @brief  Input hook of the Wi-Fi STA netif: the frame goes out on the USB link, to the peer MAC
  * @param  p: Received frame, freed here
  * @param  netif: STA netif
  * @retval ERR_OK once p is freed, ERR_VAL for a NULL argument
  */
static err_t usb_eth_bridge_sta_to_usb(struct pbuf *p, struct netif *netif)
{
	struct eth_addr peer_mac;
	u8 *frame;
	u16_t protocol;
	u8 has_peer;

	if ((p == NULL) || (netif == NULL)) {
		return ERR_VAL;
	}

	/* Dropped the same way as in usb_eth_bridge_usb_to_sta() */
	if ((usb_eth_bridge_get_protocol(p, &protocol) != RTK_SUCCESS) || (protocol == PP_HTONS(ETHTYPE_IPV6))) {
		pbuf_free(p);
		return ERR_OK;
	}

	frame = (u8 *)p->payload;
	/* A broadcast or multicast frame (the DHCP OFFER/ACK, an ARP request) reaches the peer as it is. A
	   unicast one is for the STA MAC and goes to the peer, dropped while the peer is not learned yet */
	if ((frame[0] & 0x01U) == 0U) {
		/* One consistent copy: the USB to Wi-Fi hook may be learning a new peer on another core */
		rtos_critical_enter(RTOS_CRITICAL_LWIP);
		peer_mac = usb_eth_bridge_peer_mac;
		has_peer = usb_eth_bridge_has_peer;
		rtos_critical_exit(RTOS_CRITICAL_LWIP);
		if (has_peer == 0U) {
			pbuf_free(p);
			return ERR_OK;
		}
		if (protocol == PP_HTONS(ETHTYPE_ARP)) {
			memcpy((void *)(frame + USB_ETH_BRIDGE_ARP_THA_OFFSET), (const void *)&peer_mac, ETH_ALEN);
		}
		memcpy((void *)frame, (const void *)&peer_mac, ETH_ALEN);
	}

	if (pnetif_usb_eth->linkoutput(pnetif_usb_eth, p) != ERR_OK) {
		RTK_LOGS(TAG, RTK_LOG_DEBUG, "To USB drop\n");
	}
	pbuf_free(p);

	return ERR_OK;
}

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Tell whether the Wi-Fi STA is connected, see the header
  * @retval true while connected
  */
bool usb_eth_bridge_uplink_is_ready(void)
{
	return (lwip_check_connectivity(NETIF_WLAN_STA_INDEX) == CONNECTION_VALID);
}

/**
  * @brief  Install the input hooks on both netifs, see the header
  * @retval RTK_SUCCESS, -RTK_ERR_IO without the STA or the USB netif
  */
int usb_eth_bridge_start(void)
{
	if ((pnetif_sta == NULL) || (pnetif_usb_eth == NULL)) {
		return -RTK_ERR_IO;
	}

	/* The core lock serializes start and stop. The drivers read netif->input without it: a pointer
	   store is atomic, so a frame takes either the stack input or the hook */
	LOCK_TCPIP_CORE();
	if (usb_eth_bridge_is_started == 0U) {
		/* A frame of an earlier run may still be inside a hook: forget the peer under the hooks' lock */
		rtos_critical_enter(RTOS_CRITICAL_LWIP);
		memset((void *)&usb_eth_bridge_peer_mac, 0, sizeof(usb_eth_bridge_peer_mac));
		usb_eth_bridge_has_peer = 0U;
		rtos_critical_exit(RTOS_CRITICAL_LWIP);
		usb_eth_bridge_sta_input = pnetif_sta->input;
		usb_eth_bridge_usb_input = pnetif_usb_eth->input;
		pnetif_sta->input = usb_eth_bridge_sta_to_usb;
		pnetif_usb_eth->input = usb_eth_bridge_usb_to_sta;
		usb_eth_bridge_is_started = 1U;
	}
	UNLOCK_TCPIP_CORE();

	return RTK_SUCCESS;
}

/**
  * @brief  Put the lwIP input functions back on both netifs, see the header
  * @retval None
  */
void usb_eth_bridge_stop(void)
{
	LOCK_TCPIP_CORE();
	if (usb_eth_bridge_is_started != 0U) {
		pnetif_sta->input = usb_eth_bridge_sta_input;
		pnetif_usb_eth->input = usb_eth_bridge_usb_input;
		usb_eth_bridge_is_started = 0U;
	}
	UNLOCK_TCPIP_CORE();
}
