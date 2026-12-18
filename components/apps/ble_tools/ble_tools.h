#pragma once

#include <stdint.h>

/* BLE tools: signal finder and tracker detector. */

/* "Geiger" for one device: its advertising RSSI -> gauge. on_back when the view closes. */
void ble_finder_open(const uint8_t addr[6], const char *name, void (*on_back)(void));

/* TRACKERY: Find My / SmartTag / Tile / Chipolo nearby; optional background mode (NVS "tools"):
 * the same tracker around for > 15 min raises a notification. */
void trackers_init(void);               /* after gadgetbridge_init (BLE) */
void trackers_open(void);
