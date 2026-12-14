#!/bin/sh
set -eu

test_dir=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
lwip_root=$(CDPATH= cd -- "$test_dir/../.." && pwd)
test_tmp=$(mktemp -d "${TMPDIR:-/tmp}/lwip-uplink-test.XXXXXX")
trap 'rm -rf "$test_tmp"' EXIT HUP INT TERM

for version in 2.2.0 2.2.1; do
  source_dir="$lwip_root/lwip-$version/src"
  for policy in 0 1; do
    # Build actual lwIP routing, TCP, UDP, DNS and DHCP; only the link output is mocked.
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-parameter \
      -Wno-unused-but-set-variable \
      -DLWIP_NETDEV_UPLINK_ROUTE="$policy" \
      -I"$test_dir" -I"$source_dir/include" -I"$lwip_root/port/include" \
      "$test_dir/test_uplink_route.c" \
      "$source_dir"/core/init.c "$source_dir"/core/def.c \
      "$source_dir"/core/dns.c "$source_dir"/core/inet_chksum.c \
      "$source_dir"/core/ip.c "$source_dir"/core/mem.c \
      "$source_dir"/core/memp.c "$source_dir"/core/netif.c \
      "$source_dir"/core/pbuf.c "$source_dir"/core/raw.c \
      "$source_dir"/core/stats.c "$source_dir"/core/sys.c \
      "$source_dir"/core/tcp.c "$source_dir"/core/tcp_in.c \
      "$source_dir"/core/tcp_out.c "$source_dir"/core/timeouts.c \
      "$source_dir"/core/udp.c "$source_dir"/core/ipv4/dhcp.c \
      "$source_dir"/core/ipv4/etharp.c "$source_dir"/core/ipv4/igmp.c \
      "$source_dir"/core/ipv4/ip4.c "$source_dir"/core/ipv4/ip4_addr.c \
      "$source_dir"/core/ipv4/icmp.c "$source_dir"/netif/ethernet.c \
      -o "$test_tmp/test-$version-$policy"
    printf '%s ' "lwIP $version:"
    "$test_tmp/test-$version-$policy"
  done
done
