#pragma once

#include <stdint.h>

/* WiFi sniffer tools (promiscuous sessions, only while the view is open). */

/* "Geiger" for one access point: beacons of bssid on its channel -> RSSI gauge.
 * on_back is called when the view closes (e.g. reopen the scanner). */
void ap_finder_open(const uint8_t bssid[6], const char *ssid, uint8_t channel, void (*on_back)(void));
