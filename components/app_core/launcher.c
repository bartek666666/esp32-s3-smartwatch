#include "launcher.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"

#define LAUNCHER_MAX_APPS 16

static const char *TAG = "launcher";
static const app_t *s_apps[LAUNCHER_MAX_APPS];
static int s_app_cnt;
static const app_t *s_current;
static lv_obj_t *s_root;

void launcher_register(const app_t *app)
{
    if (s_app_cnt >= LAUNCHER_MAX_APPS) {
        ESP_LOGE(TAG, "Za dużo aplikacji, pomijam %s", app->name);
        return;
    }
    s_apps[s_app_cnt++] = app;
}

void launcher_open(const app_t *app)
{
    if (!app || app == s_current) {
        return;
    }
    lvgl_port_lock(0);
    if (s_current) {
        if (s_current->on_exit) {
            s_current->on_exit();
        }
        lv_obj_delete(s_root);
    }
    s_root = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
    s_current = app;
    ESP_LOGI(TAG, "Otwieram: %s", app->name);
    app->on_enter(s_root);
    lvgl_port_unlock();
}

void launcher_start(void)
{
    if (s_app_cnt == 0) {
        ESP_LOGE(TAG, "Brak zarejestrowanych aplikacji");
        return;
    }
    launcher_open(s_apps[0]);
}

const app_t *launcher_current(void)
{
    return s_current;
}
