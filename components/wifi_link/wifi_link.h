#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_wifi_types.h"

/*
 * WiFi on demand (user decision 2026-12-17: NTP + WiFi scanner). The driver is initialised only
 * for the duration of a job and deinitialised afterwards (frees ~50 KB of internal RAM).
 * One job at a time (mutex). Credentials live in their own NVS namespace "wifi".
 * Console: wifi | wifi set SSID PASS | wifi ntp | wifi scan
 */
void wifi_link_init(void);              /* after settings_init (NVS) and time_service_init */

/* Connects to the stored network, syncs the clock over NTP, disconnects. Blocking (~5-20 s). */
esp_err_t wifi_link_ntp_sync(void);

/* Unix time of the last successful NTP sync; 0 = none since boot */
int64_t wifi_link_last_ntp(void);

/* Active scan, blocking (~2-3 s). *count: in = capacity, out = found (sorted by RSSI). */
esp_err_t wifi_link_scan(wifi_ap_record_t *out, uint16_t *count);
