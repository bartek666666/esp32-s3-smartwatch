#include <string.h>
#include "ble_link.h"
#include "ble_hid_priv.h"
#include "esp_log.h"
#include "cli.h"
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "store/config/ble_store_config.h"

void ble_store_config_init(void);       /* not in the public header (as in the NimBLE examples) */

#define LINE_MAX        2048
#define MAX_SUBS        3
#define SEND_RETRIES    50

static const char *TAG = "ble";

/* 6e40000X-b5a3-f393-e0a9-e50e24dcca9e, little endian */
#define NUS_UUID(x) BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, \
                                     0x93, 0xf3, 0xa3, 0xb5, (x), 0x00, 0x40, 0x6e)
static const ble_uuid128_t s_uuid_svc = NUS_UUID(0x01);
static const ble_uuid128_t s_uuid_rx = NUS_UUID(0x02);
static const ble_uuid128_t s_uuid_tx = NUS_UUID(0x03);

static ble_link_line_cb_t s_on_line;
static ble_link_conn_cb_t s_subs[MAX_SUBS];
static int s_sub_cnt;
static uint8_t s_own_addr_type;
static uint16_t s_tx_handle;
static volatile uint16_t s_conn_nus = BLE_HS_CONN_HANDLE_NONE;   /* the phone (subscribed to TX) */
static volatile int s_conn_cnt;
static bool s_hid_adv;                  /* PILOT open: advertise as a keyboard */
static volatile bool s_airplane;        /* no advertising, no connections, no scanning */
static char s_name[32];
static volatile bool s_tx_subscribed;
static char *s_line;                    /* PSRAM; touched only in the host task */
static size_t s_line_len;

#define MAX_SCAN_SUBS   4

static struct {
    ble_link_adv_cb_t cb;
    bool active;
    uint8_t duty;
} s_scan_subs[MAX_SCAN_SUBS];
static portMUX_TYPE s_scan_lock = portMUX_INITIALIZER_UNLOCKED;

static void advertise(void);

static void notify_subs(bool connected)
{
    for (int i = 0; i < s_sub_cnt; i++) {
        s_subs[i](connected);
    }
}

/* Bytes from the phone: assemble lines; overlong lines are dropped up to the next '\n' */
static void feed(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        const char c = (char)data[i];
        if (c == '\n') {
            if (s_line_len <= LINE_MAX - 1) {
                s_line[s_line_len] = '\0';
                s_on_line(s_line, s_line_len);
            } else {
                ESP_LOGW(TAG, "linia za długa, pominięta");
            }
            s_line_len = 0;
        } else if (s_line_len < LINE_MAX - 1) {
            s_line[s_line_len++] = c;
        } else {
            s_line_len = LINE_MAX;      /* overflow marker */
        }
    }
}

static int rx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    for (const struct os_mbuf *om = ctxt->om; om; om = SLIST_NEXT(om, om_next)) {
        feed(om->om_data, om->om_len);
    }
    return 0;
}

static int tx_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    return 0;                           /* notify only; reads return an empty value */
}

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_uuid_svc.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_uuid_rx.u,
                .access_cb = rx_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_uuid_tx.u,
                .access_cb = tx_access,
                .val_handle = &s_tx_handle,
                .flags = BLE_GATT_CHR_F_NOTIFY,
            },
            {0},
        },
    },
    {0},
};

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status != 0) {
            ESP_LOGW(TAG, "połączenie nieudane: %d", ev->connect.status);
            advertise();
            return 0;
        }
        s_conn_cnt++;
        s_line_len = 0;
        ESP_LOGI(TAG, "połączono (%d)", s_conn_cnt);
        if (s_conn_cnt < CONFIG_BT_NIMBLE_MAX_CONNECTIONS) {
            advertise();                /* a slot is free: the phone or a HID host can still connect */
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "rozłączono (0x%x)", ev->disconnect.reason);
        if (s_conn_cnt > 0) {
            s_conn_cnt--;
        }
        if (ev->disconnect.conn.conn_handle == s_conn_nus) {
            s_conn_nus = BLE_HS_CONN_HANDLE_NONE;
            if (s_tx_subscribed) {
                s_tx_subscribed = false;
                notify_subs(false);
            }
        }
        ble_hid_on_disconnect(ev->disconnect.conn.conn_handle);
        advertise();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (ev->subscribe.attr_handle == s_tx_handle) {
            if (ev->subscribe.cur_notify != s_tx_subscribed) {
                s_tx_subscribed = ev->subscribe.cur_notify;
                s_conn_nus = s_tx_subscribed ? ev->subscribe.conn_handle : BLE_HS_CONN_HANDLE_NONE;
                notify_subs(s_tx_subscribed);   /* the phone is ready only once it listens to TX */
            }
        } else {
            ble_hid_on_subscribe(ev->subscribe.conn_handle, ev->subscribe.attr_handle, ev->subscribe.cur_notify);
        }
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "szyfrowanie: %d", ev->enc_change.status);
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* the host lost our keys and pairs again: forget the old bond and accept */
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU %d", ev->mtu.value);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_conn_cnt < CONFIG_BT_NIMBLE_MAX_CONNECTIONS) {
            advertise();
        }
        return 0;
    }
    return 0;
}

/* Advertising: flags + NUS UUID (Gadgetbridge scans by UUID), or the HID UUID + keyboard appearance while
   the PILOT is open; the name goes to the scan response (31 B) */
static void advertise(void)
{
    if (s_airplane || s_conn_cnt >= CONFIG_BT_NIMBLE_MAX_CONNECTIONS || !ble_hs_synced()) {
        return;
    }
    static const ble_uuid16_t hid_uuid = BLE_UUID16_INIT(0x1812);
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    if (s_hid_adv) {
        fields.uuids16 = &hid_uuid;
        fields.num_uuids16 = 1;
        fields.uuids16_is_complete = 1;
        fields.appearance = 0x03C1;     /* keyboard */
        fields.appearance_is_present = 1;
        fields.name = (const uint8_t *)BLE_HID_NAME;     /* passive scanners (desktop BT panels) need it here */
        fields.name_len = strlen(BLE_HID_NAME);
        fields.name_is_complete = 1;
    } else {
        fields.uuids128 = &s_uuid_svc;
        fields.num_uuids128 = 1;
        fields.uuids128_is_complete = 1;
    }
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv_set_fields: %d", rc);
        return;
    }

    struct ble_hs_adv_fields rsp = {0};
    const char *name = ble_svc_gap_device_name();
    rsp.name = (const uint8_t *)name;
    rsp.name_len = strlen(name);
    rsp.name_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv_rsp_set_fields: %d", rc);
        return;
    }

    struct ble_gap_adv_params params = {0};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    /* phone reconnects by itself, no need to shout; a new HID host has to find us quickly */
    params.itvl_min = BLE_GAP_ADV_ITVL_MS(s_hid_adv ? 40 : 200);
    params.itvl_max = BLE_GAP_ADV_ITVL_MS(s_hid_adv ? 60 : 300);
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "adv_start: %d", rc);
    } else {
        ESP_LOGI(TAG, "reklama %s (%d)", s_hid_adv ? "HID" : "NUS", rc);
    }
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    uint8_t a[6] = {0};
    ble_hs_id_copy_addr(s_own_addr_type, a, NULL);
    ESP_LOGI(TAG, "adres %02X:%02X:%02X:%02X:%02X:%02X, reklama \"%s\"", a[5], a[4], a[3], a[2], a[1], a[0],
             ble_svc_gap_device_name());
    advertise();
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "reset hosta: %d", reason);
}

static void host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ble scan [S]: diagnostic scan from the console, prints the reports for S seconds (default 5) */
static volatile int s_cli_reports;

static void cli_adv(const ble_link_adv_t *a)
{
    if (s_cli_reports++ < 40) {
        printf("  %02X:%02X:%02X:%02X:%02X:%02X %4d dBm %s%s %s\n", a->addr[5], a->addr[4], a->addr[3], a->addr[2],
               a->addr[1], a->addr[0], a->rssi, a->scan_rsp ? "RSP " : "", a->company >= 0 ? "MFG" : "   ", a->name);
    }
}

static int cmd_ble(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "scan") == 0) {
        const int secs = argc >= 3 ? atoi(argv[2]) : 5;
        const bool noadv = argc >= 4 && strcmp(argv[3], "noadv") == 0;
        if (noadv) {
            printf("adv_stop: %d\n", ble_gap_adv_stop());
        }
        s_cli_reports = 0;
        const esp_err_t err = ble_link_scan_start(cli_adv);
        printf("skan: %s\n", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(secs * 1000));
        ble_link_scan_stop(cli_adv);
        printf("raportów: %d\n", s_cli_reports);
        if (noadv) {
            advertise();
        }
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "unpair") == 0) {
        ble_link_hid_unpair();
        printf("bondy skasowane\n");
        return 0;
    }
    printf("połączenia: %d, ", s_conn_cnt);
    printf("telefon: %s, subskrypcja TX: %s\n", ble_link_is_connected() ? "tak" : "nie", s_tx_subscribed ? "tak" : "nie");
    return 0;
}

esp_err_t ble_link_init(const char *name, ble_link_line_cb_t on_line)
{
    s_on_line = on_line;
    s_line = heap_caps_malloc(LINE_MAX, MALLOC_CAP_SPIRAM);
    if (!s_line) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(err));
        return err;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;   /* "just works" pairing for HID hosts */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(s_svcs);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_svcs);
    }
    if (rc == 0) {
        rc = ble_hid_register();
    }
    if (rc == 0) {
        strlcpy(s_name, name, sizeof(s_name));
        rc = ble_svc_gap_device_name_set(name);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT: %d", rc);
        return ESP_FAIL;
    }
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    static const esp_console_cmd_t cmd = {.command = "ble", .help = "BLE: ble [scan S [noadv] | unpair]", .func = cmd_ble};
    cli_register(&cmd);
    return ESP_OK;
}

void ble_link_subscribe(ble_link_conn_cb_t cb)
{
    if (s_sub_cnt < MAX_SUBS) {
        s_subs[s_sub_cnt++] = cb;
    }
}

static int disc_event(struct ble_gap_event *ev, void *arg)
{
    if (ev->type != BLE_GAP_EVENT_DISC) {
        return 0;
    }
    ble_link_adv_t a = {.rssi = ev->disc.rssi, .company = -1,
                        .scan_rsp = ev->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP,
                        .addr_random = ev->disc.addr.type != BLE_ADDR_PUBLIC};
    memcpy(a.addr, ev->disc.addr.val, 6);
    a.len = ev->disc.length_data < sizeof(a.data) ? ev->disc.length_data : sizeof(a.data);
    memcpy(a.data, ev->disc.data, a.len);
    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) == 0) {
        if (f.name && f.name_len) {
            const size_t n = f.name_len < sizeof(a.name) - 1 ? f.name_len : sizeof(a.name) - 1;
            memcpy(a.name, f.name, n);
            a.name[n] = '\0';
        }
        if (f.mfg_data && f.mfg_data_len >= 2) {
            a.company = f.mfg_data[0] | (f.mfg_data[1] << 8);
        }
    }
    ble_link_adv_cb_t cbs[MAX_SCAN_SUBS];
    portENTER_CRITICAL(&s_scan_lock);
    for (int i = 0; i < MAX_SCAN_SUBS; i++) {
        cbs[i] = s_scan_subs[i].cb;
    }
    portEXIT_CRITICAL(&s_scan_lock);
    for (int i = 0; i < MAX_SCAN_SUBS; i++) {
        if (cbs[i]) {
            cbs[i](&a);
        }
    }
    return 0;
}

/* (Re)start or stop discovery to match the subscribers */
static esp_err_t scan_apply(void)
{
    bool any = false, active = false;
    uint8_t duty = 10;
    portENTER_CRITICAL(&s_scan_lock);
    for (int i = 0; i < MAX_SCAN_SUBS; i++) {
        if (s_scan_subs[i].cb) {
            any = true;
            active |= s_scan_subs[i].active;
            duty = s_scan_subs[i].duty > duty ? s_scan_subs[i].duty : duty;
        }
    }
    portEXIT_CRITICAL(&s_scan_lock);
    ble_gap_disc_cancel();
    if (!any || s_airplane) {
        return ESP_OK;                  /* airplane mode keeps the subscribers for later */
    }
    const struct ble_gap_disc_params p = {
        .itvl = BLE_GAP_SCAN_ITVL_MS(100),
        .window = BLE_GAP_SCAN_WIN_MS(duty),        /* leaves air time for the phone connection */
        .passive = !active,                         /* active: scan responses carry most names */
        .filter_duplicates = 0,                     /* we want RSSI updates */
    };
    const int rc = ble_gap_disc(s_own_addr_type, BLE_HS_FOREVER, &p, disc_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "disc: %d", rc);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t ble_link_scan_subscribe(ble_link_adv_cb_t cb, bool active, uint8_t duty_pct)
{
    int free_slot = -1;
    portENTER_CRITICAL(&s_scan_lock);
    for (int i = 0; i < MAX_SCAN_SUBS; i++) {
        if (s_scan_subs[i].cb == cb || (free_slot < 0 && !s_scan_subs[i].cb)) {
            free_slot = i;
            if (s_scan_subs[i].cb == cb) {
                break;
            }
        }
    }
    if (free_slot >= 0) {
        s_scan_subs[free_slot].cb = cb;
        s_scan_subs[free_slot].active = active;
        s_scan_subs[free_slot].duty = duty_pct < 10 ? 10 : duty_pct > 90 ? 90 : duty_pct;
    }
    portEXIT_CRITICAL(&s_scan_lock);
    return free_slot < 0 ? ESP_ERR_NO_MEM : scan_apply();
}

void ble_link_scan_unsubscribe(ble_link_adv_cb_t cb)
{
    portENTER_CRITICAL(&s_scan_lock);
    for (int i = 0; i < MAX_SCAN_SUBS; i++) {
        if (s_scan_subs[i].cb == cb) {
            s_scan_subs[i].cb = NULL;
        }
    }
    portEXIT_CRITICAL(&s_scan_lock);
    scan_apply();
}

esp_err_t ble_link_scan_start(ble_link_adv_cb_t cb)
{
    return ble_link_scan_subscribe(cb, true, 40);
}

void ble_link_scan_stop(ble_link_adv_cb_t cb)
{
    ble_link_scan_unsubscribe(cb);
}

bool ble_link_ready(void)
{
    return ble_hs_synced();
}

bool ble_link_is_connected(void)
{
    return s_conn_nus != BLE_HS_CONN_HANDLE_NONE;
}

bool ble_link_is_phone(uint16_t conn)
{
    return conn == s_conn_nus;
}

int ble_link_conn_count(void)
{
    return s_conn_cnt;
}

void ble_link_hid_advertise(bool on)
{
    if (on == s_hid_adv) {
        return;
    }
    s_hid_adv = on;
    ble_svc_gap_device_name_set(on ? BLE_HID_NAME : s_name);
    if (ble_hs_synced()) {
        ble_gap_adv_stop();
        advertise();
    }
}

esp_err_t ble_link_send(const char *data, size_t len)
{
    const uint16_t conn = s_conn_nus;
    if (conn == BLE_HS_CONN_HANDLE_NONE || !s_tx_subscribed) {
        return ESP_ERR_INVALID_STATE;
    }
    const size_t chunk = ble_att_mtu(conn) - 3;
    while (len > 0) {
        const size_t n = len < chunk ? len : chunk;
        int rc = BLE_HS_ENOMEM;
        for (int retry = 0; retry < SEND_RETRIES; retry++) {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(data, n);
            if (om) {
                rc = ble_gatts_notify_custom(conn, s_tx_handle, om);    /* consumes om */
            }
            if (rc != BLE_HS_ENOMEM) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));      /* mbuf pool full: wait for the controller */
        }
        if (rc != 0) {
            ESP_LOGW(TAG, "notify: %d", rc);
            return ESP_FAIL;
        }
        data += n;
        len -= n;
    }
    return ESP_OK;
}

void ble_link_set_airplane(bool on)
{
    s_airplane = on;
    if (!ble_hs_synced()) {
        return;                         /* on_sync() checks the flag */
    }
    if (on) {
        ble_gap_adv_stop();
        for (uint16_t h = 0; h < 32; h++) {      /* phone and HID host */
            struct ble_gap_conn_desc d;
            if (ble_gap_conn_find(h, &d) == 0) {
                ble_gap_terminate(h, BLE_ERR_REM_USER_CONN_TERM);
            }
        }
    } else {
        advertise();
    }
    scan_apply();
}
