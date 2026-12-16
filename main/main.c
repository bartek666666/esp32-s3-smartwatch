#include "board_i2c.h"
#include "board_display.h"
#include "board_button.h"
#include "board_battery.h"
#include "settings_store.h"
#include "time_service.h"
#include "qmi8658.h"
#include "ui_theme.h"
#include "launcher.h"
#include "cli.h"
#include "face_sun24.h"
#include "info.h"
#include "settings_app.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_lvgl_port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NIGHT_BRIGHTNESS    20

static settings_t s_applied;

static const app_t *face_app(uint8_t face)
{
    return &face_sun24_app;     /* stage 3b step 4 adds the digital face */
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
static void on_settings(const settings_t *s)
{
    if (s->brightness != s_applied.brightness || s->night != s_applied.night) {
        board_display_set_brightness(s->night ? NIGHT_BRIGHTNESS : s->brightness);
    }
    if (s->night != s_applied.night || s->color_main != s_applied.color_main ||
        s->color_secondary != s_applied.color_secondary || s->lat != s_applied.lat || s->lon != s_applied.lon) {
        apply_palette(s);
        launcher_rebuild_all();     /* also recomputes the sun for a new location */
    }
    if (s->face != s_applied.face) {
        launcher_set_home(face_app(s->face));
    }
    s_applied = *s;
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

/* cfg | cfg bright N | cfg night 0|1 | cfg face N | cfg color RRGGBB RRGGBB | cfg loc LAT LON */
static int cmd_cfg(int argc, char **argv)
{
    if (argc >= 3) {
        const cfg_change_t c = {argv[1], argv[2], argc >= 4 ? argv[3] : NULL};
        lvgl_port_lock(0);              /* subscribers touch LVGL */
        settings_update(cfg_apply, (void *)&c);
        lvgl_port_unlock();
    }
    const settings_t *s = settings_get();
    printf("face=%u bright=%u night=%u color=%06lX/%06lX loc=%.2f/%.2f\n", s->face, s->brightness, s->night,
           (unsigned long)s->color_main, (unsigned long)s->color_secondary, s->lat, s->lon);
    return 0;
}

static int cmd_bat(int argc, char **argv)
{
    const uint32_t mv = board_battery_mv();
    printf("bateria: %lu mV, %u%%\n", (unsigned long)mv, board_battery_percent(mv));
    return 0;
}

void app_main(void)
{
    settings_init();
    s_applied = *settings_get();
    ESP_ERROR_CHECK(board_i2c_init());
    time_service_init(board_i2c_bus());          /* failure is logged; UI shows --:-- */
    qmi8658_init_async(board_i2c_bus());
    board_battery_init();
    ESP_ERROR_CHECK(board_display_init());
    board_display_set_brightness(s_applied.night ? NIGHT_BRIGHTNESS : s_applied.brightness);

    apply_palette(&s_applied);
    launcher_register(face_app(s_applied.face));     /* home */
    launcher_register(&info_app);
    launcher_register(&settings_app);
    launcher_start();
    settings_subscribe(on_settings);
    ESP_ERROR_CHECK(board_button_init(launcher_home));

    static const esp_console_cmd_t bench = {.command = "bench", .help = "Przewijanie karuzeli (pomiar FPS)", .func = cmd_bench};
    cli_register(&bench);
    static const esp_console_cmd_t cfg = {.command = "cfg", .help = "Ustawienia: cfg [bright N|night 0/1|face N|color RRGGBB RRGGBB|loc LAT LON]", .func = cmd_cfg};
    cli_register(&cfg);
    static const esp_console_cmd_t bat = {.command = "bat", .help = "Napięcie baterii", .func = cmd_bat};
    cli_register(&bat);
    ESP_ERROR_CHECK(cli_start());
}
