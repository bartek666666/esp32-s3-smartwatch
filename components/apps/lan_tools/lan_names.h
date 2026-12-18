#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Reverse name of an IPv4 address (host byte order): PTR query to the DNS server (routers know DHCP
 * host names) and to mDNS (224.0.0.251, devices answer for themselves). Blocking, ~timeout_ms. */
bool lan_reverse_name(uint32_t ip, uint32_t dns_ip, char *out, size_t size, int timeout_ms);
