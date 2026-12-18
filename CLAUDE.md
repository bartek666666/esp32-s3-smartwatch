# Projekt: 2.012 — ESP32-S3 Smartwatch v0.3 (LVGL 9)

Notatki projektu (prywatny vault Obsidian): `claude-memory/projects/2.012.md`, decyzje `claude-memory/decisions/2.012 - decyzje.md`.
Poprzednia działająca wersja (LVGL 8): `../smartwatch_v0.2/` — nie ruszać, to baza do przenoszenia UI i logiki.

## Stack / środowisko
- ESP-IDF v6.1-dev (`../esp-idf`), C, LVGL 9.6.1 + esp_lvgl_port 2.9.3 (wersje przypięte w `dependencies.lock`)
- Płytka: Waveshare ESP32-S3-Touch-AMOLED-1.43, flash **16 MB** (sprawdzone `esptool flash-id` 2026-12-16), PSRAM 8 MB octal
- Build: `bash -c '. ../esp-idf/export.sh >/dev/null 2>&1 && idf.py build'`
- Flash: `bash -c '. ../esp-idf/export.sh >/dev/null 2>&1 && idf.py -p /dev/ttyACM0 flash monitor'`
- Konwersja obrazków: `managed_components/lvgl__lvgl/scripts/LVGLImage.py --ofmt C --cf RGB565A8` (wymaga `pypng`; nie instalować do env IDF — użyć osobnego venv)

## Struktura katalogów
```
main/main.c                 ← app_main: settings_init → notif/music init → board_i2c_init → time_service_init → qmi8658_init_async → board_battery_init → sd_store_init → board_display_init → screen_power → paleta → aplikacje → launcher_start → board_button_init → gadgetbridge_init (BLE) → alert hooks → alarms_init → steps_init (+ hook podniesienia) → usb_modes_init → trackers_init → wifi_link_init → cli_start; tabele menu (APLIKACJE ▸ WIFI/BLE/SIEĆ/NARZĘDZIA ▸ USB) i BOOT_ACTIONS (gesty BOOT); on_settings() = jedyne miejsce zamiany ustawień na stan sprzętu/UI; pozycje okrągłego menu + latarka; komendy bench/cfg/bat
components/board/           ← sprzęt: board_pins.h (WSZYSTKIE piny), board_i2c (jedna magistrala i2c_master), board_display (QSPI+LVGL+dotyk), board_touch (FT3168), board_battery (ADC), board_button, lcd_id
components/app_core/        ← app_t (on_create/on_show/on_hide/on_destroy) + launcher = karuzela lv_tileview + panel powiadomień (gest w dół, lv_layer_top) + quick_menu (okrągłe menu po stuknięciu w tarczę) + tool_view (pełnoekranowe narzędzia, ≤2 akcje, toast, trzyma ekran włączony) + ring_kb (klawiatura-pierścień) + gauge (geiger RSSI) + alert (pełnoekranowy alarm, hook dźwięku = telefon) + ring_picker (pierścień-pokrętło lv_arc)
components/settings_store/  ← ustawienia w RAM + zapis NVS przez worker (stos INTERNAL, 2 s po zmianie), settings_subscribe; nowe pola TYLKO na końcu struktury + SETTINGS_VERSION++ (starszy krótszy blob = migracja)
components/notifications/   ← magazyn 10 powiadomień (kolejność dodania), thread-safe; notif_add_ext(ext_id) = powiadomienie z telefonu (ten sam id GB zastępuje wpis); komenda notif
components/music_remote/    ← stan odtwarzacza telefonu + komendy do backendu (Gadgetbridge); ostatni utwór w RTC_NOINIT (przeżywa reset); komenda music
components/ble_link/        ← NimBLE: peripheral z Nordic UART (reklama "Bangle.js 2012"), 2 połączenia (telefon = subskrybent TX + host HID), bondy w NVS; skan z wieloma subskrybentami (aktywny/pasywny, duty); ble_hid.c = HID-over-GATT (klawiatura + consumer) dla PILOTA
components/gadgetbridge/    ← protokół Bangle.js: task gb + kolejka; gb_parse.c = czyste C (test: tools/test_gb_parse.c na hoście); komenda gb [linia]
components/wifi_link/       ← WiFi NA ŻĄDANIE (init/deinit na każde zadanie, mutex): NTP (po starcie + co 24 h, najsilniejsza znana sieć), skan, join, sesja promiscuous (sniffery), sesja STA (LAN, wybrana sieć); do 32 znanych sieci w NVS "wifi"; komenda wifi
components/sd_store/        ← karta SD (SDMMC 1-bit, FAT /sd, nigdy auto-format), CSV do /sd/logi, oddanie karty dla DYSKU USB
components/oui/             ← producent po MAC z /sd/oui.txt (wyszukiwanie binarne, tools/gen_oui.py)
components/alarms/          ← budziki (lista ≤10 w NVS, task co minutę, drzemka)
components/steps/           ← krokomierz programowy z akcelerometru 25 Hz (sprzętowy QMI8658 nie liczy), historia 7 dni, hook próbek dla podniesienia nadgarstka
components/screen_power/    ← JEDYNE miejsce ustawiania jasności; wygaszanie po bezczynności, budzenie (dotyk połykany na lv_layer_sys), hold (licznik), AOD (jedna wskazówka 24 h, jasność 30), podniesienie nadgarstka
components/ui_theme/        ← paleta HUD (vault 2.062), fonty Rajdhani (tools/gen_fonts.sh), tło na canvasie, helpery (ui_polar, ramka, etykieta)
components/sun_calc/        ← wschód/zachód + zmierzchy, czyste C, test: tools/test/test_sun_calc.c (gcc na hoście)
components/drivers/         ← sterowniki układów (EXTRA_COMPONENT_DIRS): pcf85063 (RTC, UTC), qmi8658 (IMU, port QST z v0.2)
components/time_service/    ← model czasu: RTC → settimeofday → localtime_r (TZ Europe/Warsaw), resync co 10 min
components/cli/             ← konsola `watch>` na USB Serial/JTAG (/dev/ttyACM0), cli_register() dla nowych komend
components/apps/<nazwa>/    ← każda aplikacja/narzędzie osobnym komponentem (EXTRA_COMPONENT_DIRS)
  face_sun24/               ← tarcza A: 24h, pierścień faz słońca rysowany na tle, wskazówki z v0.2
  face_digital/             ← tarcza B: karta TIME z telefonu (pas ostrzegawczy, skala sekund z 60 lv_line)
  notif_ui/                 ← lista w panelu powiadomień, baner (lv_layer_top), licznik ✉ dla tarcz
  music/                    ← pilot muzyki (panel AUDIO z telefonu)
  wifi_scan/                ← skaner WiFi: szczegóły (POŁĄCZ, SZUKAJ), przytrzymanie = nowe hasło, ZAPIS
  ble_scan/                 ← skaner BLE: szczegóły zdekodowanej reklamy, SZUKAJ, ZAPIS
  wifi_tools/               ← KANAŁY, PROBE, ATAKI, szukacz AP (sesja promiscuous)
  ble_tools/                ← ble_decode (iBeacon/Eddystone/Apple/Fast Pair; test na PC), szukacz BLE, TRACKERY (praca w tle)
  lan_tools/                ← LAN SKAN (wybór sieci, ARP, PTR/mDNS) + porty (48 nazwanych / PEŁNY)
  hid_remote/               ← PILOT BLE HID (MEDIA / SLAJDY)
  chrono/                   ← STOPER, MINUTNIK, BUDZIK (lista + edycja)
  steps_app/                ← KROKI (dziś, cel, 7 dni)
  files/                    ← PLIKI (/sd albo /usb przez files_open_at)
  usb_modes/                ← DYSK (karta SD jako pendrive, esp_tinyusb 1.x) i PENDRIVE (host MSC, log na /sd/logi/usb.log, CLI usblog); wyjście = restart
  info/                     ← stan systemu (bateria, RTC, IMU, pamięć, błędy dotyku)
  settings/                 ← lista ustawień (przełączniki, suwak, steppery czasu/daty/lokalizacji)
  test_screen/              ← ekran testowy, niezarejestrowany (diagnostyka)
```

## Mapa kodu — kluczowe symbole
- `board_display_init()` → board_display.c — LCD (SH8601/CO5300 wykrywane `lcd_id_read()`), esp_lvgl_port (rotate 270°, swap bytes, rounder), potem `board_touch_init()`
- `board_display_set_brightness()` → board_display.c — komenda 0x51
- `board_i2c_bus()` → board_i2c.c — wspólny uchwyt dla dotyku, RTC, IMU
- `board_touch_init()` → board_touch.c — własny sterownik FT3168 (czeka na gotowość po resecie panelu, ponawia po NACK, trzyma ostatni stan)
- `time_service_set_utc()/time_service_is_valid()` → time_service.c — jedyne miejsce zmiany czasu; reszta tylko `time()` + `localtime_r()`
- `pcf85063_get_time()` → pcf85063.c — zwraca błąd przy fladze OS / wartościach poza zakresem (nigdy zer jako czasu)
- `cli_register()` → cli.c — komendy: time, time set, imu, heap
- `launcher_register()/launcher_start()/launcher_home()` → launcher.c — kolejność rejestracji = kolejność kafli, kafel 0 = tarcza; `on_show/on_hide` przy zmianie kafla (timery tylko na widocznej stronie)
- `ui_theme_bg_create()/ui_theme_bg_redraw()` → ui_theme.c — statyczne tło + callback rysujący treść tarczy
- `board_button_init()` → board_button.c — BOOT (GPIO0), callback z taska przycisku (main: latarka → menu → panel → home)
- `settings_get()/settings_update(fn, ctx)` → settings_store.c — zmiana w RAM + subskrybenci synchronicznie; wołać w kontekście LVGL / pod lockiem
- `launcher_set_home()/launcher_rebuild_all()` → launcher.c — zmiana tarczy / przebudowa wszystkich kafli po zmianie palety (async)
- `quick_menu_set_items()/quick_menu_tap_cb()` → quick_menu.c — tabele 6 pozycji z main.c (`.submenu` = folder, `.label = NULL` = pusty slot); tarcze podpinają `quick_menu_tap_cb` pod SHORT_CLICKED tła
- `launcher_show(app)` → launcher.c — przewinięcie do kafla aplikacji (nie używać indeksów); `launcher_set_panel_builder()` — treść panelu odtwarzana przy rebuild
- `notif_subscribe()/music_remote_subscribe()` — callback w tasku zmieniającym stan (BLE/CLI) → UI przerzuca przez `lvgl_port_lock` + `lv_async_call`
- `screen_power_wake()` → screen_power.c — zwraca true, jeśli ekran był zgaszony (wtedy nie wykonywać akcji zdarzenia)
- `ble_link_send()/ble_link_subscribe()` → ble_link.c — „połączony” dopiero po subskrypcji TX przez telefon; nie wołać send z taska hosta NimBLE
- `wifi_link_join()/wifi_link_scan()/wifi_link_ntp_sync()` → wifi_link.c — blokujące, wołać z osobnego taska (nie LVGL)
- `tool_view_open()/tool_view_toast()` → tool_view.c; `ring_kb_open()` → ring_kb.c; BOOT zamyka kolejno: alarm → menu → klawiatura → narzędzie → panel → tarcza
- `board_button` → SHORT/LONG/DOUBLE; LONG/DOUBLE uruchamiają akcje z `BOOT_ACTIONS` (main.c) wg `settings_t.boot_long/boot_double`; nazwy do `settings_app_set_boot_actions()` PRZED `launcher_register(&settings_app)`
- `alert_show()` → alert.c — alarm pełnoekranowy; dźwięk = `gadgetbridge_find_phone()` (zegarek nie ma brzęczyka/wibracji)
- `wifi_link_sta_start(ssid, cb)` / `wifi_link_promisc_start()` — sesje WiFi w osobnych taskach trzymających mutex

## Zasady
- Każde wywołanie lv_* spoza taska LVGL pod `lvgl_port_lock()/lvgl_port_unlock()`; callbacki aplikacji (`on_enter`/`on_exit`, eventy, `lv_timer`) już są w kontekście LVGL
- Task LVGL ma stos 64 KB w PSRAM → nigdy nie robić w nim operacji na flashu (NVS, init WiFi/BT) — przekazać do osobnego taska ze stosem w INTERNAL
- LVGL 9.6: zamiast `lv_obj_add_flag/remove_flag` używać `lv_obj_set_hidden()/lv_obj_set_clickable()/...` (stare są deprecated)
- Wyświetlacz: bufory 466×46 ×3 (double + obrót) w RAM wewn. DMA — flush ~10 ms; nie wracać do buforów w PSRAM (52 ms). `DRAW_UNIT_CNT=2` nic nie daje
- Panel na `lv_layer_top` musi mieć `lv_obj_set_gesture_bubble(false)`
- Stuknięcie w tarczę: sprawdzić `lv_indev_get_gesture_dir() == LV_DIR_NONE` — swipe pionowy nie jest scrollem karuzeli i LVGL zgłasza go jako kliknięcie
- Fonty HUD mają fallback Montserrat (symbole LVGL); nowe rozmiary generować przez `tools/gen_fonts.sh` z `--lv-fallback`
- Paleta: widgety biorą kolory z `ui_pal` w `on_create`; po zmianie palety przebudowa (`launcher_rebuild_all`), nie przemalowywanie
- Gadgetbridge wysyła tytuł utworu TYLKO przy zmianie (nigdy po ponownym połączeniu) — nie szukać błędu po stronie zegarka; linie do telefonu kończyć `\r\n` (GB obcina znak przed LF)
- Otwarcie /dev/ttyACM0 resetuje zegarek (DTR z cdc_acm) — do długich testów stały logger (scratchpad serd.py + FIFO)
- Budżet RAM wewn.: ~71 KB wolnego z BLE (2 połączenia), minimum ~12 KB przy NTP po starcie — nowe rzeczy na stałe w PSRAM
- Widok `tool_view` ma treść 12 px poniżej środka ekranu — elementy, które mają być na środku tarczy (pierścienie), wyrównywać z `-12`
- Wersje host USB przypięte w `main/idf_component.yml` (usb ~1.1, usb_host_msc ~1.2) — nowsze nie budują się z tą migawką IDF
- Nowy plik w `ui_theme/fonts/` wymaga `idf.py reconfigure` (file GLOB)
- Tryb samolotowy (`settings_t.airplane`, v5): WiFi blokuje `driver_up()` w wifi_link, BLE `advertise()`/`scan_apply()` w ble_link (`*_set_airplane`); narzędzia radiowe w menu/BOOT idą przez `RADIO_TOOL(...)` w main.c (komunikat zamiast narzędzia) — nowe narzędzie radiowe też tak opakować
- Napisy w UI zawsze dwujęzycznie: `TR("POLSKI", "ENGLISH")` (ui_theme.h, `settings_t.lang`); tablice statyczne = pary `_PL/_EN` + makro wyboru; etykiety menu `.label` + `.label_en`; `ble_decode` ma własne `ble_decode_en` (czyste C). Konsola i logi zostają po polsku. Literały sklejane z `LV_SYMBOL_*` muszą być w środku `TR(...)`
- Pamięć LVGL: `LV_USE_CUSTOM_MALLOC` → `board_lv_mem.c` (`heap_caps_malloc` w PSRAM, fallback na internal). Zwykły malloc dawał obiekty <16 KB do RAM wewn. (154 → 203 KB wolnego po zmianie, FPS bez zmian). NIE wracać do wbudowanej puli TLSF — to wywaliło migrację w 03.2026

## Aktualny stan
- [x] Etap 1: szkielet, LVGL 9 na sprzęcie — test na zegarku OK 2026-12-16 (orientacja, kolory, alfa+obrót, łuk, dotyk; ~50 FPS)
- Panel w tym egzemplarzu: CO5300 (ID 0xFF). FT3168 (ID 0x64) co ~3,7 s gubi jedną transakcję I2C (NACK) — obsłużone w board_touch.c
- `timegm()` niedostępne w libc IDF 6 → `utc_to_epoch()` w time_service.c
- Obrazki z v0.2: `tools/v8img_to_png.py` (tablica v8 → PNG, sekcja 32-bit) → `LVGLImage.py --cf RGB565A8`
- [x] Etap 2: model czasu, RTC/IMU na `board_i2c`, konsola USB — OK 2026-12-16
- [x] Etap 3a: motyw HUD, karuzela + panel powiadomień, tarcza 24h ze słońcem, IMU w tle — OK 2026-12-16
- [x] Etap 3b: ustawienia (NVS), Info, Ustawienia, tarcza B, okrągłe menu — OK 2026-12-17 (`47326eb`)
- Brak akumulatora w zegarku → ADC pokazuje napięcie USB (~4,6 V), UI: „ZASILANIE USB”
- [x] Alokacje LVGL w PSRAM (2026-12-17): internal ~203 KB
- [x] Etap 3c: powiadomienia (lista, baner, licznik), menu wielopoziomowe, pilot muzyki, wygaszanie ekranu — OK 2026-12-17 (`978d3ef`)
- Polskie znaki wpisane w konsoli giną (linenoise ESP) — testować ASCII; teksty z kodu/BLE są OK
- [ ] FT3168: ~4-sekundowe okresy braku odpowiedzi (2× w 11 min)
- [x] Etap 4: Gadgetbridge (powiadomienia, połączenia, muzyka w obie strony, czas, bateria), WiFi + NTP, skanery WiFi/BLE, klawiatura-pierścień, zapamiętane sieci — OK 2026-12-17 (`378d961`)
- [x] Etap 5: narzędzia „Flipper” (WiFi/BLE/LAN, SD + OUI, DYSK USB, PILOT HID), stoper/minutnik/budziki, krokomierz, podniesienie nadgarstka, AOD, gesty BOOT — OK 2026-12-18 (`e7d2731`)
- [ ] PENDRIVE: kod gotowy, test wymaga adaptera OTG z zasilaniem (dok USB-C z PD nie działa: Rd na CC, brak VBUS/PD)
