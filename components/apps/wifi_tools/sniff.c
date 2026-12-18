#include <stdio.h>
#include "sniff.h"
#include "wifi_link.h"

static volatile uint8_t s_channel = 1;

static void hop_cb(lv_timer_t *t)
{
    const uint8_t next = s_channel % SNIFF_CHANNELS + 1;
    if (wifi_link_set_channel(next) == ESP_OK) {
        s_channel = next;
    }
}

lv_timer_t *sniff_hop_start(uint32_t dwell_ms)
{
    s_channel = 1;
    return lv_timer_create(hop_cb, dwell_ms, NULL);
}

uint8_t sniff_hop_channel(void)
{
    return s_channel;
}

void sniff_fmt_mac(const uint8_t *m, char *out)
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}
