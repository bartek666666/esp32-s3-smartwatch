#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Vendor from a MAC address (user decision 2026-12-17: IEEE list as a file on the SD card).
 * /sd/oui.txt from tools/gen_oui.py: sorted fixed-width lines -> binary search with fseek.
 * Locally administered (random) addresses give "LOSOWY"; no file / unknown give "".
 * Thread-safe; ~16 seeks per lookup, a small cache keeps lists fast.
 */
const char *oui_lookup(const uint8_t mac[6], char *out, size_t size);

/* true when /sd/oui.txt is present (checked on first use). */
bool oui_available(void);
