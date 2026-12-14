# IPv4 uplink routing regression

Run from the project root:

```sh
sh arcs-sdk/soc/arcs/hal/chip/arcs/lwip/host_tests/uplink_route/run_tests.sh
```

The runner compiles the actual lwIP 2.2.0 and 2.2.1 sources with the policy
disabled and enabled. Each binary exercises 144 checks. Interface output,
hardware semaphore services, logging and DHCP lease persistence are mocked;
IPv4 routing, TCP, UDP, DNS requests/retries and DHCP packet generation are real.

The fixture reproduces the device topology: ECM is first in `netif_list` with
`10.35.27.95/8`, Wi-Fi is `10.43.141.68/24` and selected as the default, and DNS
is `10.43.142.111`. Disabled-policy cases check legacy behavior. Enabled-policy
cases require Wi-Fi for ordinary unicast despite the overlapping ECM subnet.

Coverage includes default uplink changes, no default, down/unaddressed/detached
defaults, fixed source addresses, stale sources, explicitly bound TCP/UDP,
loopback/broadcast/multicast, in-flight DNS retries and standby DHCP with no
application uplink selected. This is an endpoint policy (`IP_FORWARD=0`).

DHCP ACKs are also injected through the real receive callback. DNS cases cover
per-interface lease storage, standby ACKs and same-address renewals in both
directions, selection of the latest lease DNS, active renewals, clearing an
omitted secondary server, retaining DNS when option 6 is absent, no selected
uplink, and fallback to static configuration after DHCP is stopped. DNS requests
are checked for both their output interface and destination server address.
With the policy disabled, DHCP retains the legacy global resolver update.

Device acceptance additionally requires both Wi-Fi and ECM online, the modem's
original `/8` lease retained, DNS requests visible on the OpenWrt AP, successful
time synchronization and call TCP connection, and fallback/failback checks.
The host checks do not replace device acceptance.
