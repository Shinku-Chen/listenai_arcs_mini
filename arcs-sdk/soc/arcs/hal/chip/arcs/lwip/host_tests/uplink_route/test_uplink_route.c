#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "lwip/init.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/ip.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/stats.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/prot/ip4.h"
#include "lwip/prot/udp.h"
#include "lwip/prot/dhcp.h"

static struct netif wifi, ecm, ghost;
static ip4_addr_t wifi_ip, wifi_mask, wifi_gw;
static ip4_addr_t ecm_ip, ecm_mask, ecm_gw;
static unsigned int checks;
static struct {
  struct netif *netif;
  ip4_addr_t source;
  ip4_addr_t destination;
  u8_t protocol;
  u16_t destination_port;
  unsigned int count;
} sent;

#define CHECK(condition) do { \
  if (!(condition)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); \
    return 1; \
  } \
  checks++; \
} while (0)

u32_t sys_now(void)
{
  return 0;
}

static err_t
capture_output(struct netif *netif, struct pbuf *p, const ip4_addr_t *dest)
{
  struct ip_hdr header;
  struct udp_hdr udp_header;
  LWIP_UNUSED_ARG(dest);

  assert(pbuf_copy_partial(p, &header, sizeof(header), 0) == sizeof(header));
  sent.netif = netif;
  ip4_addr_copy(sent.source, header.src);
  ip4_addr_copy(sent.destination, header.dest);
  sent.protocol = IPH_PROTO(&header);
  sent.destination_port = 0;
  if (sent.protocol == IP_PROTO_UDP) {
    assert(pbuf_copy_partial(p, &udp_header, sizeof(udp_header),
                             IPH_HL_BYTES(&header)) == sizeof(udp_header));
    sent.destination_port = lwip_ntohs(udp_header.dest);
  }
  sent.count++;
  return ERR_OK;
}

static err_t
discard_arp(struct netif *netif, struct pbuf *p)
{
  LWIP_UNUSED_ARG(netif);
  LWIP_UNUSED_ARG(p);
  return ERR_OK;
}

static err_t
interface_init(struct netif *netif)
{
  netif->output = capture_output;
  netif->linkoutput = discard_arp;
  netif->hwaddr_len = 6;
  netif->mtu = 1500;
  netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP;
  netif->name[0] = 't';
  netif->name[1] = 'e';
  return ERR_OK;
}

static void
setup_interfaces(void)
{
  IP4_ADDR(&wifi_ip, 10, 43, 141, 68);
  IP4_ADDR(&wifi_mask, 255, 255, 255, 0);
  IP4_ADDR(&wifi_gw, 10, 43, 141, 1);
  IP4_ADDR(&ecm_ip, 10, 35, 27, 95);
  IP4_ADDR(&ecm_mask, 255, 0, 0, 0);
  IP4_ADDR(&ecm_gw, 10, 35, 27, 96);
  assert(netif_add(&wifi, &wifi_ip, &wifi_mask, &wifi_gw,
                   NULL, interface_init, NULL) == &wifi);
  assert(netif_add(&ecm, &ecm_ip, &ecm_mask, &ecm_gw,
                   NULL, interface_init, NULL) == &ecm);
  netif_set_up(&wifi);
  netif_set_link_up(&wifi);
  netif_set_up(&ecm);
  netif_set_link_up(&ecm);
  netif_set_default(&wifi);
}

static int
test_route_decisions(void)
{
  ip4_addr_t dns, public_dns, peer, unknown_source, broadcast, multicast, loopback;
  struct netif *overlap_route = LWIP_NETDEV_UPLINK_ROUTE ? &wifi : &ecm;
  IP4_ADDR(&dns, 10, 43, 142, 111);
  IP4_ADDR(&public_dns, 223, 5, 5, 5);
  IP4_ADDR(&peer, 10, 43, 141, 118);
  IP4_ADDR(&unknown_source, 10, 99, 1, 2);
  IP4_ADDR(&broadcast, 10, 43, 141, 255);
  IP4_ADDR(&multicast, 239, 1, 2, 3);
  IP4_ADDR(&loopback, 127, 0, 0, 1);

  CHECK(netif_list == &ecm && ecm.next == &wifi);
  CHECK(ip4_route(&dns) == overlap_route);
  CHECK(ip4_route_src(IP4_ADDR_ANY, &dns) == overlap_route);
  CHECK(ip4_route(&peer) == overlap_route);
  CHECK(ip4_route(&public_dns) == &wifi);
  CHECK(ip4_route_src(&wifi_ip, &dns) == overlap_route);
  CHECK(ip4_route_src(&ecm_ip, &public_dns) ==
        (LWIP_NETDEV_UPLINK_ROUTE ? &ecm : &wifi));
  CHECK(ip4_route_src(&unknown_source, &dns) ==
        (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));

  netif_set_default(&ecm);
  CHECK(ip4_route(&dns) == &ecm);
  CHECK(ip4_route_src(&wifi_ip, &dns) == overlap_route);

  netif_set_default(NULL);
  CHECK(ip4_route(&dns) == (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));
  CHECK(ip4_route_src(IP4_ADDR_ANY, &dns) ==
        (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));
  netif_set_default(&wifi);
  netif_set_link_down(&wifi);
  CHECK(ip4_route(&dns) == (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));
  CHECK(ip4_route_src(&wifi_ip, &dns) ==
        (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));
  netif_set_link_up(&wifi);

  netif_set_ipaddr(&wifi, IP4_ADDR_ANY);
  CHECK(ip4_route(&dns) == (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));
  netif_set_ipaddr(&wifi, &wifi_ip);

  ghost = wifi;
  netif_set_default(&ghost);
  CHECK(ip4_route(&dns) == (LWIP_NETDEV_UPLINK_ROUTE ? NULL : &ecm));
  netif_set_default(&wifi);

  /* Special destinations preserve the original lwIP decision. */
  CHECK(ip4_route(&broadcast) == &ecm);
  CHECK(ip4_route(IP4_ADDR_BROADCAST) == &wifi);
  CHECK(ip4_route(IP4_ADDR_ANY) == &wifi);
  CHECK(ip4_route(&multicast) == &wifi);
  ip4_set_default_multicast_netif(&ecm);
  CHECK(ip4_route(&multicast) == &ecm);
  ip4_set_default_multicast_netif(NULL);
  CHECK(ip4_route(&loopback) != NULL);
  CHECK(ip4_addr_isloopback(netif_ip4_addr(ip4_route(&loopback))));
  return 0;
}

static int
test_udp_and_explicit_interface(void)
{
  struct udp_pcb *pcb = udp_new();
  struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, 4, PBUF_RAM);
  ip_addr_t dns, public_dns;
  ip_addr_copy_from_ip4(dns, wifi_ip);
  IP4_ADDR(ip_2_ip4(&dns), 10, 43, 142, 111);
  IP4_ADDR(ip_2_ip4(&public_dns), 223, 5, 5, 5);
  CHECK(pcb != NULL && p != NULL);
  CHECK(pbuf_take(p, "test", 4) == ERR_OK);

  CHECK(udp_sendto(pcb, p, &dns, 53) == ERR_OK);
  CHECK(sent.netif == (LWIP_NETDEV_UPLINK_ROUTE ? &wifi : &ecm));
  CHECK(ip4_addr_eq(&sent.source,
                   LWIP_NETDEV_UPLINK_ROUTE ? &wifi_ip : &ecm_ip));

  udp_bind_netif(pcb, &ecm);
  CHECK(udp_sendto(pcb, p, &public_dns, 53) == ERR_OK);
  CHECK(sent.netif == &ecm);
  udp_bind_netif(pcb, &wifi);
  netif_set_default(&ecm);
  CHECK(udp_sendto(pcb, p, &dns, 53) == ERR_OK);
  CHECK(sent.netif == &wifi);
  udp_bind_netif(pcb, NULL);
  netif_set_default(NULL);
  unsigned int before = sent.count;
  err_t result = udp_sendto(pcb, p, &dns, 53);
  CHECK(result == (LWIP_NETDEV_UPLINK_ROUTE ? ERR_RTE : ERR_OK));
  CHECK(sent.count == before + (LWIP_NETDEV_UPLINK_ROUTE ? 0U : 1U));

  netif_set_default(&wifi);
  pbuf_free(p);
  udp_remove(pcb);
  return 0;
}

static int
test_tcp_routes(void)
{
  ip_addr_t dns;
  struct tcp_pcb *pcb;
  IP4_ADDR(ip_2_ip4(&dns), 10, 43, 142, 111);
  pcb = tcp_new();
  CHECK(pcb != NULL);
  CHECK(tcp_connect(pcb, &dns, 80, NULL) == ERR_OK);
  CHECK(sent.protocol == IP_PROTO_TCP);
  CHECK(sent.netif == (LWIP_NETDEV_UPLINK_ROUTE ? &wifi : &ecm));
  CHECK(ip4_addr_eq(ip_2_ip4(&pcb->local_ip),
                   LWIP_NETDEV_UPLINK_ROUTE ? &wifi_ip : &ecm_ip));
  tcp_abort(pcb);

  pcb = tcp_new();
  CHECK(pcb != NULL);
  tcp_bind_netif(pcb, &ecm);
  CHECK(tcp_connect(pcb, &dns, 80, NULL) == ERR_OK);
  CHECK(sent.netif == &ecm);
  tcp_abort(pcb);
  return 0;
}

static void
dns_found(const char *name, const ip_addr_t *address, void *arg)
{
  LWIP_UNUSED_ARG(name);
  LWIP_UNUSED_ARG(address);
  LWIP_UNUSED_ARG(arg);
}

static int
test_dns_requests_and_switch(void)
{
  ip_addr_t server, answer;
  IP4_ADDR(ip_2_ip4(&server), 10, 43, 142, 111);
  dns_setserver(0, &server);
  dns_setserver(1, IP_ADDR_ANY);
  netif_set_default(&wifi);
  unsigned int before = sent.count;
  CHECK(dns_gethostbyname("uplink-route.test", &answer, dns_found, NULL) == ERR_INPROGRESS);
  CHECK(sent.count == before + 1U && sent.destination_port == 53);
  CHECK(sent.netif == (LWIP_NETDEV_UPLINK_ROUTE ? &wifi : &ecm));

  netif_set_default(&ecm);
  dns_tmr();
  CHECK(sent.netif == &ecm && sent.destination_port == 53);
  netif_set_default(NULL);
  before = sent.count;
  dns_tmr();
  CHECK(sent.count == before + (LWIP_NETDEV_UPLINK_ROUTE ? 0U : 1U));
  for (unsigned int i = 0; i < 12; ++i) {
    dns_tmr();
  }
  netif_set_default(&wifi);
  return 0;
}

static int
test_standby_dhcp(void)
{
  /* DHCP must use its own interface even with no application uplink selected. */
  netif_set_default(NULL);
  unsigned int before = sent.count;
  CHECK(dhcp_start(&ecm) == ERR_OK);
  CHECK(sent.count > before && sent.netif == &ecm);
  CHECK(sent.protocol == IP_PROTO_UDP && sent.destination_port == 67);
  dhcp_stop(&ecm);
  dhcp_cleanup(&ecm);
  netif_set_addr(&ecm, &ecm_ip, &ecm_mask, &ecm_gw);
  netif_set_default(&wifi);
  return 0;
}

static int
inject_dhcp_ack(struct netif *netif, const ip4_addr_t *address,
                const ip_addr_t *servers, int count)
{
  struct dhcp *lease = netif_dhcp_data(netif);
  struct dhcp_msg message = {0};
  struct udp_pcb *pcb;
  ip_addr_t server;
  size_t offset = 0;

  CHECK(lease != NULL);
  if (lease->state != DHCP_STATE_RENEWING && lease->state != DHCP_STATE_REBINDING) {
    lease->state = DHCP_STATE_REQUESTING;
  }
  message.op = DHCP_BOOTREPLY;
  message.htype = 1;
  message.hlen = netif->hwaddr_len;
  message.xid = lwip_htonl(lease->xid);
  message.yiaddr.addr = address->addr;
  message.cookie = PP_HTONL(DHCP_MAGIC_COOKIE);
  memcpy(message.chaddr, netif->hwaddr, netif->hwaddr_len);
  message.options[offset++] = DHCP_OPTION_MESSAGE_TYPE;
  message.options[offset++] = 1;
  message.options[offset++] = DHCP_ACK;
  message.options[offset++] = DHCP_OPTION_SERVER_ID;
  message.options[offset++] = 4;
  memcpy(message.options + offset, &netif_ip4_gw(netif)->addr, 4);
  offset += 4;
  message.options[offset++] = DHCP_OPTION_SUBNET_MASK;
  message.options[offset++] = 4;
  memcpy(message.options + offset, &netif_ip4_netmask(netif)->addr, 4);
  offset += 4;
  message.options[offset++] = DHCP_OPTION_ROUTER;
  message.options[offset++] = 4;
  memcpy(message.options + offset, &netif_ip4_gw(netif)->addr, 4);
  offset += 4;
  message.options[offset++] = DHCP_OPTION_LEASE_TIME;
  message.options[offset++] = 4;
  const u32_t lease_time = PP_HTONL(3600);
  memcpy(message.options + offset, &lease_time, sizeof(lease_time));
  offset += sizeof(lease_time);
  if (count > 0) {
    message.options[offset++] = DHCP_OPTION_DNS_SERVER;
    message.options[offset++] = (u8_t)(count * 4);
    for (int i = 0; i < count; ++i) {
      memcpy(message.options + offset, &ip_2_ip4(&servers[i])->addr, 4);
      offset += 4;
    }
  }
  message.options[offset++] = DHCP_OPTION_END;
  struct pbuf *packet = pbuf_alloc(PBUF_RAW,
      (u16_t)(offsetof(struct dhcp_msg, options) + offset), PBUF_RAM);
  CHECK(packet != NULL && pbuf_take(packet, &message, packet->tot_len) == ERR_OK);
  for (pcb = udp_pcbs; pcb != NULL && pcb->local_port != 68; pcb = pcb->next) {
  }
  CHECK(pcb != NULL && pcb->recv != NULL);
  ip_addr_copy_from_ip4(server, *netif_ip4_gw(netif));
  ip_data.current_input_netif = netif;
  pcb->recv(pcb->recv_arg, pcb, packet, &server, 67);
  ip_data.current_input_netif = NULL;
  CHECK(dhcp_supplied_address(netif));
  return 0;
}

static int
test_interface_lease_dns(void)
{
  ip_addr_t cellular_dns[2], wifi_dns, renewed_wifi_dns, answer;
  IP_ADDR4(&cellular_dns[0], 1, 1, 1, 1);
  IP_ADDR4(&cellular_dns[1], 9, 9, 9, 9);
  IP_ADDR4(&wifi_dns, 192, 168, 137, 1);
  IP_ADDR4(&renewed_wifi_dns, 192, 168, 1, 1);
  CHECK(dhcp_start(&ecm) == ERR_OK);
  CHECK(inject_dhcp_ack(&ecm, &ecm_ip, cellular_dns, 2) == 0);
  CHECK(dhcp_start(&wifi) == ERR_OK);
  CHECK(inject_dhcp_ack(&wifi, &wifi_ip, &wifi_dns, 1) == 0);
  CHECK(ip_addr_cmp(dns_getserver(0), &wifi_dns));
  CHECK(ip_addr_isany(dns_getserver(1)));
  CHECK(ip_addr_cmp(dhcp_get_dns_server(&ecm, 0), &cellular_dns[0]));
  CHECK(ip_addr_cmp(dhcp_get_dns_server(&ecm, 1), &cellular_dns[1]));
  CHECK(ip_addr_cmp(dhcp_get_dns_server(&wifi, 0), &wifi_dns));
  /* A standby ACK must not replace the selected uplink's resolver. */
  CHECK(inject_dhcp_ack(&ecm, &ecm_ip, cellular_dns, 2) == 0);
  CHECK(ip_addr_cmp(dns_getserver(0),
                    LWIP_NETDEV_UPLINK_ROUTE ? &wifi_dns : &cellular_dns[0]));
  CHECK(dhcp_apply_dns_servers(&ecm) == 0);
  CHECK(dhcp_apply_dns_servers(&wifi) == 1);
  CHECK(dns_gethostbyname("wifi-lease.test", &answer, dns_found, NULL) == ERR_INPROGRESS);
  CHECK(sent.netif == &wifi && sent.destination_port == 53);
  CHECK(ip4_addr_eq(&sent.destination, ip_2_ip4(&wifi_dns)));

  /* Same-IP renewal changes only the standby lease, even without a status event. */
  CHECK(dhcp_renew(&ecm) == ERR_OK);
  CHECK(netif_dhcp_data(&ecm)->state == DHCP_STATE_RENEWING);
  CHECK(inject_dhcp_ack(&ecm, &ecm_ip, &cellular_dns[1], 1) == 0);
  CHECK(ip_addr_cmp(dhcp_get_dns_server(&ecm, 0), &cellular_dns[1]));
  CHECK(ip_addr_isany(dhcp_get_dns_server(&ecm, 1)));
  CHECK(ip4_addr_eq(netif_ip4_addr(&ecm), &ecm_ip));
  CHECK(ip_addr_cmp(dns_getserver(0),
                    LWIP_NETDEV_UPLINK_ROUTE ? &wifi_dns : &cellular_dns[1]));

  /* The default adapter applies the live lease, including its cleared spare. */
  netif_set_default(&ecm);
  CHECK(dhcp_apply_dns_servers(&ecm) == 1);
  CHECK(ip_addr_cmp(dns_getserver(0), &cellular_dns[1]));
  CHECK(ip_addr_isany(dns_getserver(1)));
  CHECK(dns_gethostbyname("ecm-lease.test", &answer, dns_found, NULL) == ERR_INPROGRESS);
  CHECK(sent.netif == &ecm && sent.destination_port == 53);
  CHECK(ip4_addr_eq(&sent.destination, ip_2_ip4(&cellular_dns[1])));

  /* Check the reverse direction: Wi-Fi may reconnect/renew while ECM is default. */
  CHECK(dhcp_renew(&wifi) == ERR_OK);
  CHECK(inject_dhcp_ack(&wifi, &wifi_ip, &renewed_wifi_dns, 1) == 0);
  CHECK(ip_addr_cmp(dhcp_get_dns_server(&wifi, 0), &renewed_wifi_dns));
  CHECK(ip_addr_cmp(dns_getserver(0),
                    LWIP_NETDEV_UPLINK_ROUTE ? &cellular_dns[1] : &renewed_wifi_dns));
  CHECK(dhcp_apply_dns_servers(&ecm) == 1);

  /* Active renewals update both servers and clear an omitted secondary. */
  CHECK(dhcp_renew(&ecm) == ERR_OK);
  CHECK(inject_dhcp_ack(&ecm, &ecm_ip, cellular_dns, 2) == 0);
  CHECK(ip_addr_cmp(dns_getserver(0), &cellular_dns[0]));
  CHECK(ip_addr_cmp(dns_getserver(1), &cellular_dns[1]));
  CHECK(dhcp_renew(&ecm) == ERR_OK);
  CHECK(inject_dhcp_ack(&ecm, &ecm_ip, &cellular_dns[1], 1) == 0);
  CHECK(ip_addr_cmp(dns_getserver(0), &cellular_dns[1]));
  CHECK(ip_addr_isany(dns_getserver(1)));
  CHECK(dhcp_renew(&ecm) == ERR_OK);
  CHECK(inject_dhcp_ack(&ecm, &ecm_ip, NULL, 0) == 0);
  CHECK(ip_addr_cmp(dhcp_get_dns_server(&ecm, 0), &cellular_dns[1]));
  CHECK(ip_addr_cmp(dns_getserver(0), &cellular_dns[1]));

  /* With no selected uplink, managed DHCP must not install a background DNS. */
  netif_set_default(NULL);
  dns_setserver(0, NULL);
  dns_setserver(1, NULL);
  CHECK(inject_dhcp_ack(&wifi, &wifi_ip, &renewed_wifi_dns, 1) == 0);
  CHECK(LWIP_NETDEV_UPLINK_ROUTE ? ip_addr_isany(dns_getserver(0)) :
        ip_addr_cmp(dns_getserver(0), &renewed_wifi_dns));
  CHECK(dhcp_apply_dns_servers(NULL) == 0);
  CHECK(dhcp_apply_dns_servers(&wifi) == 0);
  netif_set_default(&wifi);
  CHECK(dhcp_apply_dns_servers(&wifi) == 1);
  CHECK(ip_addr_cmp(dns_getserver(0), &renewed_wifi_dns));
  CHECK(ip_addr_isany(dns_getserver(1)));
  CHECK(dhcp_get_dns_server(NULL, 0) == NULL);
  CHECK(dhcp_get_dns_server(&ecm, LWIP_DHCP_MAX_DNS_SERVERS) == NULL);
  dhcp_stop(&ecm);
  dhcp_cleanup(&ecm);
  dhcp_stop(&wifi);
  /* A stopped lease cannot overwrite separately configured static DNS. */
  dns_setserver(0, &wifi_dns);
  CHECK(dhcp_apply_dns_servers(&wifi) == 0);
  CHECK(ip_addr_cmp(dns_getserver(0), &wifi_dns));
  dhcp_cleanup(&wifi);
  CHECK(dhcp_apply_dns_servers(&wifi) == 0);
  for (unsigned int i = 0; i < 24; ++i) {
    dns_tmr();
  }
  netif_set_addr(&wifi, &wifi_ip, &wifi_mask, &wifi_gw);
  netif_set_addr(&ecm, &ecm_ip, &ecm_mask, &ecm_gw);
  netif_set_default(&wifi);
  return 0;
}

int main(void)
{
  lwip_init();
  setup_interfaces();
  if (test_route_decisions() || test_udp_and_explicit_interface() ||
      test_tcp_routes() || test_dns_requests_and_switch() || test_standby_dhcp() ||
      test_interface_lease_dns()) {
    return 1;
  }
  netif_remove(&ecm);
  netif_remove(&wifi);
  printf("PASS: uplink route policy=%d, %u checks\n", LWIP_NETDEV_UPLINK_ROUTE, checks);
  return 0;
}
