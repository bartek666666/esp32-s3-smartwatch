#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Internal glue between ble_link.c (GAP events, advertising) and ble_hid.c (HID services). */
#define BLE_HID_NAME    "Zegarek 2012"

int ble_hid_register(void);             /* adds the HID, battery and device info services */
void ble_hid_on_subscribe(uint16_t conn, uint16_t attr, bool notify);
void ble_hid_on_disconnect(uint16_t conn);

bool ble_link_is_phone(uint16_t conn);
int ble_link_conn_count(void);
