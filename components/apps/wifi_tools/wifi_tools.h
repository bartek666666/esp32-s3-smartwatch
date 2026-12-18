#pragma once

#include <stdint.h>

/* WiFi sniffer tools (promiscuous sessions, only while the view is open). */

/* "Geiger" for one access point: beacons of bssid on its channel -> RSSI gauge.
 * on_back is called when the view closes (e.g. reopen the scanner). */
void ap_finder_open(const uint8_t bssid[6], const char *ssid, uint8_t channel, void (*on_back)(void));

/* KANAŁY: frames/s and access points on channels 1-13 (hopping), least busy of 1/6/11. */
void channels_open(void);

/* PROBE: probe requests with an SSID - which networks nearby devices are looking for. */
void probe_open(void);

/* ATAKI: deauth / disassoc floods and beacon spam; alarm as a notification. */
void attacks_open(void);
