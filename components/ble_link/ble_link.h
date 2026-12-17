#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/*
 * BLE peripheral with the Nordic UART Service (user decision 2026-12-17: Gadgetbridge, the watch
 * poses as a Bangle.js). The phone writes RX (...0002), the watch notifies TX (...0003).
 * Incoming bytes are split into lines on '\n'. One connection; advertising restarts on disconnect.
 */

/* Called in the NimBLE host task with one line (without '\n', NUL-terminated); copy it, don't block. */
typedef void (*ble_link_line_cb_t)(const char *line, size_t len);

/* Called in the NimBLE host task when the phone subscribes to TX (ready) / disconnects. */
typedef void (*ble_link_conn_cb_t)(bool connected);

/* Call after settings_init() (NVS). name = advertised name. */
esp_err_t ble_link_init(const char *name, ble_link_line_cb_t on_line);
void ble_link_subscribe(ble_link_conn_cb_t cb);

bool ble_link_is_connected(void);

/* Sends raw bytes as TX notifications in MTU-sized chunks. Any task except the NimBLE host. */
esp_err_t ble_link_send(const char *data, size_t len);
