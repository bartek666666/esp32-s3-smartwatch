#pragma once

/* SIEĆ -> LAN SKAN: connect to the strongest known network, ARP sweep of the /24, names from the
 * router's reverse DNS and mDNS, vendors from oui.txt; tap a host = TCP port scan. */
void lan_scan_open(void);
