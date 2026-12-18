#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/*
 * BLE peripheral with the Nordic UART Service (user decision 2026-12-17: Gadgetbridge, the watch
 * poses as a Bangle.js). The phone writes RX (...0002), the watch notifies TX (...0003).
 * Incoming bytes are split into lines on '\n'. Two connections: the phone and a HID host (PILOT);
 * advertising goes on while a slot is free. Bonds ("just works") persist in NVS.
 */

/* Called in the NimBLE host task with one line (without '\n', NUL-terminated); copy it, don't block. */
typedef void (*ble_link_line_cb_t)(const char *line, size_t len);

/* Called in the NimBLE host task when the phone subscribes to TX (ready) / disconnects. */
typedef void (*ble_link_conn_cb_t)(bool connected);

/* Call after settings_init() (NVS). name = advertised name. */
esp_err_t ble_link_init(const char *name, ble_link_line_cb_t on_line);
void ble_link_subscribe(ble_link_conn_cb_t cb);

bool ble_link_is_connected(void);

/* Host synced with the controller (scan/advertising possible). */
bool ble_link_ready(void);

/* One advertising report (scan responses arrive as separate reports for the same address). */
typedef struct {
    uint8_t addr[6];                    /* addr[5] = most significant byte, as printed */
    bool addr_random;                   /* random (often rotating) address */
    int8_t rssi;
    bool scan_rsp;
    char name[32];                      /* "" = not in this report */
    int32_t company;                    /* manufacturer data company ID, -1 = none */
    uint8_t len;
    uint8_t data[31];                   /* raw AD structures of this report */
} ble_link_adv_t;

/* Called in the NimBLE host task; copy and return quickly. */
typedef void (*ble_link_adv_cb_t)(const ble_link_adv_t *adv);

/*
 * Scan subscribers (several tools at once, e.g. the tracker detector in the background + the
 * scanner): the radio scans while at least one subscriber exists, actively if any wants it and
 * with the highest duty cycle requested (window/interval in percent, 10..90).
 */
esp_err_t ble_link_scan_subscribe(ble_link_adv_cb_t cb, bool active, uint8_t duty_pct);
void ble_link_scan_unsubscribe(ble_link_adv_cb_t cb);

/* Shorthands for one-off tools: active scan at 40 % duty. */
esp_err_t ble_link_scan_start(ble_link_adv_cb_t cb);
void ble_link_scan_stop(ble_link_adv_cb_t cb);

/* Airplane mode: stop advertising, drop every connection, pause scanning (subscribers stay); off = back. */
void ble_link_set_airplane(bool on);

/* Sends raw bytes as TX notifications in MTU-sized chunks. Any task except the NimBLE host. */
esp_err_t ble_link_send(const char *data, size_t len);

/*
 * BLE HID (PILOT, user decision 2026-12-17): keyboard + consumer control over HID-over-GATT.
 * While on, the watch advertises as a keyboard named "Zegarek 2012"; a bonded host reconnects by itself.
 */
typedef enum { BLE_HID_NONE, BLE_HID_CONNECTED, BLE_HID_READY } ble_hid_state_t;

void ble_link_hid_advertise(bool on);
ble_hid_state_t ble_link_hid_state(void);
esp_err_t ble_link_hid_key(uint8_t modifiers, uint8_t key);    /* press + release, HID usage page 0x07 */
esp_err_t ble_link_hid_consumer(uint16_t usage);                /* press + release, usage page 0x0C */
void ble_link_hid_set_battery(uint8_t pct);
void ble_link_hid_unpair(void);                                 /* forget all bonds, drop the HID host */
