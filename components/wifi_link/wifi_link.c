#include <stdio.h>
#include <string.h>
#include <time.h>
#include "wifi_link.h"
#include "time_service.h"
#include "cli.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define NVS_NS              "wifi"
#define CONNECT_TIMEOUT_MS  15000
#define NTP_TIMEOUT_MS      10000
#define NTP_PERIOD_MS       (24 * 3600 * 1000)
#define NTP_RETRY_MS        (30 * 60 * 1000)
#define BIT_GOT_IP          BIT0
#define BIT_FAIL            BIT1

static const char *TAG = "wifi";
static SemaphoreHandle_t s_mutex;
static EventGroupHandle_t s_events;
static volatile int64_t s_last_ntp;
static bool s_connecting;

static bool load_creds(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    const bool ok = nvs_get_str(h, "ssid", ssid, &ssid_len) == ESP_OK &&
                    nvs_get_str(h, "pass", pass, &pass_len) == ESP_OK && ssid[0];
    nvs_close(h);
    return ok;
}

static esp_err_t save_creds(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_str(h, "ssid", ssid);
        if (err == ESP_OK) {
            err = nvs_set_str(h, "pass", pass);
        }
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_events, BIT_GOT_IP);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && s_connecting) {
        const wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "rozłączono, powód %d", d->reason);
        xEventGroupSetBits(s_events, BIT_FAIL);
    }
}

/* Driver up for one job; caller holds the mutex */
static esp_err_t driver_up(void)
{
    const wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&cfg);
    if (err == ESP_OK) {
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        err = esp_wifi_start();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start: %s", esp_err_to_name(err));
        esp_wifi_deinit();
    }
    return err;
}

static void driver_down(void)
{
    esp_wifi_stop();
    esp_wifi_deinit();
}

static esp_err_t connect(void)
{
    char ssid[33], pass[65];
    if (!load_creds(ssid, sizeof(ssid), pass, sizeof(pass))) {
        return ESP_ERR_NOT_FOUND;
    }
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    xEventGroupClearBits(s_events, BIT_GOT_IP | BIT_FAIL);
    s_connecting = true;
    esp_wifi_connect();
    const EventBits_t bits = xEventGroupWaitBits(s_events, BIT_GOT_IP | BIT_FAIL, pdFALSE, pdFALSE,
                                                 pdMS_TO_TICKS(CONNECT_TIMEOUT_MS));
    s_connecting = false;
    if (!(bits & BIT_GOT_IP)) {
        ESP_LOGW(TAG, "nie połączono z \"%s\"", ssid);
        return ESP_ERR_TIMEOUT;
    }
    ESP_LOGI(TAG, "połączono z \"%s\"", ssid);
    return ESP_OK;
}

esp_err_t wifi_link_ntp_sync(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    esp_err_t err = driver_up();
    if (err == ESP_OK) {
        err = connect();
        if (err == ESP_OK) {
            esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            esp_netif_sntp_init(&cfg);
            err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(NTP_TIMEOUT_MS));
            esp_netif_sntp_deinit();
            if (err == ESP_OK) {
                const time_t now = time(NULL);
                time_service_set_utc(now);          /* system time is already set; this writes the RTC */
                s_last_ntp = now;
                ESP_LOGI(TAG, "NTP OK: %lld", (long long)now);
            } else {
                ESP_LOGW(TAG, "NTP: brak odpowiedzi");
            }
            esp_wifi_disconnect();
        }
        driver_down();
    }
    xSemaphoreGive(s_mutex);
    return err;
}

int64_t wifi_link_last_ntp(void)
{
    return s_last_ntp;
}

static int by_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)b)->rssi - ((const wifi_ap_record_t *)a)->rssi;
}

esp_err_t wifi_link_scan(wifi_ap_record_t *out, uint16_t *count)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    esp_err_t err = driver_up();
    if (err == ESP_OK) {
        const wifi_scan_config_t sc = {.show_hidden = true};
        err = esp_wifi_scan_start(&sc, true);
        if (err == ESP_OK) {
            err = esp_wifi_scan_get_ap_records(count, out);
            qsort(out, *count, sizeof(*out), by_rssi);
        }
        driver_down();
    }
    if (err != ESP_OK) {
        *count = 0;
    }
    xSemaphoreGive(s_mutex);
    return err;
}

/* Sync after boot, then once a day (retry after 30 min on failure) */
static void ntp_task(void *arg)
{
    for (;;) {
        char ssid[33], pass[65];
        TickType_t next = pdMS_TO_TICKS(NTP_PERIOD_MS);
        if (load_creds(ssid, sizeof(ssid), pass, sizeof(pass)) && wifi_link_ntp_sync() != ESP_OK) {
            next = pdMS_TO_TICKS(NTP_RETRY_MS);
        }
        vTaskDelay(next);
    }
}

static const char *auth_name(wifi_auth_mode_t a)
{
    switch (a) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: case WIFI_AUTH_WPA_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-E";
    case WIFI_AUTH_WPA3_PSK: case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA3";
    default: return "?";
    }
}

/* wifi | wifi set SSID PASS | wifi ntp | wifi scan */
static int cmd_wifi(int argc, char **argv)
{
    if (argc >= 4 && strcmp(argv[1], "set") == 0) {
        const esp_err_t err = save_creds(argv[2], argv[3]);
        printf("zapis: %s\n", esp_err_to_name(err));
    } else if (argc >= 2 && strcmp(argv[1], "ntp") == 0) {
        printf("NTP: %s\n", esp_err_to_name(wifi_link_ntp_sync()));
    } else if (argc >= 2 && strcmp(argv[1], "scan") == 0) {
        static wifi_ap_record_t aps[30];
        uint16_t n = sizeof(aps) / sizeof(aps[0]);
        const esp_err_t err = wifi_link_scan(aps, &n);
        printf("skan: %s, sieci: %u\n", esp_err_to_name(err), n);
        for (int i = 0; i < n; i++) {
            printf("  %4d dBm  ch%-2u %-6s %s\n", aps[i].rssi, aps[i].primary, auth_name(aps[i].authmode),
                   aps[i].ssid[0] ? (const char *)aps[i].ssid : "<ukryta>");
        }
    } else if (argc != 1) {
        printf("użycie: wifi | wifi set SSID HASŁO | wifi ntp | wifi scan\n");
        return 1;
    }
    char ssid[33], pass[65];
    printf("sieć: %s, ostatni NTP: %lld\n", load_creds(ssid, sizeof(ssid), pass, sizeof(pass)) ? ssid : "(brak)",
           (long long)s_last_ntp);
    return 0;
}

void wifi_link_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    const esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }
    esp_netif_create_default_wifi_sta();
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    xTaskCreate(ntp_task, "ntp", 4096, NULL, 3, NULL);

    static const esp_console_cmd_t cmd = {
        .command = "wifi",
        .help = "WiFi: wifi [set SSID HASŁO | ntp | scan]",
        .func = cmd_wifi,
    };
    cli_register(&cmd);
}
