#ifndef __MII_ETHERNETIF_H__
#define __MII_ETHERNETIF_H__

#include "lwip_netconf.h"

enum prehandler_ret {
	UNUPLOAD_TO_LWIP = 0x0,
	UPLOAD_TO_LWIP = 0x1,
};

typedef enum prehandler_ret(*eth_rx_prehandler_t)(struct pbuf **p, u8 *buf, u32 len);

extern rtos_sema_t eth_link_sema;

void eth_init(void);
int eth_send(struct pbuf *p);
/* raw TX without lwIP/pbuf, for bridge use (e.g. WHC ETH); available regardless of CONFIG_LWIP_LAYER */
int eth_send_raw(u8 *buf, u32 len);
void eth_register_rx_patch(eth_rx_prehandler_t pfunc1);
/* getters for bridging use (e.g. WHC ETH): read the MAC set from efuse in eth_init,
 * the current PHY link status, and whether eth_init has finished bringing up the MAC */
void eth_get_mac(u8 *mac);
int eth_get_link(void);
int eth_get_init_status(void);

#endif // __MII_ETHERNETIF_H__
