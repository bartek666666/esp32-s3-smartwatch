#include <stdio.h>
#include <stdlib.h>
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
#include "esp_heap_caps.h"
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
static esp_err_t s_ntp_err;               /* result of the last NTP round */
static bool s_connecting;
static volatile uint8_t s_last_reason;     /* last WIFI_EVENT_STA_DISCONNECTED reason */

/* ---------- known networks: RAM copy of the NVS blob "nets", newest first ---------- */

typedef struct {
    char ssid[33];
    char pass[65];
} net_t;

static net_t *s_nets;                   /* WIFI_LINK_MAX_NETS entries in PSRAM (~3 KB) */
static int s_net_cnt;
static SemaphoreHandle_t s_nets_mutex;

static void nets_save(void)             /* caller holds s_nets_mutex */
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "nets", s_nets, s_net_cnt * sizeof(net_t));
        nvs_commit(h);
        nvs_close(h);
    }
}

static int nets_find(const char *ssid)  /* caller holds s_nets_mutex */
{
    for (int i = 0; i < s_net_cnt; i++) {
        if (strcmp(s_nets[i].ssid, ssid) == 0) {
            return i;
        }
    }
    return -1;
}

static void nets_remove(int i)          /* caller holds s_nets_mutex */
{
    memmove(&s_nets[i], &s_nets[i + 1], (s_net_cnt - i - 1) * sizeof(net_t));
    s_net_cnt--;
}

/* Adds or updates a network and moves it to the front (oldest falls off) */
static void nets_put(const char *ssid, const char *pass)
{
    xSemaphoreTake(s_nets_mutex, portMAX_DELAY);
    const int i = nets_find(ssid);
    if (i >= 0) {
        nets_remove(i);
    } else if (s_net_cnt == WIFI_LINK_MAX_NETS) {
        s_net_cnt--;
    }
    memmove(&s_nets[1], &s_nets[0], s_net_cnt * sizeof(net_t));
    strlcpy(s_nets[0].ssid, ssid, sizeof(s_nets[0].ssid));
    strlcpy(s_nets[0].pass, pass, sizeof(s_nets[0].pass));
    s_net_cnt++;
    nets_save();
    xSemaphoreGive(s_nets_mutex);
}

static bool nets_get(const char *ssid, char *pass, size_t pass_len)
{
    xSemaphoreTake(s_nets_mutex, portMAX_DELAY);
    const int i = nets_find(ssid);
    if (i >= 0) {
        strlcpy(pass, s_nets[i].pass, pass_len);
    }
    xSemaphoreGive(s_nets_mutex);
    return i >= 0;
}

/* Blob "nets"; first run after 4b: migrate the single "ssid"/"pass" pair */
static void nets_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    size_t len = WIFI_LINK_MAX_NETS * sizeof(net_t);
    if (nvs_get_blob(h, "nets", s_nets, &len) == ESP_OK) {
        s_net_cnt = (int)(len / sizeof(net_t));
    } else {
        net_t n = {0};
        size_t sl = sizeof(n.ssid), pl = sizeof(n.pass);
        if (nvs_get_str(h, "ssid", n.ssid, &sl) == ESP_OK && nvs_get_str(h, "pass", n.pass, &pl) == ESP_OK && n.ssid[0]) {
            s_nets[0] = n;
            s_net_cnt = 1;
            nvs_set_blob(h, "nets", s_nets, sizeof(net_t));
            ESP_LOGI(TAG, "migracja: \"%s\" na listę sieci", n.ssid);
        }
        nvs_erase_key(h, "ssid");
        nvs_erase_key(h, "pass");
        nvs_commit(h);
    }
    nvs_close(h);
}

bool wifi_link_is_known(const char *ssid)
{
    xSemaphoreTake(s_nets_mutex, portMAX_DELAY);
    const bool known = nets_find(ssid) >= 0;
    xSemaphoreGive(s_nets_mutex);
    return known;
}

bool wifi_link_forget(const char *ssid)
{
    xSemaphoreTake(s_nets_mutex, portMAX_DELAY);
    const int i = nets_find(ssid);
    if (i >= 0) {
        nets_remove(i);
        nets_save();
    }
    xSemaphoreGive(s_nets_mutex);
    return i >= 0;
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_events, BIT_GOT_IP);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && s_connecting) {
        const wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "rozłączono, powód %d", d->reason);
        s_last_reason = d->reason;
        xEventGroupSetBits(s_events, BIT_FAIL);
    }
}

static volatile bool s_airplane;

/* Driver up for one job; caller holds the mutex. Every WiFi job passes here: airplane mode stops it. */
static esp_err_t driver_up(void)
{
    if (s_airplane) {
        ESP_LOGW(TAG, "tryb samolotowy: WiFi zablokowane");
        return ESP_ERR_INVALID_STATE;
    }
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

/* ESP_ERR_INVALID_ARG = wrong password, ESP_ERR_NOT_FOUND = no such network, ESP_ERR_TIMEOUT = other */
static esp_err_t connect(const char *ssid, const char *pass)
{
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    xEventGroupClearBits(s_events, BIT_GOT_IP | BIT_FAIL);
    s_connecting = true;
    s_last_reason = 0;
    esp_wifi_connect();
    const EventBits_t bits = xEventGroupWaitBits(s_events, BIT_GOT_IP | BIT_FAIL, pdFALSE, pdFALSE,
                                                 pdMS_TO_TICKS(CONNECT_TIMEOUT_MS));
    s_connecting = false;
    if (!(bits & BIT_GOT_IP)) {
        ESP_LOGW(TAG, "nie połączono z \"%s\" (powód %d)", ssid, s_last_reason);
        esp_wifi_disconnect();
        switch (s_last_reason) {
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_MIC_FAILURE:
            return ESP_ERR_INVALID_ARG;
        case WIFI_REASON_NO_AP_FOUND:
            return ESP_ERR_NOT_FOUND;
        default:
            return ESP_ERR_TIMEOUT;
        }
    }
    ESP_LOGI(TAG, "połączono z \"%s\"", ssid);
    return ESP_OK;
}

/* Connected: one NTP round; caller holds the mutex */
static esp_err_t sync_time(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&cfg);
    const esp_err_t err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(NTP_TIMEOUT_MS));
    esp_netif_sntp_deinit();
    s_ntp_err = err;
    if (err == ESP_OK) {
        const time_t now = time(NULL);
        time_service_set_utc(now);          /* system time is already set; this writes the RTC */
        s_last_ntp = now;
        ESP_LOGI(TAG, "NTP OK: %lld", (long long)now);
    } else {
        ESP_LOGW(TAG, "NTP: brak odpowiedzi");
    }
    return err;
}

/* Connect with the given credentials and sync; save=true stores them on success */
static esp_err_t connect_and_sync(const char *ssid, const char *pass, bool save)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    esp_err_t err = driver_up();
    if (err == ESP_OK) {
        err = connect(ssid, pass);
        if (err == ESP_OK) {
            if (save) {
                nets_put(ssid, pass);
            }
            sync_time();                    /* a failed NTP round doesn't make the join fail */
            esp_wifi_disconnect();
        }
        driver_down();
    }
    xSemaphoreGive(s_mutex);
    return err;
}

static int by_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)b)->rssi - ((const wifi_ap_record_t *)a)->rssi;
}

/* Scan, then connect to the strongest known network in range; caller holds the mutex, driver up.
 * ssid_out (>= 33 B, optional) gets the network name. */
static esp_err_t connect_best_known(char *ssid_out)
{
    static wifi_ap_record_t aps[20];
    uint16_t n = sizeof(aps) / sizeof(aps[0]);
    const wifi_scan_config_t sc = {0};
    if (esp_wifi_scan_start(&sc, true) != ESP_OK || esp_wifi_scan_get_ap_records(&n, aps) != ESP_OK) {
        return ESP_FAIL;
    }
    qsort(aps, n, sizeof(aps[0]), by_rssi);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    for (int i = 0; i < n; i++) {
        char pass[65];
        const char *ssid = (const char *)aps[i].ssid;
        if (!ssid[0] || !nets_get(ssid, pass, sizeof(pass))) {
            continue;
        }
        if (connect(ssid, pass) == ESP_OK) {
            if (ssid_out) {
                strlcpy(ssid_out, ssid, 33);
            }
            return ESP_OK;
        }
        err = ESP_ERR_TIMEOUT;
    }
    return err;
}

static esp_err_t ntp_via_known(void)
{
    esp_err_t err = connect_best_known(NULL);
    if (err == ESP_OK) {
        err = sync_time();
        esp_wifi_disconnect();
    }
    return err;
}

esp_err_t wifi_link_ntp_sync(void)
{
    if (wifi_link_known_count() == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    esp_err_t err = driver_up();
    if (err == ESP_OK) {
        err = ntp_via_known();
        driver_down();
    }
    xSemaphoreGive(s_mutex);
    return err;
}

int wifi_link_known_count(void)
{
    return s_net_cnt;
}

esp_err_t wifi_link_join_known(const char *ssid)
{
    char pass[65];
    if (!nets_get(ssid, pass, sizeof(pass))) {
        return ESP_ERR_NOT_FOUND;
    }
    return connect_and_sync(ssid, pass, true);
}

esp_err_t wifi_link_join(const char *ssid, const char *pass)
{
    return connect_and_sync(ssid, pass, true);
}

int64_t wifi_link_last_ntp(void)
{
    return s_last_ntp;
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

/* ---------- promiscuous session (sniffer tools) ---------- */

static TaskHandle_t s_promisc_task;
static volatile bool s_promisc_on;
static struct {
    uint32_t filter;
    uint8_t channel;
    wifi_link_promisc_cb_t cb;
} s_promisc;

/* Holds the mutex and the driver for the whole session; WiFi init needs an INTERNAL stack */
static void promisc_task(void *arg)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (driver_up() == ESP_OK) {
        const wifi_promiscuous_filter_t f = {.filter_mask = s_promisc.filter};
        esp_wifi_set_promiscuous_filter(&f);
        esp_wifi_set_promiscuous_rx_cb((wifi_promiscuous_cb_t)s_promisc.cb);
        esp_wifi_set_promiscuous(true);
        esp_wifi_set_channel(s_promisc.channel, WIFI_SECOND_CHAN_NONE);
        s_promisc_on = true;
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        s_promisc_on = false;
        esp_wifi_set_promiscuous(false);
        driver_down();
    }
    xSemaphoreGive(s_mutex);
    s_promisc_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t wifi_link_promisc_start(uint32_t filter_mask, uint8_t channel, wifi_link_promisc_cb_t cb)
{
    for (int i = 0; s_promisc_task && i < 100; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));          /* previous session still shutting down */
    }
    if (s_promisc_task) {
        return ESP_ERR_INVALID_STATE;
    }
    s_promisc.filter = filter_mask;
    s_promisc.channel = channel ? channel : 1;
    s_promisc.cb = cb;
    return xTaskCreate(promisc_task, "wifi_promisc", 3072, NULL, 4, &s_promisc_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t wifi_link_set_channel(uint8_t channel)
{
    return s_promisc_on ? esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) : ESP_ERR_INVALID_STATE;
}

bool wifi_link_promisc_active(void)
{
    return s_promisc_on;
}

void wifi_link_promisc_stop(void)
{
    if (s_promisc_task) {
        xTaskNotifyGive(s_promisc_task);
    }
}

/* ---------- STA session (LAN tools): connected until _stop() ---------- */

static TaskHandle_t s_sta_task;
static wifi_link_sta_cb_t s_sta_cb;
static char s_sta_ssid[33];          /* empty = strongest known */
static esp_netif_t *s_sta_netif;

static void sta_task(void *arg)
{
    char ssid[33] = "";
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    esp_err_t err = driver_up();
    if (err == ESP_OK) {
        if (s_sta_ssid[0]) {
            char pass[65];
            strlcpy(ssid, s_sta_ssid, sizeof(ssid));
            err = nets_get(ssid, pass, sizeof(pass)) ? connect(ssid, pass) : ESP_ERR_NOT_FOUND;
        } else {
            err = connect_best_known(ssid);
        }
        s_sta_cb(err, ssid);
        if (err == ESP_OK) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            esp_wifi_disconnect();
        }
        driver_down();
    } else {
        s_sta_cb(err, ssid);
    }
    xSemaphoreGive(s_mutex);
    s_sta_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t wifi_link_sta_start(const char *ssid, wifi_link_sta_cb_t cb)
{
    for (int i = 0; s_sta_task && i < 100; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (s_sta_task) {
        return ESP_ERR_INVALID_STATE;
    }
    s_sta_cb = cb;
    strlcpy(s_sta_ssid, ssid ? ssid : "", sizeof(s_sta_ssid));
    return xTaskCreate(sta_task, "wifi_sta", 3584, NULL, 4, &s_sta_task) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void wifi_link_sta_stop(void)
{
    if (s_sta_task) {
        xTaskNotifyGive(s_sta_task);
    }
}

esp_netif_t *wifi_link_netif(void)
{
    return s_sta_netif;
}

/* Sync after boot, then once a day (retry after 30 min on failure) */
static void ntp_task(void *arg)
{
    for (;;) {
        TickType_t next = pdMS_TO_TICKS(NTP_PERIOD_MS);
        if (s_airplane) {
            next = pdMS_TO_TICKS(NTP_RETRY_MS);         /* try again after airplane mode */
        } else if (wifi_link_known_count() > 0 && wifi_link_ntp_sync() != ESP_OK) {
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

/* wifi | wifi set SSID PASS | wifi forget SSID | wifi ntp | wifi scan */
static int cmd_wifi(int argc, char **argv)
{
    if (argc >= 4 && strcmp(argv[1], "set") == 0) {
        nets_put(argv[2], argv[3]);             /* stored without a connection test */
    } else if (argc >= 3 && strcmp(argv[1], "forget") == 0) {
        printf("%s\n", wifi_link_forget(argv[2]) ? "zapomniana" : "nie ma takiej");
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
        printf("użycie: wifi | wifi set SSID HASŁO | wifi forget SSID | wifi ntp | wifi scan\n");
        return 1;
    }
    xSemaphoreTake(s_nets_mutex, portMAX_DELAY);
    printf("zapisane sieci: %d, ostatni NTP: %lld\n", s_net_cnt, (long long)s_last_ntp);
    for (int i = 0; i < s_net_cnt; i++) {
        printf("  %d. %s\n", i + 1, s_nets[i].ssid);
    }
    xSemaphoreGive(s_nets_mutex);
    return 0;
}

void wifi_link_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    s_nets_mutex = xSemaphoreCreateMutex();
    s_nets = heap_caps_calloc(WIFI_LINK_MAX_NETS, sizeof(net_t), MALLOC_CAP_SPIRAM);
    s_events = xEventGroupCreate();
    nets_load();
    ESP_ERROR_CHECK(esp_netif_init());
    const esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }
    s_sta_netif = esp_netif_create_default_wifi_sta();
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    xTaskCreate(ntp_task, "ntp", 4096, NULL, 3, NULL);

    static const esp_console_cmd_t cmd = {
        .command = "wifi",
        .help = "WiFi: wifi [set SSID HASŁO | forget SSID | ntp | scan]",
        .func = cmd_wifi,
    };
    cli_register(&cmd);
}

void wifi_link_set_airplane(bool on)
{
    s_airplane = on;
}
