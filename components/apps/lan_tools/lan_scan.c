#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lan_tools.h"
#include "lan_names.h"
#include "wifi_link.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "sd_store.h"
#include "oui.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_netif_net_stack.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "lwip/etharp.h"
#include "lwip/tcpip.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define MAX_HOSTS       64
#define ARP_BATCH       8       /* lwIP ARP table holds ARP_TABLE_SIZE (10) entries */
#define ARP_WAIT_MS     300
#define NAME_TIMEOUT_MS 350
#define PORT_TIMEOUT_MS 400
#define PORT_PARALLEL   8       /* CONFIG_LWIP_MAX_SOCKETS is 10 */
#define ROW_W           340

typedef struct {
    uint32_t ip;                /* host byte order */
    uint8_t mac[6];
    char vendor[24];
    char name[40];
} host_t;

typedef enum { PH_CONNECT, PH_SWEEP, PH_NAMES, PH_DONE, PH_FAIL } phase_t;

static host_t *s_hosts;         /* PSRAM; written by the worker under the LVGL lock */
static int s_host_cnt;
static uint32_t s_self, s_gw, s_mask, s_dns;
static char s_ssid[33];
static volatile phase_t s_phase;
static volatile int s_progress, s_total;
static volatile bool s_running;         /* LAN tool (list or port view) open */
static lv_obj_t *s_list;
static lv_timer_t *s_timer;
static bool s_replaced;                 /* LAN view closed by opening the port view */
static int s_shown_cnt;
static phase_t s_shown_phase;

/* ---------- ARP sweep: lwIP calls run in the tcpip thread ---------- */

typedef struct {
    struct netif *netif;
    uint32_t first;
    int count;
    struct {
        uint32_t ip;
        uint8_t mac[6];
    } found[ARP_TABLE_SIZE];
    int found_cnt;
    SemaphoreHandle_t done;
} arp_job_t;

static void arp_request_cb(void *arg)
{
    arp_job_t *j = arg;
    for (int i = 0; i < j->count; i++) {
        ip4_addr_t a;
        a.addr = lwip_htonl(j->first + i);
        etharp_request(j->netif, &a);
    }
    xSemaphoreGive(j->done);
}

static void arp_read_cb(void *arg)
{
    arp_job_t *j = arg;
    j->found_cnt = 0;
    for (size_t i = 0; i < ARP_TABLE_SIZE; i++) {
        ip4_addr_t *ip;
        struct netif *nif;
        struct eth_addr *eth;
        if (etharp_get_entry(i, &ip, &nif, &eth) && nif == j->netif) {
            j->found[j->found_cnt].ip = lwip_ntohl(ip->addr);
            memcpy(j->found[j->found_cnt].mac, eth->addr, 6);
            j->found_cnt++;
        }
    }
    xSemaphoreGive(j->done);
}

static void add_host(uint32_t ip, const uint8_t *mac)
{
    if ((ip & s_mask) != (s_self & s_mask)) {
        return;
    }
    for (int i = 0; i < s_host_cnt; i++) {
        if (s_hosts[i].ip == ip) {
            return;
        }
    }
    if (s_host_cnt >= MAX_HOSTS) {
        return;
    }
    host_t h = {.ip = ip};
    memcpy(h.mac, mac, 6);
    oui_lookup(h.mac, h.vendor, sizeof(h.vendor));
    lvgl_port_lock(0);
    s_hosts[s_host_cnt++] = h;
    lvgl_port_unlock();
}

static void sweep(struct netif *nif)
{
    arp_job_t *j = heap_caps_calloc(1, sizeof(arp_job_t), MALLOC_CAP_SPIRAM);
    j->netif = nif;
    j->done = xSemaphoreCreateBinary();
    const uint32_t base = s_self & s_mask;
    int hosts = (int)(~s_mask) - 1;
    s_total = hosts > 254 ? 254 : hosts;
    for (int first = 1; first <= s_total && s_running; first += ARP_BATCH) {
        j->first = base + first;
        j->count = first + ARP_BATCH - 1 <= s_total ? ARP_BATCH : s_total - first + 1;
        tcpip_callback(arp_request_cb, j);
        xSemaphoreTake(j->done, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(ARP_WAIT_MS));
        tcpip_callback(arp_read_cb, j);
        xSemaphoreTake(j->done, portMAX_DELAY);
        for (int i = 0; i < j->found_cnt; i++) {
            add_host(j->found[i].ip, j->found[i].mac);
        }
        s_progress = first + j->count - 1;
    }
    vSemaphoreDelete(j->done);
    free(j);
}

static int by_ip(const void *a, const void *b)
{
    const uint32_t x = ((const host_t *)a)->ip, y = ((const host_t *)b)->ip;
    return (x > y) - (x < y);
}

/* ---------- worker: session callback -> sweep -> names ---------- */

static TaskHandle_t s_worker;

static void on_session(esp_err_t result, const char *ssid)
{
    strlcpy(s_ssid, ssid, sizeof(s_ssid));
    if (result != ESP_OK) {
        s_phase = PH_FAIL;
    }
    if (s_worker) {
        xTaskNotifyGive(s_worker);
    }
}

static void worker(void *arg)
{
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(60000)) && s_running && s_phase != PH_FAIL) {
        esp_netif_t *netif = wifi_link_netif();
        esp_netif_ip_info_t ip;
        esp_netif_dns_info_t dns = {0};
        esp_netif_get_ip_info(netif, &ip);
        esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);
        s_self = lwip_ntohl(ip.ip.addr);
        s_gw = lwip_ntohl(ip.gw.addr);
        s_mask = lwip_ntohl(ip.netmask.addr);
        s_dns = lwip_ntohl(dns.ip.u_addr.ip4.addr);
        if ((~s_mask) > 255) {
            s_mask = 0xFFFFFF00;        /* bigger than /24: scan only our /24 */
        }
        uint8_t self_mac[6];
        esp_netif_get_mac(netif, self_mac);
        add_host(s_self, self_mac);
        s_phase = PH_SWEEP;
        sweep(esp_netif_get_netif_impl(netif));

        s_phase = PH_NAMES;
        for (int i = 0; i < s_host_cnt && s_running; i++) {
            char name[40];
            if (s_hosts[i].ip != s_self && lan_reverse_name(s_hosts[i].ip, s_dns, name, sizeof(name), NAME_TIMEOUT_MS)) {
                lvgl_port_lock(0);
                strlcpy(s_hosts[i].name, name, sizeof(s_hosts[i].name));
                lvgl_port_unlock();
            }
            s_progress = i + 1;
        }
        lvgl_port_lock(0);
        qsort(s_hosts, s_host_cnt, sizeof(host_t), by_ip);
        lvgl_port_unlock();
        s_phase = PH_DONE;
    }
    s_worker = NULL;
    vTaskDelete(NULL);
}

/* ---------- port view ---------- */

static const struct {
    uint16_t port;
    const char *name;
} PORTS[] = {
    {21, "FTP"}, {22, "SSH"}, {23, "TELNET"}, {25, "SMTP"}, {53, "DNS"}, {80, "HTTP"}, {139, "NETBIOS"},
    {443, "HTTPS"}, {445, "SMB"}, {515, "LPD"}, {554, "RTSP"}, {631, "IPP"}, {1400, "SONOS"}, {1883, "MQTT"},
    {2049, "NFS"}, {3000, "WEB/GRAFANA"}, {3001, "UPTIME KUMA"}, {3306, "MYSQL"}, {3389, "RDP"}, {4533, "NAVIDROME"},
    {5000, "WEB"}, {5030, "SLSKD"}, {5055, "JELLYSEERR"}, {5432, "POSTGRES"}, {5900, "VNC"}, {6053, "ESPHOME"},
    {6767, "BAZARR"}, {7878, "RADARR"}, {8008, "CHROMECAST"}, {8080, "HTTP-ALT"}, {8096, "JELLYFIN"},
    {8112, "DELUGE"}, {8123, "HOME ASSISTANT"}, {8265, "TDARR"}, {8291, "WINBOX"}, {8443, "HTTPS-ALT"},
    {8686, "LIDARR"}, {8787, "READARR"}, {8883, "MQTT-TLS"}, {8989, "SONARR"}, {9000, "WEB/PORTAINER"},
    {9090, "COCKPIT/PROM"}, {9091, "TRANSMISSION"}, {9100, "DRUKARKA"}, {9443, "PORTAINER"}, {9696, "PROWLARR"},
    {32400, "PLEX"}, {51820, "WIREGUARD?"},
};
#define PORT_CNT (sizeof(PORTS) / sizeof(PORTS[0]))
#define MAX_OPEN 64

static host_t s_target;
static bool s_port_full;                /* 1..65535 instead of the PORTS list */
static int s_port_total;
static uint16_t s_open[MAX_OPEN];
static volatile int s_open_cnt;
static volatile int s_port_done;
static volatile bool s_port_running;
static TaskHandle_t s_port_task;
static lv_obj_t *s_port_list;
static lv_timer_t *s_port_timer;
static int s_port_shown;

static const char *port_name(uint16_t port)
{
    for (size_t i = 0; i < PORT_CNT; i++) {
        if (PORTS[i].port == port) {
            return PORTS[i].name;
        }
    }
    return "";
}

static uint16_t port_at(int idx)
{
    return s_port_full ? (uint16_t)(idx + 1) : PORTS[idx].port;
}

/* Probe a batch of ports at once. Closed ports answer RST at once on a LAN, so the batch ends as soon as every
   socket is decided and only filtered ports wait for the full timeout. */
static void probe_batch(int first, int n)
{
    int socks[PORT_PARALLEL];
    int pending = 0;
    for (int i = 0; i < n; i++) {
        socks[i] = socket(AF_INET, SOCK_STREAM, 0);
        if (socks[i] < 0) {
            continue;
        }
        fcntl(socks[i], F_SETFL, O_NONBLOCK);
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port_at(first + i)),
                                .sin_addr.s_addr = htonl(s_target.ip)};
        if (connect(socks[i], (struct sockaddr *)&a, sizeof(a)) < 0 && errno != EINPROGRESS) {
            close(socks[i]);
            socks[i] = -1;
            continue;
        }
        pending++;
    }
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(PORT_TIMEOUT_MS);
    while (pending > 0 && s_port_running) {
        const TickType_t now = xTaskGetTickCount();
        if ((int32_t)(deadline - now) <= 0) {
            break;
        }
        fd_set w, x;
        FD_ZERO(&w);
        FD_ZERO(&x);
        int maxfd = -1;
        for (int i = 0; i < n; i++) {
            if (socks[i] >= 0) {
                FD_SET(socks[i], &w);
                FD_SET(socks[i], &x);
                maxfd = socks[i] > maxfd ? socks[i] : maxfd;
            }
        }
        const uint32_t left_ms = pdTICKS_TO_MS(deadline - now);
        struct timeval tv = {.tv_sec = left_ms / 1000, .tv_usec = (left_ms % 1000) * 1000};
        if (select(maxfd + 1, NULL, &w, &x, &tv) <= 0) {
            break;
        }
        for (int i = 0; i < n; i++) {
            if (socks[i] < 0 || !(FD_ISSET(socks[i], &w) || FD_ISSET(socks[i], &x))) {
                continue;
            }
            int err = -1;
            socklen_t len = sizeof(err);
            if (getsockopt(socks[i], SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0 && s_open_cnt < MAX_OPEN) {
                s_open[s_open_cnt] = port_at(first + i);
                s_open_cnt = s_open_cnt + 1;
            }
            close(socks[i]);
            socks[i] = -1;
            pending--;
        }
    }
    for (int i = 0; i < n; i++) {
        if (socks[i] >= 0) {
            close(socks[i]);
        }
    }
}

static void port_task(void *arg)
{
    esp_wifi_set_ps(WIFI_PS_NONE);      /* modem sleep adds up to a beacon interval to every round trip */
    for (int first = 0; first < s_port_total && s_port_running; first += PORT_PARALLEL) {
        const int n = first + PORT_PARALLEL <= s_port_total ? PORT_PARALLEL : s_port_total - first;
        probe_batch(first, n);
        s_port_done = first + n;
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    s_port_running = false;
    s_port_task = NULL;
    vTaskDelete(NULL);
}

static void port_ui_cb(lv_timer_t *t)
{
    const int done = s_port_done;
    const int open = s_open_cnt;
    for (int i = s_port_shown; i < open; i++) {
        lv_obj_t *l = ui_theme_label(s_port_list, &font_hud_18, ui_pal.secondary, "");
        lv_label_set_text_fmt(l, "%5u  %s", s_open[i], port_name(s_open[i]));
    }
    s_port_shown = open;
    char status[48];
    if (s_port_running) {
        snprintf(status, sizeof(status), TR("%s %d%%  ::  OTWARTE %d", "%s %d%%  ::  OPEN %d"), s_port_full ? TR("PEŁNY", "FULL") : TR("PORTY", "PORTS"),
                 done * 100 / s_port_total, open);
    } else {
        snprintf(status, sizeof(status), open ? TR("GOTOWE  ::  OTWARTE %d z %d", "DONE  ::  OPEN %d of %d") : TR("GOTOWE  ::  BRAK OTWARTYCH (%d/%d)", "DONE  ::  NONE OPEN (%d/%d)"),
                 open, done);
    }
    tool_view_set_status(status);
}

static void port_start(bool full)
{
    while (s_port_task) {
        vTaskDelay(pdMS_TO_TICKS(10));  /* a previous scan is still closing its sockets (<= PORT_TIMEOUT_MS) */
    }
    s_port_full = full;
    s_port_total = full ? 65535 : (int)PORT_CNT;
    s_open_cnt = 0;
    s_port_done = 0;
    s_port_shown = 0;
    lv_obj_clean(s_port_list);
    s_port_running = true;
    tool_view_set_status(full ? TR("PEŁNY...", "FULL...") : TR("PORTY...", "PORTS..."));
    xTaskCreate(port_task, "ports", 3584, NULL, 3, &s_port_task);
}

static void full_cb(void)
{
    if (s_port_running) {
        tool_view_toast(TR("SKAN W TOKU", "SCAN RUNNING"), TOOL_TOAST_ERR);
        return;
    }
    port_start(true);
}

static void open_lan_view(bool keep);

static void port_on_close(void)
{
    s_port_running = false;
    lv_timer_delete(s_port_timer);
    s_port_timer = NULL;
    s_port_list = NULL;
    if (s_running) {
        open_lan_view(true);            /* back to the host list, the session stays */
    }
}

static void open_ports(void *arg)
{
    s_target = s_hosts[(int)(intptr_t)arg];
    char title[40];
    snprintf(title, sizeof(title), "%lu.%lu.%lu.%lu", (unsigned long)(s_target.ip >> 24),
             (unsigned long)(s_target.ip >> 16 & 0xFF), (unsigned long)(s_target.ip >> 8 & 0xFF),
             (unsigned long)(s_target.ip & 0xFF));
    s_replaced = true;
    s_port_list = tool_view_open(title, port_on_close);
    s_replaced = false;
    tool_view_add_action(TR("PEŁNY", "FULL"), full_cb);
    port_start(false);
    s_port_timer = lv_timer_create(port_ui_cb, 300, NULL);
}

/* ---------- LAN list ---------- */

static void row_cb(lv_event_t *e)
{
    if (s_phase == PH_SWEEP) {
        return;                         /* list still growing */
    }
    lv_async_call(open_ports, lv_event_get_user_data(e));
}

static void add_row(int idx)
{
    const host_t *h = &s_hosts[idx];
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 68);
    lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
    lv_obj_set_scrollable(row, false);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)idx);

    const char *tag = h->ip == s_self ? TR("  [ZEGAREK]", "  [WATCH]") : h->ip == s_gw ? "  [ROUTER]" : "";
    lv_obj_t *top = ui_theme_label(row, &font_hud_18, ui_pal.main, "");
    lv_label_set_text_fmt(top, "%lu.%lu.%lu.%lu%s", (unsigned long)(h->ip >> 24), (unsigned long)(h->ip >> 16 & 0xFF),
                          (unsigned long)(h->ip >> 8 & 0xFF), (unsigned long)(h->ip & 0xFF), tag);
    lv_obj_align(top, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *mid = ui_theme_label(row, &font_hud_18, h->name[0] ? ui_pal.main : ui_pal.secondary,
                                   h->name[0] ? h->name : h->vendor);
    lv_label_set_long_mode(mid, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(mid, ROW_W);
    lv_obj_align(mid, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *bot = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
    lv_label_set_text_fmt(bot, "%02X:%02X:%02X:%02X:%02X:%02X  %s", h->mac[0], h->mac[1], h->mac[2], h->mac[3],
                          h->mac[4], h->mac[5], h->name[0] ? h->vendor : "");
    lv_label_set_long_mode(bot, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(bot, ROW_W);
    lv_obj_set_style_text_opa(bot, 170, 0);
    lv_obj_align(bot, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void lan_ui_cb(lv_timer_t *t)
{
    char status[64];
    switch (s_phase) {
    case PH_CONNECT:
        snprintf(status, sizeof(status), TR("ŁĄCZENIE: %s...", "CONNECTING: %s..."), s_ssid);
        break;
    case PH_SWEEP:
        snprintf(status, sizeof(status), "%s  ::  ARP %d/%d  ::  %d", s_ssid, s_progress, s_total, s_host_cnt);
        break;
    case PH_NAMES:
        snprintf(status, sizeof(status), TR("NAZWY %d/%d", "NAMES %d/%d"), s_progress, s_host_cnt);
        break;
    case PH_DONE:
        snprintf(status, sizeof(status), TR("%s  ::  URZĄDZEŃ %d", "%s  ::  DEVICES %d"), s_ssid, s_host_cnt);
        break;
    case PH_FAIL:
        snprintf(status, sizeof(status), TR("NIE POŁĄCZONO: %s", "NOT CONNECTED: %s"), s_ssid);
        break;
    }
    tool_view_set_status(status);
    if (s_host_cnt == s_shown_cnt && s_phase == s_shown_phase && s_phase != PH_NAMES) {
        return;
    }
    s_shown_cnt = s_host_cnt;
    s_shown_phase = s_phase;
    const int32_t y = lv_obj_get_scroll_y(s_list);
    lv_obj_clean(s_list);
    for (int i = 0; i < s_host_cnt; i++) {
        add_row(i);
    }
    lv_obj_update_layout(s_list);
    lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);
}

static void act_save(void)
{
    char path[48];
    FILE *f = sd_store_csv_open("lan", "ip,mac,producent,nazwa", path);
    if (!f) {
        tool_view_toast(TR("BRAK KARTY SD", "NO SD CARD"), TOOL_TOAST_ERR);
        return;
    }
    for (int i = 0; i < s_host_cnt; i++) {
        const host_t *h = &s_hosts[i];
        fprintf(f, "%lu.%lu.%lu.%lu,%02X:%02X:%02X:%02X:%02X:%02X,\"%s\",\"%s\"\n", (unsigned long)(h->ip >> 24),
                (unsigned long)(h->ip >> 16 & 0xFF), (unsigned long)(h->ip >> 8 & 0xFF), (unsigned long)(h->ip & 0xFF),
                h->mac[0], h->mac[1], h->mac[2], h->mac[3], h->mac[4], h->mac[5], h->vendor, h->name);
    }
    fclose(f);
    char msg[80];
    snprintf(msg, sizeof(msg), TR("ZAPISANO %d\n%s", "SAVED %d\n%s"), s_host_cnt, path);
    tool_view_toast(msg, TOOL_TOAST_OK);
}

static void lan_on_close(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_list = NULL;
    if (!s_replaced) {
        s_running = false;              /* leaving the tool: end the WiFi session */
        wifi_link_sta_stop();
    }
}

static void open_lan_view(bool keep)
{
    s_list = tool_view_open(TR("LAN SKAN", "LAN SCAN"), lan_on_close);
    tool_view_add_action(TR("ZAPIS", "SAVE"), act_save);
    s_shown_cnt = -1;
    s_timer = lv_timer_create(lan_ui_cb, 500, NULL);
    lan_ui_cb(s_timer);
    (void)keep;
}

/* ---------- network picker: known networks in range ---------- */

#define PICK_MAX 20

static wifi_ap_record_t *s_aps;         /* PSRAM */
static uint16_t s_ap_cnt;
static volatile bool s_pick_open;
static TaskHandle_t s_pick_task;
static lv_obj_t *s_pick_list;

static void start_session(void *arg)
{
    const char *ssid = arg;
    if (s_running || s_worker) {
        return;                         /* double tap */
    }
    s_host_cnt = 0;
    s_progress = s_total = 0;
    strlcpy(s_ssid, ssid, sizeof(s_ssid));
    s_phase = PH_CONNECT;
    s_running = true;
    open_lan_view(false);
    xTaskCreate(worker, "lan", 4096, NULL, 3, &s_worker);
    if (wifi_link_sta_start(ssid, on_session) != ESP_OK) {
        s_phase = PH_FAIL;
    }
}

static void pick_row_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    static char ssid[33];
    strlcpy(ssid, (const char *)s_aps[i].ssid, sizeof(ssid));
    lv_async_call(start_session, ssid);
}

/* LVGL task: fill the picker with the scan result */
static void pick_show(void *arg)
{
    if (!s_pick_open) {
        return;
    }
    int known = 0, last = -1;
    for (int i = 0; i < s_ap_cnt; i++) {
        const char *ssid = (const char *)s_aps[i].ssid;
        bool dup = false;
        for (int j = 0; j < i && !dup; j++) {
            dup = strcmp(ssid, (const char *)s_aps[j].ssid) == 0;   /* sorted by RSSI: keep the strongest AP */
        }
        if (!ssid[0] || dup || !wifi_link_is_known(ssid)) {
            continue;
        }
        known++;
        last = i;
        lv_obj_t *row = lv_obj_create(s_pick_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, ROW_W, 34);
        lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
        lv_obj_set_scrollable(row, false);
        lv_obj_add_event_cb(row, pick_row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = ui_theme_label(row, &font_hud_24, ui_pal.main, ssid);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(l, ROW_W - 80);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_t *r = ui_theme_label(row, &font_hud_18, ui_pal.secondary, "");
        lv_label_set_text_fmt(r, "%d dBm", s_aps[i].rssi);
        lv_obj_align(r, LV_ALIGN_RIGHT_MID, 0, 0);
    }
    if (known == 1) {
        static char ssid[33];
        strlcpy(ssid, (const char *)s_aps[last].ssid, sizeof(ssid));
        start_session(ssid);            /* only one choice: go straight in */
        return;
    }
    tool_view_set_status(known ? TR("WYBIERZ SIEĆ", "CHOOSE NETWORK") : TR("BRAK ZNANEJ SIECI W ZASIĘGU", "NO KNOWN NETWORK IN RANGE"));
}

static void pick_task(void *arg)
{
    s_ap_cnt = PICK_MAX;
    if (wifi_link_scan(s_aps, &s_ap_cnt) != ESP_OK) {
        s_ap_cnt = 0;
    }
    lvgl_port_lock(0);
    pick_show(NULL);
    lvgl_port_unlock();
    s_pick_task = NULL;
    vTaskDelete(NULL);
}

static void pick_on_close(void)
{
    s_pick_open = false;
    s_pick_list = NULL;
}

void lan_scan_open(void)
{
    if (!s_hosts) {
        s_hosts = heap_caps_calloc(MAX_HOSTS, sizeof(host_t), MALLOC_CAP_SPIRAM);
        s_aps = heap_caps_calloc(PICK_MAX, sizeof(wifi_ap_record_t), MALLOC_CAP_SPIRAM);
    }
    if (s_running || s_worker || s_pick_task) {
        return;                         /* previous session still closing */
    }
    s_pick_list = tool_view_open(TR("LAN: SIEĆ", "LAN: NETWORK"), pick_on_close);
    s_pick_open = true;
    tool_view_set_status(TR("SZUKANIE ZNANYCH SIECI...", "LOOKING FOR KNOWN NETWORKS..."));
    xTaskCreate(pick_task, "lan_pick", 3072, NULL, 3, &s_pick_task);
}
