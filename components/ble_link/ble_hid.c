#include <string.h>
#include "ble_link.h"
#include "ble_hid_priv.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"

#define RPT_ID_KEYBOARD 1
#define RPT_ID_CONSUMER 2
#define RPT_INPUT       1
#define RPT_OUTPUT      2
#define SEND_RETRIES    20

static const char *TAG = "ble_hid";

/* Keyboard (ID 1: modifiers, reserved, 6 keys; LED output) + consumer control (ID 2: one 16-bit usage) */
static const uint8_t REPORT_MAP[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, RPT_ID_KEYBOARD,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
    0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, RPT_ID_CONSUMER,
    0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00,
    0xC0,
};
static const uint8_t HID_INFO[] = {0x11, 0x01, 0x00, 0x02};    /* HID 1.11, no country, normally connectable */
static const uint8_t PNP_ID[] = {0x02, 0x3A, 0x30, 0x12, 0x20, 0x00, 0x01};  /* USB VID 0x303A, PID 0x2012, v1.0 */
static const char MANUFACTURER[] = "2.012";
static const uint8_t REF_KB_IN[] = {RPT_ID_KEYBOARD, RPT_INPUT};
static const uint8_t REF_KB_OUT[] = {RPT_ID_KEYBOARD, RPT_OUTPUT};
static const uint8_t REF_CC_IN[] = {RPT_ID_CONSUMER, RPT_INPUT};

typedef struct {
    const void *data;
    uint16_t len;
} blob_t;

static const blob_t B_MAP = {REPORT_MAP, sizeof(REPORT_MAP)};
static const blob_t B_INFO = {HID_INFO, sizeof(HID_INFO)};
static const blob_t B_PNP = {PNP_ID, sizeof(PNP_ID)};
static const blob_t B_MFR = {MANUFACTURER, sizeof(MANUFACTURER) - 1};
static const blob_t B_REF_KB_IN = {REF_KB_IN, 2};
static const blob_t B_REF_KB_OUT = {REF_KB_OUT, 2};
static const blob_t B_REF_CC_IN = {REF_CC_IN, 2};

static uint8_t s_kb_report[8];
static uint8_t s_cc_report[2];
static uint8_t s_leds;
static uint8_t s_protocol = 1;          /* report protocol */
static uint8_t s_battery = 100;
static uint16_t s_kb_handle, s_cc_handle, s_bat_handle;
static volatile uint16_t s_conn_hid = BLE_HS_CONN_HANDLE_NONE;

/* Constant values: arg points to a blob_t */
static int blob_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    const blob_t *b = arg;
    return os_mbuf_append(ctxt->om, b->data, b->len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

/* Variables: arg points to a byte buffer, its size is taken from the attribute */
static int var_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint8_t *buf = arg;
    const uint16_t size = buf == s_kb_report ? sizeof(s_kb_report) : buf == s_cc_report ? sizeof(s_cc_report) : 1;
    switch (ctxt->op) {
    case BLE_GATT_ACCESS_OP_READ_CHR:
        return os_mbuf_append(ctxt->om, buf, size) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    case BLE_GATT_ACCESS_OP_WRITE_CHR: {
        uint16_t len = 0;
        ble_hs_mbuf_to_flat(ctxt->om, buf, size, &len);
        return 0;
    }
    default:
        return BLE_ATT_ERR_UNLIKELY;
    }
}

static int ctrl_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    return 0;                           /* suspend / exit suspend: nothing to do */
}

#define RPT_FLAGS_IN    (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_NOTIFY)
#define RPT_FLAGS_OUT   (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_WRITE | \
                         BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC)

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0x1812),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {.uuid = BLE_UUID16_DECLARE(0x2A4A), .access_cb = blob_access, .arg = (void *)&B_INFO,
             .flags = BLE_GATT_CHR_F_READ},
            {.uuid = BLE_UUID16_DECLARE(0x2A4B), .access_cb = blob_access, .arg = (void *)&B_MAP,
             .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC},
            {.uuid = BLE_UUID16_DECLARE(0x2A4C), .access_cb = ctrl_access,
             .flags = BLE_GATT_CHR_F_WRITE_NO_RSP},
            {.uuid = BLE_UUID16_DECLARE(0x2A4E), .access_cb = var_access, .arg = &s_protocol,
             .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP},
            {
                .uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = var_access, .arg = s_kb_report,
                .val_handle = &s_kb_handle, .flags = RPT_FLAGS_IN,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    {.uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ, .access_cb = blob_access,
                     .arg = (void *)&B_REF_KB_IN},
                    {0},
                },
            },
            {
                .uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = var_access, .arg = &s_leds,
                .flags = RPT_FLAGS_OUT,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    {.uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ, .access_cb = blob_access,
                     .arg = (void *)&B_REF_KB_OUT},
                    {0},
                },
            },
            {
                .uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = var_access, .arg = s_cc_report,
                .val_handle = &s_cc_handle, .flags = RPT_FLAGS_IN,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    {.uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ, .access_cb = blob_access,
                     .arg = (void *)&B_REF_CC_IN},
                    {0},
                },
            },
            {0},
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0x180F),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {.uuid = BLE_UUID16_DECLARE(0x2A19), .access_cb = var_access, .arg = &s_battery,
             .val_handle = &s_bat_handle, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY},
            {0},
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0x180A),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {.uuid = BLE_UUID16_DECLARE(0x2A50), .access_cb = blob_access, .arg = (void *)&B_PNP,
             .flags = BLE_GATT_CHR_F_READ},
            {.uuid = BLE_UUID16_DECLARE(0x2A29), .access_cb = blob_access, .arg = (void *)&B_MFR,
             .flags = BLE_GATT_CHR_F_READ},
            {0},
        },
    },
    {0},
};

int ble_hid_register(void)
{
    int rc = ble_gatts_count_cfg(s_svcs);
    return rc == 0 ? ble_gatts_add_svcs(s_svcs) : rc;
}

void ble_hid_on_subscribe(uint16_t conn, uint16_t attr, bool notify)
{
    if ((attr == s_kb_handle || attr == s_cc_handle) && notify && !ble_link_is_phone(conn)) {
        if (s_conn_hid != conn) {
            ESP_LOGI(TAG, "host HID gotowy");
        }
        s_conn_hid = conn;
    }
}

void ble_hid_on_disconnect(uint16_t conn)
{
    if (conn == s_conn_hid) {
        s_conn_hid = BLE_HS_CONN_HANDLE_NONE;
        ESP_LOGI(TAG, "host HID rozłączony");
    }
}

static bool encrypted(uint16_t conn)
{
    struct ble_gap_conn_desc d;
    return conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(conn, &d) == 0 && d.sec_state.encrypted;
}

ble_hid_state_t ble_link_hid_state(void)
{
    if (encrypted(s_conn_hid)) {
        return BLE_HID_READY;
    }
    /* any connection besides the phone: a host that is pairing / discovering */
    const int others = ble_link_conn_count() - (ble_link_is_connected() ? 1 : 0);
    return others > 0 ? BLE_HID_CONNECTED : BLE_HID_NONE;
}

static esp_err_t notify(uint16_t handle, const void *data, size_t len)
{
    const uint16_t conn = s_conn_hid;
    if (!encrypted(conn)) {
        return ESP_ERR_INVALID_STATE;
    }
    int rc = BLE_HS_ENOMEM;
    for (int retry = 0; retry < SEND_RETRIES && rc == BLE_HS_ENOMEM; retry++) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
        rc = om ? ble_gatts_notify_custom(conn, handle, om) : BLE_HS_ENOMEM;     /* consumes om */
        if (rc == BLE_HS_ENOMEM) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "notify: %d", rc);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t ble_link_hid_key(uint8_t modifiers, uint8_t key)
{
    memset(s_kb_report, 0, sizeof(s_kb_report));
    s_kb_report[0] = modifiers;
    s_kb_report[2] = key;
    esp_err_t err = notify(s_kb_handle, s_kb_report, sizeof(s_kb_report));
    memset(s_kb_report, 0, sizeof(s_kb_report));
    if (err == ESP_OK) {
        err = notify(s_kb_handle, s_kb_report, sizeof(s_kb_report));
    }
    return err;
}

esp_err_t ble_link_hid_consumer(uint16_t usage)
{
    s_cc_report[0] = usage & 0xFF;
    s_cc_report[1] = usage >> 8;
    esp_err_t err = notify(s_cc_handle, s_cc_report, sizeof(s_cc_report));
    s_cc_report[0] = s_cc_report[1] = 0;
    if (err == ESP_OK) {
        err = notify(s_cc_handle, s_cc_report, sizeof(s_cc_report));
    }
    return err;
}

void ble_link_hid_set_battery(uint8_t pct)
{
    if (pct != s_battery) {
        s_battery = pct;
        notify(s_bat_handle, &s_battery, 1);
    }
}

void ble_link_hid_unpair(void)
{
    const uint16_t conn = s_conn_hid;
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    ble_store_clear();
    ESP_LOGI(TAG, "bondy skasowane");
}
