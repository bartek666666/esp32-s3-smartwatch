#pragma once

#include <stdbool.h>

#include <stddef.h>
#include <stdint.h>

/* Advertising payload decoder (plain C, no IDF) for the scanner detail and the tracker detector. */

typedef enum {
    BLE_TRACKER_NONE,
    BLE_TRACKER_FINDMY,             /* Apple Find My (AirTag & co.), offline-finding payload */
    BLE_TRACKER_FINDMY_SEPARATED,   /* full 22-byte key payload = separated from its owner */
    BLE_TRACKER_SMARTTAG,
    BLE_TRACKER_TILE,
    BLE_TRACKER_CHIPOLO,
} ble_tracker_t;

/* Human readable lines ("IBEACON: ...\n"), appended to out (NUL-terminated, truncated at size). */
/* English texts instead of Polish (set from the UI language; plain C, no UI dependency). */
extern bool ble_decode_en;

void ble_decode(const uint8_t *data, size_t len, char *out, size_t size);

ble_tracker_t ble_tracker_kind(const uint8_t *data, size_t len);
const char *ble_tracker_name(ble_tracker_t t);

/* Short company name for a Bluetooth SIG company ID ("" if unknown). */
const char *ble_company_name(int32_t id);
