#include "board_i2c.h"
#include "board_display.h"
#include "board_button.h"
#include "board_battery.h"
#include "settings_store.h"
#include "time_service.h"
#include "qmi8658.h"
#include "ui_theme.h"
#include "launcher.h"
#include "quick_menu.h"
#include "tool_view.h"
#include "cli.h"
#include "face_sun24.h"
#include "face_digital.h"
#include "info.h"
#include "settings_app.h"
#include "notifications.h"
#include "notif_ui.h"
#include "music_remote.h"
#include "music_app.h"
#include "screen_power.h"
#include "gadgetbridge.h"
#include "wifi_link.h"
#include "wifi_scan.h"
#include "ble_scan.h"
#include "sd_store.h"
#include "files.h"
#include "wifi_tools.h"
#include "ble_tools.h"
#include "ble_decode.h"
#include "ble_link.h"
#include "lan_tools.h"
#include "hid_remote.h"
#include "chrono.h"
#include "alert.h"
#include "alarms.h"
#include "steps.h"
#include "steps_app.h"
#include "usb_modes.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_lvgl_port.h"
#include <stdio.h>
#include <strings.h>
#include "mbedtls/base64.h"
#include "esp_log.h"
#include <stdlib.h>
#include <string.h>

static settings_t s_applied;

static const app_t *face_app(uint8_t face)
{
    return face == 1 ? &face_digital_app : &face_sun24_app;
}

static void apply_palette(const settings_t *s)
{
    if (s->night) {
        ui_theme_set_colors(UI_NIGHT_MAIN, UI_NIGHT_SECONDARY);
    } else {
        ui_theme_set_colors(s->color_main, s->color_secondary);
    }
}

/* Single place where settings turn into hardware/UI state. Runs in the LVGL context. */
static void apply_boot_gestures(const settings_t *s);
static void refresh_boot_names(void);

static void on_settings(const settings_t *s)
{
    if (s->brightness != s_applied.brightness || s->night != s_applied.night) {
        screen_power_apply();
    }
    if (s->night != s_applied.night || s->color_main != s_applied.color_main ||
        s->color_secondary != s_applied.color_secondary || s->lat != s_applied.lat || s->lon != s_applied.lon) {
        apply_palette(s);
        launcher_rebuild_all();     /* also recomputes the sun for a new location */
    }
    if (s->face != s_applied.face) {
        launcher_set_home(face_app(s->face));
    }
    if (s->airplane != s_applied.airplane) {
        wifi_link_set_airplane(s->airplane);
        ble_link_set_airplane(s->airplane);
        tool_view_close();
    }
    if (s->lang != s_applied.lang) {
        ui_theme_set_lang(s->lang);
        ble_decode_en = s->lang;
        refresh_boot_names();
        tool_view_close();
        launcher_rebuild_all();
    }
    apply_boot_gestures(s);
    s_applied = *s;
}

/* ---- quick menu (tap on the face): top half shortcuts, bottom half toggles ---- */

static lv_obj_t *s_flashlight;

static void flashlight_off(void)
{
    lv_obj_delete(s_flashlight);
    s_flashlight = NULL;
    screen_power_set_flashlight(false);
}

static void flashlight_tap_cb(lv_event_t *e)
{
    flashlight_off();
}

static void act_flashlight(void)
{
    if (s_flashlight) {
        flashlight_off();
        return;
    }
    s_flashlight = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_flashlight);
    lv_obj_set_size(s_flashlight, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_style_bg_color(s_flashlight, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_flashlight, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(s_flashlight, false);
    lv_obj_set_gesture_bubble(s_flashlight, false);
    lv_obj_add_event_cb(s_flashlight, flashlight_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    screen_power_set_flashlight(true);
}

static void act_music(void)
{
    launcher_show(&music_app);
}

static void act_info(void)
{
    launcher_show(&info_app);
}

static void act_wifi_scan(void)
{
    wifi_scan_open();
}

static void act_ble_scan(void)
{
    ble_scan_open();
}

static void act_files(void)
{
    files_open();
}

static void act_usb_disk(void)
{
    usb_disk_open();
}

static void act_settings(void)
{
    launcher_show(&settings_app);
}

/* Airplane mode: radio off (BLE + WiFi), applied in on_settings() */
static void toggle_airplane(settings_t *s, void *ctx)
{
    s->airplane = !s->airplane;
}

static void act_airplane(void)
{
    settings_update(toggle_airplane, NULL);
}

static bool is_airplane(void)
{
    return settings_get()->airplane;
}

/* Radio tools in airplane mode: a short message instead of the tool */
static bool radio_blocked(void)
{
    if (!settings_get()->airplane) {
        return false;
    }
    lv_obj_t *c = tool_view_open_custom(TR("TRYB SAMOLOTOWY", "AIRPLANE MODE"), NULL);
    lv_obj_t *l = ui_theme_label(c, &font_hud_24, ui_pal.main,
                                 TR("RADIO WYŁĄCZONE\n\nWiFi i Bluetooth wrócą\npo wyłączeniu trybu\nsamolotowego (menu: SAMOLOT)",
                                    "RADIO OFF\n\nWiFi and Bluetooth return\nwhen airplane mode is off\n(menu: FLIGHT)"));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return true;
}

#define RADIO_TOOL(name, fn) \
    static void name(void)   \
    {                        \
        if (!radio_blocked()) { \
            fn();            \
        }                    \
    }

static void toggle_night(settings_t *s, void *ctx)
{
    s->night = !s->night;
}

static void act_night(void)
{
    settings_update(toggle_night, NULL);
}

static bool is_night(void)
{
    return settings_get()->night;
}

/* 25 / 50 / 75 / 100 % cyclically */
static void step_brightness(settings_t *s, void *ctx)
{
    const int pct = (s->brightness * 100 + 127) / 255;
    const int next = pct >= 100 ? 25 : (pct / 25 + 1) * 25;
    s->brightness = (uint8_t)(next * 255 / 100);
}

static void act_brightness(void)
{
    settings_update(step_brightness, NULL);
}

static bool is_bright(void)
{
    return true;
}

static const char *val_brightness(void)
{
    static char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", (settings_get()->brightness * 100 + 127) / 255);
    return buf;
}

RADIO_TOOL(r_wifi_scan, act_wifi_scan)
RADIO_TOOL(r_channels, channels_open)
RADIO_TOOL(r_probe, probe_open)
RADIO_TOOL(r_attacks, attacks_open)
RADIO_TOOL(r_ble_scan, act_ble_scan)
RADIO_TOOL(r_trackers, trackers_open)
RADIO_TOOL(r_pilot, hid_remote_open)
RADIO_TOOL(r_lan, lan_scan_open)

/* Tool folders (stage 5); empty slots are filled step by step */
static const quick_menu_item_t s_menu_wifi[QUICK_MENU_SEGMENTS] = {
    {.label = "SKAN", .label_en = "SCAN", .action = r_wifi_scan},
    {.label = "KANAŁY", .label_en = "CHANNELS", .action = r_channels},
    {.label = "PROBE", .label_en = "PROBE", .action = r_probe},
    {.label = "ATAKI", .label_en = "ATTACKS", .action = r_attacks},
    {.label = NULL},
    {.label = NULL},
};

static const quick_menu_item_t s_menu_ble[QUICK_MENU_SEGMENTS] = {
    {.label = "SKAN", .label_en = "SCAN", .action = r_ble_scan},
    {.label = "TRACKERY", .label_en = "TRACKERS", .action = r_trackers},
    {.label = "PILOT", .label_en = "REMOTE", .action = r_pilot},
    {.label = NULL},
    {.label = NULL},
    {.label = NULL},
};

static const quick_menu_item_t s_menu_net[QUICK_MENU_SEGMENTS] = {
    {.label = "LAN SKAN", .label_en = "LAN SCAN", .action = r_lan},
    {.label = NULL},
    {.label = NULL},
    {.label = NULL},
    {.label = NULL},
    {.label = NULL},
};

static const quick_menu_item_t s_menu_usb[QUICK_MENU_SEGMENTS] = {
    {.label = "DYSK", .label_en = "DISK", .action = act_usb_disk},
    {.label = "PENDRIVE", .label_en = "FLASH DRIVE", .action = usb_pendrive_open},
    {.label = NULL},
    {.label = NULL},
    {.label = NULL},
    {.label = NULL},
};

static const quick_menu_item_t s_menu_tools[QUICK_MENU_SEGMENTS] = {
    {.label = "STOPER", .label_en = "STOPWATCH", .action = stopwatch_open},
    {.label = "MINUTNIK", .label_en = "TIMER", .action = timer_open},
    {.label = "BUDZIK", .label_en = "ALARMS", .action = alarm_app_open},
    {.label = "PLIKI SD", .label_en = "SD FILES", .action = act_files},
    {.label = "USB", .label_en = "USB", .submenu = s_menu_usb},
    {.label = "KROKI", .label_en = "STEPS", .action = steps_app_open},
};

static const quick_menu_item_t s_menu_apps[QUICK_MENU_SEGMENTS] = {
    {.label = "MUZYKA", .label_en = "MUSIC", .action = act_music},
    {.label = "INFO", .label_en = "INFO", .action = act_info},
    {.label = "WIFI", .label_en = "WIFI", .submenu = s_menu_wifi},
    {.label = "BLE", .label_en = "BLE", .submenu = s_menu_ble},
    {.label = "SIEĆ", .label_en = "NETWORK", .submenu = s_menu_net},
    {.label = "NARZĘDZIA", .label_en = "TOOLS", .submenu = s_menu_tools},
};

/* clockwise from 9 o'clock: APLIKACJE, TARCZA (top), USTAWIENIA | JASNOŚĆ, LATARKA (bottom), NOC */
static const quick_menu_item_t s_menu[QUICK_MENU_SEGMENTS] = {
    {.label = "APLIKACJE", .label_en = "APPS", .submenu = s_menu_apps},
    {.label = "SAMOLOT", .label_en = "FLIGHT", .action = act_airplane, .is_on = is_airplane},
    {.label = "USTAWIENIA", .label_en = "SETTINGS", .action = act_settings},
    {.label = "JASNOŚĆ", .label_en = "BRIGHTNESS", .action = act_brightness, .is_on = is_bright, .value = val_brightness},
    {.label = "LATARKA", .label_en = "TORCH", .action = act_flashlight},
    {.label = "NOC", .label_en = "NIGHT", .action = act_night, .is_on = is_night},
};

/* New notification wakes the screen (the banner comes from notif_ui) */
static void on_notif(notif_event_t ev, uint32_t id)
{
    if (ev == NOTIF_EV_ADDED) {
        screen_power_wake();
    }
}

/* Alarm clock due (alarms task) -> full-screen alert with snooze in the LVGL task */
static alarm_t s_ringing_alarm;

static void alarm_snooze(void)
{
    alarms_snooze(&s_ringing_alarm);
}

static void alarm_show_async(void *arg)
{
    char text[16];
    snprintf(text, sizeof(text), "%02u:%02u", s_ringing_alarm.hour, s_ringing_alarm.min);
    alert_show(TR("BUDZIK", "ALARM"), text, alarm_snooze);
}

static void on_alarm(const alarm_t *a)
{
    lvgl_port_lock(0);
    s_ringing_alarm = *a;
    lv_async_call(alarm_show_async, NULL);
    lvgl_port_unlock();
}

/* Alarm nobody answered: leave a trace in the notifications */
static void alert_missed(const char *title)
{
    notif_add(NOTIF_TYPE_OTHER, "Zegarek", TR("Przegapiony alarm", "Missed alarm"), title);
}

/* BOOT long / double press actions, chosen in USTAWIENIA (settings_t.boot_long / boot_double) */
static const struct {
    const char *name;           /* Polish; also the console name for "open" */
    const char *name_en;
    void (*fn)(void);
} BOOT_ACTIONS[] = {
    {"BRAK", "NONE", NULL}, {"LATARKA", "TORCH", act_flashlight}, {"STOPER", "STOPWATCH", stopwatch_open},
    {"MINUTNIK", "TIMER", timer_open}, {"BUDZIK", "ALARM", alarm_app_open}, {"PILOT", "REMOTE", r_pilot},
    {"MUZYKA", "MUSIC", act_music}, {"SKAN WIFI", "WIFI SCAN", r_wifi_scan}, {"SKAN BLE", "BLE SCAN", r_ble_scan},
    {"LAN SKAN", "LAN SCAN", r_lan}, {"TRACKERY", "TRACKERS", r_trackers},
    {"PLIKI SD", "SD FILES", act_files}, {"KROKI", "STEPS", steps_app_open},
    {"SAMOLOT", "AIRPLANE", act_airplane},
};
#define BOOT_ACTION_CNT (sizeof(BOOT_ACTIONS) / sizeof(BOOT_ACTIONS[0]))
static const char *s_boot_names[BOOT_ACTION_CNT];

static void refresh_boot_names(void)
{
    for (size_t i = 0; i < BOOT_ACTION_CNT; i++) {
        s_boot_names[i] = TR(BOOT_ACTIONS[i].name, BOOT_ACTIONS[i].name_en);
    }
}

static void apply_boot_gestures(const settings_t *s)
{
    board_button_set_gestures(s->boot_long && s->boot_long < BOOT_ACTION_CNT,
                              s->boot_double && s->boot_double < BOOT_ACTION_CNT);
}

/* BOOT: wake only if dark; else flashlight off, otherwise menu / panel / home (launcher_home);
   long / double press run the chosen action */
static void on_button(board_button_event_t ev)
{
    if (screen_power_wake()) {
        return;
    }
    lvgl_port_lock(0);
    const bool light = s_flashlight != NULL;
    if (light) {
        flashlight_off();
    } else if (ev != BOARD_BUTTON_SHORT && !alert_is_open()) {
        const uint8_t a = ev == BOARD_BUTTON_LONG ? settings_get()->boot_long : settings_get()->boot_double;
        if (a < BOOT_ACTION_CNT && BOOT_ACTIONS[a].fn) {
            quick_menu_close();
            BOOT_ACTIONS[a].fn();
        }
        lvgl_port_unlock();
        return;
    }
    lvgl_port_unlock();
    if (!light) {
        launcher_home();
    }
}

/* bench: scroll the carousel back and forth (perf data goes to the LVGL perf monitor) */
static int cmd_bench(int argc, char **argv)
{
    for (int i = 0; i < 6; i++) {
        launcher_scroll_to(i % 2 == 0 ? 1 : 0);
        vTaskDelay(pdMS_TO_TICKS(700));
    }
    return 0;
}

typedef struct {
    const char *key;
    const char *val1, *val2;
} cfg_change_t;

static void cfg_apply(settings_t *s, void *ctx)
{
    const cfg_change_t *c = ctx;
    if (strcmp(c->key, "bright") == 0) {
        s->brightness = atoi(c->val1);
    } else if (strcmp(c->key, "night") == 0) {
        s->night = atoi(c->val1) != 0;
    } else if (strcmp(c->key, "timeout") == 0) {
        s->screen_timeout = atoi(c->val1);
    } else if (strcmp(c->key, "airplane") == 0) {
        s->airplane = atoi(c->val1) != 0;
    } else if (strcmp(c->key, "lang") == 0) {
        s->lang = atoi(c->val1) != 0;
    } else if (strcmp(c->key, "face") == 0) {
        s->face = atoi(c->val1);
    } else if (strcmp(c->key, "color") == 0 && c->val2) {
        s->color_main = strtoul(c->val1, NULL, 16);
        s->color_secondary = strtoul(c->val2, NULL, 16);
    } else if (strcmp(c->key, "loc") == 0 && c->val2) {
        s->lat = strtof(c->val1, NULL);
        s->lon = strtof(c->val2, NULL);
    }
}

/* cfg | cfg bright N | cfg night 0|1 | cfg timeout S | cfg face N | cfg color RRGGBB RRGGBB | cfg loc LAT LON */
static int cmd_cfg(int argc, char **argv)
{
    if (argc >= 3) {
        const cfg_change_t c = {argv[1], argv[2], argc >= 4 ? argv[3] : NULL};
        lvgl_port_lock(0);              /* subscribers touch LVGL */
        settings_update(cfg_apply, (void *)&c);
        lvgl_port_unlock();
    }
    const settings_t *s = settings_get();
    printf("face=%u bright=%u night=%u timeout=%u color=%06lX/%06lX loc=%.2f/%.2f\n", s->face, s->brightness,
           s->night, s->screen_timeout, (unsigned long)s->color_main, (unsigned long)s->color_secondary, s->lat, s->lon);
    return 0;
}

static int cmd_bat(int argc, char **argv)
{
    const uint32_t mv = board_battery_mv();
    printf("bateria: %lu mV, %u%%\n", (unsigned long)mv, board_battery_percent(mv));
    return 0;
}

/* open NAME (a BOOT action, e.g. "open skan wifi") | open home | open tile N | open menu | open panel */
static int cmd_open(int argc, char **argv)
{
    char name[32] = "";
    for (int i = 1; i < argc; i++) {
        if (i > 1) {
            strlcat(name, " ", sizeof(name));
        }
        strlcat(name, argv[i], sizeof(name));
    }
    if (strcasecmp(name, "home") == 0) {
        launcher_home();
        return 0;
    }
    if (strncasecmp(name, "tile ", 5) == 0) {
        launcher_scroll_to(atoi(name + 5));
        return 0;
    }
    lvgl_port_lock(0);
    if (strcasecmp(name, "menu") == 0) {
        quick_menu_open();
    } else if (strcasecmp(name, "panel") == 0) {
        launcher_open_panel();
    } else {
        size_t i = 0;
        while (i < BOOT_ACTION_CNT && strcasecmp(BOOT_ACTIONS[i].name, name) != 0 &&
               strcasecmp(BOOT_ACTIONS[i].name_en, name) != 0) {
            i++;
        }
        if (i < BOOT_ACTION_CNT && BOOT_ACTIONS[i].fn) {
            BOOT_ACTIONS[i].fn();
        } else {
            printf("nieznane: %s\n", name);
        }
    }
    lvgl_port_unlock();
    return 0;
}

/* shot NAME: the screen + lv_layer_top as RGB888, base64 between "SHOT NAME W H" and "SHOTEND"
   (tools/shot.py turns it into a PNG) */
typedef struct {
    lv_draw_buf_t *scr, *top;
    SemaphoreHandle_t done;
} shot_t;

static void shot_async(void *arg)          /* rendering needs the LVGL task's big stack */
{
    shot_t *sh = arg;
    sh->scr = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_ARGB8888);
    sh->top = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);
    xSemaphoreGive(sh->done);
}

static int cmd_shot(int argc, char **argv)
{
    shot_t sh = {.done = xSemaphoreCreateBinary()};
    lvgl_port_lock(0);
    lv_async_call(shot_async, &sh);
    lvgl_port_unlock();
    xSemaphoreTake(sh.done, portMAX_DELAY);
    vSemaphoreDelete(sh.done);
    lv_draw_buf_t *scr = sh.scr, *top = sh.top;
    if (!scr || !top) {
        printf("snapshot: brak pamięci\n");
        goto out;
    }
    const uint32_t w = scr->header.w, h = scr->header.h;
    esp_log_level_set("*", ESP_LOG_ERROR);     /* other tasks' logs would cut into the stream */
    printf("SHOT %s %lu %lu\n", argc > 1 ? argv[1] : "shot", (unsigned long)w, (unsigned long)h);
    uint8_t rgb[48];
    unsigned char b64[72];
    size_t n = 0;
    uint32_t seq = 0;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *a = scr->data + y * scr->header.stride;
        const uint8_t *b = top->data + y * top->header.stride;
        for (uint32_t x = 0; x < w; x++, a += 4, b += 4) {
            for (int c = 2; c >= 0; c--) {              /* ARGB8888 in memory: B G R A */
                rgb[n++] = (uint8_t)((b[c] * b[3] + a[c] * (255 - b[3])) / 255);
            }
            if (n == sizeof(rgb) || (y == h - 1 && x == w - 1)) {
                size_t olen;
                mbedtls_base64_encode(b64, sizeof(b64), &olen, rgb, n);
                printf("%05lX:%.*s\n", (unsigned long)seq++, (int)olen, b64);   /* numbered: a lost line stays a gap */
                n = 0;
                if (seq % 32 == 0) {
                    vTaskDelay(1);              /* let the idle task feed the watchdog */
                }
            }
        }
    }
    esp_log_level_set("*", ESP_LOG_INFO);
    printf("SHOTEND\n");
out:
    if (scr) {
        lv_draw_buf_destroy(scr);
    }
    if (top) {
        lv_draw_buf_destroy(top);
    }
    return 0;
}

void app_main(void)
{
    settings_init();
    notif_init();
    music_remote_init();
    s_applied = *settings_get();
    ESP_ERROR_CHECK(board_i2c_init());
    time_service_init(board_i2c_bus());          /* failure is logged; UI shows --:-- */
    qmi8658_init_async(board_i2c_bus());
    board_battery_init();
    sd_store_init();                             /* no card = tools show "BRAK KARTY" */
    ESP_ERROR_CHECK(board_display_init());
    screen_power_init();

    apply_palette(&s_applied);
    ui_theme_set_lang(s_applied.lang);
    ble_decode_en = s_applied.lang;
    launcher_register(face_app(s_applied.face));     /* home */
    launcher_register(&music_app);
    launcher_register(&info_app);
    refresh_boot_names();
    settings_app_set_boot_actions(s_boot_names, BOOT_ACTION_CNT);
    launcher_register(&settings_app);
    quick_menu_set_items(s_menu);
    notif_ui_init();
    notif_subscribe(on_notif);
    launcher_start();
    settings_subscribe(on_settings);
    apply_boot_gestures(settings_get());
    ESP_ERROR_CHECK(board_button_init(on_button));
    ble_link_set_airplane(s_applied.airplane);  /* before BLE / WiFi start: nothing goes on air */
    wifi_link_set_airplane(s_applied.airplane);
    gadgetbridge_init();                        /* BLE: phone via Gadgetbridge */
    static const alert_hooks_t alert_hooks = {.sound = gadgetbridge_find_phone, .missed = alert_missed};
    alert_set_hooks(&alert_hooks);
    alarms_init(on_alarm);
    steps_init();
    usb_modes_init();
    steps_set_sample_hook(screen_power_motion);            /* raise to wake */
    trackers_init();                            /* optional background tracker detector */
    wifi_link_init();                           /* WiFi on demand: NTP once a day */

    static const esp_console_cmd_t bench = {.command = "bench", .help = "Przewijanie karuzeli (pomiar FPS)", .func = cmd_bench};
    cli_register(&bench);
    static const esp_console_cmd_t cfg = {.command = "cfg", .help = "Ustawienia: cfg [bright N|night 0/1|timeout S|face N|lang 0/1|airplane 0/1|color RRGGBB RRGGBB|loc LAT LON]", .func = cmd_cfg};
    cli_register(&cfg);
    static const esp_console_cmd_t bat = {.command = "bat", .help = "Napięcie baterii", .func = cmd_bat};
    cli_register(&bat);
    static const esp_console_cmd_t open = {.command = "open", .help = "Otwórz: open NAZWA|home|tile N|menu|panel", .func = cmd_open};
    cli_register(&open);
    static const esp_console_cmd_t shot = {.command = "shot", .help = "Zrzut ekranu (tools/shot.py)", .func = cmd_shot};
    cli_register(&shot);
    ESP_ERROR_CHECK(cli_start());
}
