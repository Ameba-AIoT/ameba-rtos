/*
 * Copyright (c) 2026 Realtek Semiconductor Corp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * PLATFORM FILE: the lwIP implementation of the Ameba SDK. nuwa has its own file of this name on the
 * Zephyr network stack, usb_eth_itf.h is shared. See PLATFORM_FILES.rst of nuwa.
 */

/*
 * usb_eth_itf.h on lwIP: the interface is pnetif_usb_eth, whose frames netif_adapter.c passes through
 * usb_eth_adapter.h. The default route goes back to the Wi-Fi STA netif.
 */

/* Includes ------------------------------------------------------------------*/

#include "platform_stdlib.h"
#include "basic_types.h"
#include "lwip_netconf.h"
#include "lwip/tcpip.h"
#include "lwip/netifapi.h"
#include "lwip/dns.h"
#include "dhcp/dhcps.h"
#include "usb_eth_itf.h"

/* Private defines -----------------------------------------------------------*/

/* Private types -------------------------------------------------------------*/

/* Private macros ------------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

/* Exported variables --------------------------------------------------------*/

/* Private functions ---------------------------------------------------------*/

/* Exported functions --------------------------------------------------------*/

/**
  * @brief  Bring the interface into use, link down, see the header
  * @param  mac: MAC address, NULL keeps the current one
  * @retval RTK_SUCCESS, -RTK_ERR_IO without the lwIP USB netif
  */
int usb_eth_itf_init(const u8 *mac)
{
	if (pnetif_usb_eth == NULL) {
		return -RTK_ERR_IO;
	}

	/* netif_adapter.c attached the netif to the adapter when lwIP brought it up, link down: the stop of an
	   earlier run took it down again, so only the MAC is left. No netifapi call, it runs on small init stacks */
	usb_eth_itf_set_mac(mac);

	return RTK_SUCCESS;
}

/**
  * @brief  Take the interface out of use: DHCP client stopped, link down, see the header
  * @retval None
  */
void usb_eth_itf_deinit(void)
{
	usb_eth_itf_set_link_down();
}

/**
  * @brief  Set the MAC address of the interface, see the header
  * @param  mac: MAC address, USB_ETH_ITF_HWADDR_LEN bytes
  * @retval None
  */
void usb_eth_itf_set_mac(const u8 *mac)
{
	if ((pnetif_usb_eth == NULL) || (mac == NULL)) {
		return;
	}

	/* hwaddr is read by the tcpip thread, written under its core lock */
	LOCK_TCPIP_CORE();
	memcpy((void *)pnetif_usb_eth->hwaddr, (const void *)mac, USB_ETH_ITF_HWADDR_LEN);
	pnetif_usb_eth->hwaddr_len = USB_ETH_ITF_HWADDR_LEN;
	UNLOCK_TCPIP_CORE();
}

/**
  * @brief  MAC address of the interface, see the header
  * @retval MAC address, all zero without the lwIP USB netif
  */
const u8 *usb_eth_itf_get_mac(void)
{
	/* Never NULL: a caller prints it with USB_ETH_ITF_MAC_ARG() */
	static const u8 usb_eth_itf_no_mac[USB_ETH_ITF_HWADDR_LEN] = {0};

	return (pnetif_usb_eth != NULL) ? (const u8 *)pnetif_usb_eth->hwaddr : usb_eth_itf_no_mac;
}

/**
  * @brief  Carrier on, see the header
  * @retval None
  */
void usb_eth_itf_set_link_up(void)
{
	if (pnetif_usb_eth != NULL) {
		netifapi_netif_set_link_up(pnetif_usb_eth);
	}
}

/**
  * @brief  Carrier off and the DHCP client stopped, see the header
  * @retval None
  */
void usb_eth_itf_set_link_down(void)
{
	if (pnetif_usb_eth == NULL) {
		return;
	}

	/* A DHCP client left running across the carrier off renews on the carrier on, before the next
	   usb_eth_itf_dhcpc_request() starts it again: stop it here so each round starts from scratch. A static
	   address is kept, usb_eth_itf_set_down() removes it */
	netifapi_dhcp_stop(pnetif_usb_eth);
	netifapi_netif_set_link_down(pnetif_usb_eth);
}

/**
  * @brief  Administratively up, see the header
  * @retval None
  */
void usb_eth_itf_set_up(void)
{
	if (pnetif_usb_eth != NULL) {
		netifapi_netif_set_up(pnetif_usb_eth);
	}
}

/**
  * @brief  DHCP client stopped, address removed, link and administratively down, see the header
  * @retval None
  */
void usb_eth_itf_set_down(void)
{
	if (pnetif_usb_eth == NULL) {
		return;
	}

	/* Stops the DHCP client and clears the address, static or leased */
	lwip_dhcp_stop(NETIF_USB_ETH_INDEX);
	netifapi_netif_set_link_down(pnetif_usb_eth);
	netifapi_netif_set_down(pnetif_usb_eth);
}

/**
  * @brief  Make the interface the default route, or give it back to the Wi-Fi STA netif, see the header
  * @param  is_default: true for the USB interface
  * @retval None
  */
void usb_eth_itf_set_default(bool is_default)
{
	if (pnetif_usb_eth == NULL) {
		return;
	}

	if (is_default) {
		netifapi_netif_set_default(pnetif_usb_eth);
	} else if (netif_default == pnetif_usb_eth) {
		netifapi_netif_set_default(pnetif_sta);
	} else {
		/* Another interface holds the default route already */
	}
}

/**
  * @brief  Tell whether the interface is the default route, see the header
  * @retval true while it is
  */
bool usb_eth_itf_is_default(void)
{
	return (pnetif_usb_eth != NULL) && (netif_default == pnetif_usb_eth);
}

/**
  * @brief  Static IPv4 address, netmask and gateway, see the header
  * @param  ip: Address
  * @param  netmask: Netmask
  * @param  gw: Gateway
  * @retval None
  */
void usb_eth_itf_set_ip(u32 ip, u32 netmask, u32 gw)
{
	lwip_set_ip(NETIF_USB_ETH_INDEX, ip, netmask, gw);
}

/**
  * @brief  IPv4 address of the interface, see the header
  * @retval Address, 0 when none
  */
u32 usb_eth_itf_get_ip(void)
{
	if (pnetif_usb_eth == NULL) {
		return 0U;
	}

	return PP_NTOHL(ip_addr_get_ip4_u32(netif_ip_addr4(pnetif_usb_eth)));
}

/**
  * @brief  DNS server of the network stack, see the header
  * @param  dns: Server address
  * @retval None
  */
void usb_eth_itf_set_dns(u32 dns)
{
	ip_addr_t server;

	ip_addr_set_ip4_u32(&server, PP_HTONL(dns));
	dns_setserver(0, &server);
}

/**
  * @brief  Run the DHCP client, see the header
  * @retval A value of usb_eth_itf_dhcpc_status_t
  */
u8 usb_eth_itf_dhcpc_request(void)
{
	u8 status;

	if (pnetif_usb_eth == NULL) {
		return USB_ETH_ITF_DHCPC_STOP;
	}

	status = lwip_request_ip(NETIF_USB_ETH_INDEX);
	if (status == DHCP_ADDRESS_ASSIGNED) {
		return USB_ETH_ITF_DHCPC_ADDRESS_ASSIGNED;
	}

	return (status == DHCP_TIMEOUT) ? USB_ETH_ITF_DHCPC_TIMEOUT : USB_ETH_ITF_DHCPC_STOP;
}

/**
  * @brief  Stop the DHCP client, see the header
  * @retval None
  */
void usb_eth_itf_dhcpc_stop(void)
{
	lwip_dhcp_stop(NETIF_USB_ETH_INDEX);
}

/**
  * @brief  Run the DHCP server of the interface, see the header
  * @retval RTK_SUCCESS, -RTK_ERR_IO on failure
  */
int usb_eth_itf_dhcpd_start(void)
{
	dhcps_t *dhcps;
	err_t err;

	if (pnetif_usb_eth == NULL) {
		return -RTK_ERR_IO;
	}

	/* From scratch: a server of an earlier run would keep its leases */
	dhcps_deinit(pnetif_usb_eth);
	dhcps = dhcps_init(pnetif_usb_eth);
	if (dhcps == NULL) {
		return -RTK_ERR_IO;
	}
	err = dhcps_start(pnetif_usb_eth);
	if (err != ERR_OK) {
		dhcps_deinit(pnetif_usb_eth);
		return -RTK_ERR_IO;
	}

	return RTK_SUCCESS;
}

/**
  * @brief  Stop the DHCP server, see the header
  * @retval None
  */
void usb_eth_itf_dhcpd_stop(void)
{
	if (pnetif_usb_eth != NULL) {
		dhcps_stop(pnetif_usb_eth);
		dhcps_deinit(pnetif_usb_eth);
	}
}
