#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_wifi_types.h"

/*
 * WiFi on demand (user decision 2026-12-17: NTP + WiFi scanner). The driver is initialised only
 * for the duration of a job and deinitialised afterwards (frees ~50 KB of internal RAM).
 * One job at a time (mutex). Up to WIFI_LINK_MAX_NETS known networks (newest first) in their own
 * NVS namespace "wifi"; NTP uses the strongest known network in range.
 * Console: wifi | wifi set SSID PASS | wifi forget SSID | wifi ntp | wifi scan
 */
#define WIFI_LINK_MAX_NETS  32

void wifi_link_init(void);              /* after settings_init (NVS) and time_service_init */

/* Scans, connects to the strongest known network in range, syncs the clock over NTP, disconnects.
 * Blocking (~5-20 s). ESP_ERR_NOT_FOUND = no known network (in range). */
esp_err_t wifi_link_ntp_sync(void);

/* Connects with the given network; on success stores it as a known network and syncs the clock.
 * ESP_ERR_INVALID_ARG = wrong password, ESP_ERR_NOT_FOUND = network not found, else timeout. Blocking. */
esp_err_t wifi_link_join(const char *ssid, const char *pass);

/* Same with the stored password (ESP_ERR_NOT_FOUND also when the network isn't known). */
esp_err_t wifi_link_join_known(const char *ssid);

bool wifi_link_is_known(const char *ssid);         /* thread-safe, cheap (RAM) */
bool wifi_link_forget(const char *ssid);
int wifi_link_known_count(void);

/* Unix time of the last successful NTP sync; 0 = none since boot */
int64_t wifi_link_last_ntp(void);

/*
 * Promiscuous session for sniffer tools: driver up, filter (WIFI_PROMIS_FILTER_MASK_*), channel.
 * Returns at once; the session waits for other WiFi jobs (mutex) and runs until _stop().
 * cb runs in the WiFi task at high priority: copy a few fields, never block or touch LVGL.
 */
typedef void (*wifi_link_promisc_cb_t)(void *buf, wifi_promiscuous_pkt_type_t type);
esp_err_t wifi_link_promisc_start(uint32_t filter_mask, uint8_t channel, wifi_link_promisc_cb_t cb);
esp_err_t wifi_link_set_channel(uint8_t channel);      /* also for channel hopping */
bool wifi_link_promisc_active(void);
void wifi_link_promisc_stop(void);

/*
 * STA session for LAN tools: connect to the given known network (NULL = strongest known in range)
 * and stay connected until _stop(). cb(result, ssid) runs in the session task once connected (or failed).
 */
typedef void (*wifi_link_sta_cb_t)(esp_err_t result, const char *ssid);
esp_err_t wifi_link_sta_start(const char *ssid, wifi_link_sta_cb_t cb);
void wifi_link_sta_stop(void);
struct esp_netif_obj *wifi_link_netif(void);    /* the STA netif (IP info, lwIP netif) */

/* Airplane mode: every job (NTP, scans, sessions) fails with ESP_ERR_INVALID_STATE, the radio stays off. */
void wifi_link_set_airplane(bool on);

/* Active scan, blocking (~2-3 s). *count: in = capacity, out = found (sorted by RSSI). */
esp_err_t wifi_link_scan(wifi_ap_record_t *out, uint16_t *count);
