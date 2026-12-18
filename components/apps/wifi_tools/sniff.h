#pragma once

/* Shared bits of the sniffer tools (private to the component). */
#include <stdint.h>
#include "lvgl.h"

#define SNIFF_CHANNELS  13

/* 802.11 frame control byte 0 (type/subtype, protocol 0) */
#define FC_PROBE_REQ    0x40
#define FC_PROBE_RESP   0x50
#define FC_BEACON       0x80
#define FC_DISASSOC     0xA0
#define FC_DEAUTH       0xC0

/* Channel hopping 1..13 driven by an LVGL timer; returns the timer. */
lv_timer_t *sniff_hop_start(uint32_t dwell_ms);
uint8_t sniff_hop_channel(void);

void sniff_fmt_mac(const uint8_t *mac, char *out);    /* out >= 18 */
