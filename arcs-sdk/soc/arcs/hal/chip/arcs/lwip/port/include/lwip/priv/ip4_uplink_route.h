/* ARCS endpoint routing policy for a NetDev-selected IPv4 uplink. */
#ifndef LWIP_HDR_IP4_UPLINK_ROUTE_H
#define LWIP_HDR_IP4_UPLINK_ROUTE_H

#include "lwip/ip4_addr.h"
#include "lwip/netif.h"

#if IP_FORWARD
#error "LWIP_NETDEV_UPLINK_ROUTE requires IP_FORWARD=0"
#endif

static int
ip4_uplink_netif_usable(const struct netif *netif)
{
  return netif_is_up(netif) && netif_is_link_up(netif) &&
         !ip4_addr_isany_val(*netif_ip4_addr(netif)) &&
         !ip4_addr_isloopback(netif_ip4_addr(netif));
}

/* Return 1 when the policy owns this lookup, including an unavailable route.
 * Returning 0 delegates special destinations to the original lwIP routing.
 * The caller must hold the tcpip core lock; do not acquire NetDev locks here.
 */
static int
ip4_uplink_route(const ip4_addr_t *src, const ip4_addr_t *dest,
                 struct netif **route)
{
  struct netif *netif;

  *route = NULL;
  if (dest == NULL) {
    return 1;
  }
  if (ip4_addr_isany_val(*dest) || ip4_addr_isloopback(dest) ||
      ip4_addr_ismulticast(dest) || ip4_addr_eq(dest, IP4_ADDR_BROADCAST)) {
    return 0;
  }
  NETIF_FOREACH(netif) {
    if (ip4_addr_isbroadcast(dest, netif)) {
      return 0;
    }
  }

  if ((src != NULL) && !ip4_addr_isany_val(*src)) {
    /* An established connection or explicit source bind belongs to its
     * original interface. Never migrate a stale source to another uplink.
     */
    NETIF_FOREACH(netif) {
      if (ip4_addr_eq(src, netif_ip4_addr(netif))) {
        if (ip4_uplink_netif_usable(netif)) {
          *route = netif;
        }
        return 1;
      }
    }
    return 1;
  }

  /* A standby interface's broad subnet must not override the selected uplink.
   * If no uplink is selected/usable, fail rather than fall back to standby.
   * Find the default in the live list before dereferencing it.
   */
  NETIF_FOREACH(netif) {
    if (netif == netif_default) {
      if (ip4_uplink_netif_usable(netif)) {
        *route = netif;
      }
      return 1;
    }
  }
  return 1;
}

#endif /* LWIP_HDR_IP4_UPLINK_ROUTE_H */
