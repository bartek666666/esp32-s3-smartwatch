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
main/main.c                 ← app_main: board_i2c_init → board_display_init → rejestracja aplikacji → launcher_start
components/board/           ← sprzęt: board_pins.h (WSZYSTKIE piny), board_i2c (jedna magistrala i2c_master), board_display (QSPI+LVGL+dotyk), lcd_id
components/app_core/        ← app_t + launcher (rejestr aplikacji, przełączanie ekranów)
components/apps/<nazwa>/    ← każda aplikacja/narzędzie osobnym komponentem (EXTRA_COMPONENT_DIRS)
  test_screen/              ← ekran testowy etapu 1
```

## Mapa kodu — kluczowe symbole
- `board_display_init()` → board_display.c — LCD (SH8601/CO5300 wykrywane `lcd_id_read()`), esp_lvgl_port (rotate 270°, swap bytes, rounder), dotyk FT3168 przez `esp_lcd_touch_ft5x06`
- `board_display_set_brightness()` → board_display.c — komenda 0x51
- `board_i2c_bus()` → board_i2c.c — wspólny uchwyt dla dotyku, RTC, IMU
- `launcher_register()/launcher_open()` → launcher.c — aplikacja buduje UI w `on_enter(root)`, launcher kasuje `root` przy wyjściu

## Zasady
- Każde wywołanie lv_* spoza taska LVGL pod `lvgl_port_lock()/lvgl_port_unlock()`; callbacki aplikacji (`on_enter`/`on_exit`, eventy, `lv_timer`) już są w kontekście LVGL
- Task LVGL ma stos 64 KB w PSRAM → nigdy nie robić w nim operacji na flashu (NVS, init WiFi/BT) — przekazać do osobnego taska ze stosem w INTERNAL
- LVGL 9.6: zamiast `lv_obj_add_flag/remove_flag` używać `lv_obj_set_hidden()/lv_obj_set_clickable()/...` (stare są deprecated)
- Pamięć LVGL: `LV_USE_CLIB_MALLOC` (malloc systemowy, PSRAM). NIE wracać do wbudowanej puli TLSF — to wywaliło migrację w 03.2026

## Aktualny stan
- [x] Etap 1: szkielet, LVGL 9 na sprzęcie — test na zegarku OK 2026-12-16 (orientacja, kolory, alfa+obrót, łuk, dotyk; ~50 FPS)
- Panel w tym egzemplarzu: CO5300 (ID 0xFF). FT3168 co ~3,7 s nie odpowiada na I2C (log `FT5x06: I2C read error`) — dotyk działa, sprawa otwarta
- Obrazki z v0.2: `tools/v8img_to_png.py` (tablica v8 → PNG, sekcja 32-bit) → `LVGLImage.py --cf RGB565A8`
- [ ] Etap 2: model czasu (RTC → settimeofday) + RTC/IMU na `board_i2c`
- [ ] Etap 3: przeniesienie UI z v0.2 (obrazki do regeneracji z PNG)
- [ ] Etap 4: BLE (NimBLE: CTS, powiadomienia, pilot muzyki) + WiFi z koegzystencją
