# ESP32-S3 Smartwatch

A DIY smartwatch firmware for the **Waveshare ESP32-S3-Touch-AMOLED-1.43** (466×466 round AMOLED), built on
**ESP-IDF** and **LVGL 9**. It pairs with Android through **Gadgetbridge** (the watch poses as a Bangle.js) and
carries a set of Flipper-style radio tools, with a HUD-style look throughout.

The UI is bilingual: Polish or English, selectable in the settings (screenshots show English).

<p align="center">
  <img src="docs/screenshots/face_sun24.png" width="240" alt="24 h sun dial">
  <img src="docs/screenshots/face_digital.png" width="240" alt="digital face">
  <img src="docs/screenshots/menu.png" width="240" alt="round menu">
</p>

## Features

**Watch**
- Two faces:
  - a 24 h dial with the day, twilight and night ring for your location;
  - a digital face showing steps, the next alarm and battery.
- Notifications from the phone. A banner wakes the screen, and a card can be swiped away.
- Calls and a music remote (title, play/pause, skip, volume).
- Stopwatch with laps and a timer set by dragging a ring.
- Up to 10 alarms with weekdays and snooze. The watch has no buzzer, so an alarm blinks the screen and makes the phone ring through Gadgetbridge.
- Step counter (accelerometer, 7-day history, reported to Gadgetbridge).
- Raise-to-wake.
- Always-on display that shows a single 24 h hand, to avoid burn-in.
- BOOT long/double-press shortcuts that you choose in the settings.
- Polish / English UI, switched live in the settings.
- Airplane mode: one tap in the round menu turns off all radio (BLE and WiFi), and it stays off across reboots.

**Tools** (passive and defensive only)
- **WiFi:**
  - scanner with details and join (ring keyboard);
  - channel activity monitor;
  - probe-request sniffer;
  - deauth / beacon-spam detector;
  - AP finder (signal "geiger").
- **BLE:**
  - scanner that decodes iBeacon, Eddystone, Apple Continuity, Fast Pair and Swift Pair;
  - device finder;
  - tracker detector (AirTag / SmartTag / Tile / Chipolo) with background alerts.
- **LAN:** ARP host scan with names (PTR / mDNS) and vendors (OUI from the SD card), plus a TCP port scanner (named ports or a full 1–65535 scan).
- **BLE HID remote:** media keys and presentation keys. It stays paired with the PC while Gadgetbridge stays connected.
- **SD card:**
  - file browser;
  - CSV export from the scanners;
  - USB mass-storage mode (the card becomes a USB drive on the PC).
- **USB host mode for flash drives:** implemented. It needs 5 V injected on VBUS, because the board cannot power the bus.

<p align="center">
  <img src="docs/screenshots/music.png" width="200" alt="music remote">
  <img src="docs/screenshots/pilot.png" width="200" alt="BLE HID remote">
  <img src="docs/screenshots/timer.png" width="200" alt="timer">
  <img src="docs/screenshots/alarms.png" width="200" alt="alarms">
</p>
<p align="center">
  <img src="docs/screenshots/stopwatch.png" width="200" alt="stopwatch">
  <img src="docs/screenshots/steps.png" width="200" alt="steps">
  <img src="docs/screenshots/settings.png" width="200" alt="settings">
  <img src="docs/screenshots/info.png" width="200" alt="system info">
</p>

## Not included, by design

The tools are passive or defensive, or they act only on your own devices. Features that common
Flipper-style firmwares (Bruce, Marauder, Flipper Zero apps) aim at other people's networks and devices
are left out on purpose, and they will not be added, not even "for testing":

- **WiFi:**
  - deauthentication attacks;
  - beacon spam and probe floods;
  - evil portal / captive-portal phishing;
  - Karma / rogue AP;
  - handshake / PMKID capture for password cracking;
  - WPS attacks.
- **BLE:**
  - pairing-popup spam (Apple / Android / Windows);
  - impersonating trackers or other devices.
- **USB:** BadUSB payloads for other people's computers.
- **Radio add-ons** (if modules were fitted):
  - sub-GHz replay / rolljam;
  - cloning or emulating other people's NFC / RFID / iButton credentials;
  - TV-B-Gone.

Own-device counterparts are in scope instead:
- the deauth / beacon-spam **detector**, which is included;
- keyboard macros for your own computers;
- an IR remote that learns your own codes;
- reading and writing your own NFC tags;
- receiving 433 MHz sensors.

## Hardware

- Waveshare ESP32-S3-Touch-AMOLED-1.43:
  - ESP32-S3R8, 16 MB flash, 8 MB PSRAM;
  - CO5300/SH8601 QSPI AMOLED and FT3168 touch;
  - QMI8658 IMU, PCF85063 RTC, microSD;
  - ETA6098 Li-ion charger.
- Optional single-cell LiPo on J7. Pin 1 is VBAT, pin 2 is GND (MX1.25 / PicoBlade 1.25 mm connector).

## Building

The firmware is tested with an ESP-IDF v6.1-dev snapshot from November 2025.

```sh
. $IDF_PATH/export.sh
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Component versions are pinned in `main/idf_component.yml` and `dependencies.lock`. The USB host packages are
pinned to `espressif/usb ~1.1` and `usb_host_msc ~1.2`, because newer releases need a newer IDF.

Optional SD card content (FAT32):
- `oui.txt`: MAC vendor database for the scanners, generated by `tools/gen_oui.py` from the IEEE registry.

## Phone setup

1. Install **Gadgetbridge** (F-Droid).
2. Add the device **"Bangle.js 2012"** without pairing.

Gadgetbridge then provides:
- notifications, calls and music;
- time sync;
- battery and step reports;
- making the phone ring for alarms.

## Console

The USB console (`watch>` on `/dev/ttyACM0`) has commands for most subsystems: `help`, `heap`, `time`,
`wifi`, `ble`, `gb`, `steps`, `cfg` and others. Two of them help with documentation and testing:
- `open <view>` opens a view;
- `shot <name>` dumps the screen. `tools/shot.py` turns the console log into round PNGs, which is how the images
  above were made.

## Layout

```
main/              app_main, menus, BOOT actions, console commands
components/board/  pins, display, touch, battery, button
components/app_core/  launcher (carousel + notification panel), round menu, tool views, ring keyboard, alerts
components/ble_link/  NimBLE: Nordic UART for Gadgetbridge, BLE HID, scanning
components/gadgetbridge/  Bangle.js protocol (parser tested on the host: tools/test_gb_parse.c)
components/wifi_link/  WiFi on demand: NTP, scans, promiscuous and STA sessions
components/apps/   one component per app / tool
tools/             font, OUI, screenshot and test helpers
```

## Credits

- [LVGL](https://lvgl.io), [ESP-IDF](https://github.com/espressif/esp-idf), NimBLE, TinyUSB.
- [Gadgetbridge](https://gadgetbridge.org) and the Bangle.js protocol.
- Rajdhani font by the Indian Type Foundry (SIL OFL 1.1).

## License

MIT. See [LICENSE](LICENSE). The font data is under the SIL OFL 1.1.
