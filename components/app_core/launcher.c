/*
 * Navigation (user decision 2026-12-16): horizontal carousel of apps (lv_tileview, one row),
 * swipe down anywhere = notification panel sliding from the top (on lv_layer_top), swipe up closes it.
 */
#include "launcher.h"
#include "quick_menu.h"
#include "tool_view.h"
#include "ring_kb.h"
#include "alert.h"
#include "ui_theme.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"

#define LAUNCHER_MAX_APPS   16
#define PANEL_ANIM_MS       250

static const char *TAG = "launcher";
static const app_t *s_apps[LAUNCHER_MAX_APPS];
static lv_obj_t *s_tiles[LAUNCHER_MAX_APPS];
static int s_app_cnt;
static int s_current = -1;
static lv_obj_t *s_tileview;
static lv_obj_t *s_panel;
static lv_obj_t *s_panel_content;
static bool s_panel_open;
static launcher_panel_build_t s_panel_builder;
static launcher_panel_open_t s_panel_on_open;

void launcher_register(const app_t *app)
{
    if (s_app_cnt >= LAUNCHER_MAX_APPS) {
        ESP_LOGE(TAG, "Za dużo aplikacji, pomijam %s", app->name);
        return;
    }
    s_apps[s_app_cnt++] = app;
}

static void switch_to(int idx)
{
    if (idx == s_current || idx < 0) {
        return;
    }
    if (s_current >= 0 && s_apps[s_current]->on_hide) {
        s_apps[s_current]->on_hide();
    }
    s_current = idx;
    ESP_LOGI(TAG, "Kafel %d: %s", idx, s_apps[idx]->name);
    if (s_apps[idx]->on_show) {
        s_apps[idx]->on_show();
    }
}

static void tile_changed_cb(lv_event_t *e)
{
    lv_obj_t *active = lv_tileview_get_tile_active(s_tileview);
    for (int i = 0; i < s_app_cnt; i++) {
        if (s_tiles[i] == active) {
            switch_to(i);
            return;
        }
    }
}

static void destroy_app(int i)
{
    if (s_apps[i]->on_destroy) {
        s_apps[i]->on_destroy();
    }
    lv_obj_clean(s_tiles[i]);
}

static void set_home_async(void *face)
{
    if (s_current == 0 && s_apps[0]->on_hide) {
        s_apps[0]->on_hide();
    }
    destroy_app(0);
    s_apps[0] = face;
    s_apps[0]->on_create(s_tiles[0]);
    if (s_current == 0 && s_apps[0]->on_show) {
        s_apps[0]->on_show();
    }
    ESP_LOGI(TAG, "Tarcza: %s", s_apps[0]->name);
}

static void create_panel(void);

static void rebuild_async(void *arg)
{
    if (s_current >= 0 && s_apps[s_current]->on_hide) {
        s_apps[s_current]->on_hide();
    }
    for (int i = 0; i < s_app_cnt; i++) {
        destroy_app(i);
        s_apps[i]->on_create(s_tiles[i]);
    }
    lv_obj_delete(s_panel);
    s_panel_open = false;
    create_panel();
    if (s_current >= 0 && s_apps[s_current]->on_show) {
        s_apps[s_current]->on_show();
    }
    ESP_LOGI(TAG, "Przebudowano UI");
}

void launcher_set_home(const app_t *face)
{
    lvgl_port_lock(0);
    if (s_tileview && face != s_apps[0]) {
        lv_async_call(set_home_async, (void *)face);
    }
    lvgl_port_unlock();
}

void launcher_rebuild_all(void)
{
    lvgl_port_lock(0);
    if (s_tileview) {
        lv_async_call(rebuild_async, NULL);
    }
    lvgl_port_unlock();
}

static void panel_anim_y(void *obj, int32_t v)
{
    lv_obj_set_y(obj, v);
}

static void panel_set_open(bool open)
{
    if (open == s_panel_open) {
        return;
    }
    s_panel_open = open;
    if (s_panel_on_open) {
        s_panel_on_open(open);
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_panel);
    lv_anim_set_exec_cb(&a, panel_anim_y);
    lv_anim_set_values(&a, lv_obj_get_y(s_panel), open ? 0 : -UI_SCREEN_SIZE);
    lv_anim_set_duration(&a, PANEL_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void gesture_cb(lv_event_t *e)
{
    const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_BOTTOM && !s_panel_open) {
        panel_set_open(true);
    } else if (dir == LV_DIR_TOP && s_panel_open) {
        panel_set_open(false);
    }
}

static void hint_cb(lv_event_t *e)
{
    panel_set_open(false);
}

static void create_panel(void)
{
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_pos(s_panel, 0, -UI_SCREEN_SIZE);
    lv_obj_set_style_bg_color(s_panel, ui_pal.bg_bottom, 0);
    lv_obj_set_style_bg_opa(s_panel, 245, 0);
    lv_obj_set_scrollable(s_panel, false);
    /* stop gesture bubbling here, otherwise swipe-up goes to lv_layer_top() and never reaches gesture_cb */
    lv_obj_set_gesture_bubble(s_panel, false);
    lv_obj_add_event_cb(s_panel, gesture_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t *title = ui_theme_label(s_panel, &font_hud_24, ui_pal.main, TR("// POWIADOMIENIA", "// NOTIFICATIONS"));
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 50);

    lv_obj_t *bar = lv_obj_create(s_panel);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 260, 3);
    lv_obj_set_style_bg_color(bar, ui_pal.main, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 85);
    lv_obj_set_clickable(bar, false);

    s_panel_content = lv_obj_create(s_panel);
    lv_obj_remove_style_all(s_panel_content);
    lv_obj_set_size(s_panel_content, 340, 290);
    lv_obj_align(s_panel_content, LV_ALIGN_TOP_MID, 0, 100);
    lv_obj_set_gesture_bubble(s_panel_content, true);
    /* no elastic overscroll: at the end of the list a swipe up becomes the close gesture */
    lv_obj_set_scroll_elastic(s_panel_content, false);
    lv_obj_set_scroll_dir(s_panel_content, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_panel_content, LV_SCROLLBAR_MODE_OFF);

    if (s_panel_builder) {
        s_panel_builder(s_panel_content);
    } else {
        lv_obj_t *empty = ui_theme_label(s_panel_content, &font_hud_18, ui_pal.secondary, TR("BRAK POWIADOMIEŃ", "NO NOTIFICATIONS"));
        lv_obj_center(empty);
    }

    lv_obj_t *hint = ui_theme_label(s_panel, &font_hud_24, ui_pal.main, LV_SYMBOL_UP);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_obj_set_ext_click_area(hint, 24);
    lv_obj_set_clickable(hint, true);
    lv_obj_add_event_cb(hint, hint_cb, LV_EVENT_SHORT_CLICKED, NULL);
}

void launcher_start(void)
{
    if (s_app_cnt == 0) {
        ESP_LOGE(TAG, "Brak zarejestrowanych aplikacji");
        return;
    }
    lvgl_port_lock(0);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    s_tileview = lv_tileview_create(scr);
    lv_obj_set_size(s_tileview, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_style_bg_opa(s_tileview, LV_OPA_TRANSP, 0);
    lv_obj_set_scrollbar_mode(s_tileview, LV_SCROLLBAR_MODE_OFF);
    for (int i = 0; i < s_app_cnt; i++) {
        lv_dir_t dir = LV_DIR_NONE;
        if (i > 0) {
            dir |= LV_DIR_LEFT;
        }
        if (i < s_app_cnt - 1) {
            dir |= LV_DIR_RIGHT;
        }
        s_tiles[i] = lv_tileview_add_tile(s_tileview, i, 0, dir);
        lv_obj_set_scrollbar_mode(s_tiles[i], LV_SCROLLBAR_MODE_OFF);
        s_apps[i]->on_create(s_tiles[i]);
    }
    lv_obj_add_event_cb(s_tileview, tile_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    /* gestures from any tile bubble up to the screen */
    lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);

    create_panel();
    switch_to(0);
    lvgl_port_unlock();
}

void launcher_home(void)
{
    lvgl_port_lock(0);
    if (alert_close()) {
        /* BOOT silences a ringing alarm first */
    } else if (quick_menu_close()) {
        /* then the menu */
    } else if (ring_kb_close()) {
        /* then the keyboard (cancel) */
    } else if (tool_view_close()) {
        /* then an open tool (scanner) */
    } else if (s_panel_open) {
        panel_set_open(false);
    } else if (s_tileview) {
        lv_tileview_set_tile_by_index(s_tileview, 0, 0, LV_ANIM_ON);
    }
    lvgl_port_unlock();
}

void launcher_scroll_to(int idx)
{
    lvgl_port_lock(0);
    if (s_tileview && idx >= 0 && idx < s_app_cnt) {
        lv_tileview_set_tile_by_index(s_tileview, idx, 0, LV_ANIM_ON);
    }
    lvgl_port_unlock();
}

void launcher_show(const app_t *app)
{
    for (int i = 0; i < s_app_cnt; i++) {
        if (s_apps[i] == app) {
            launcher_scroll_to(i);
            return;
        }
    }
    ESP_LOGW(TAG, "Aplikacja %s nie jest w karuzeli", app->name);
}

const app_t *launcher_current(void)
{
    return s_current >= 0 ? s_apps[s_current] : NULL;
}

lv_obj_t *launcher_notif_content(void)
{
    return s_panel_content;
}

void launcher_set_panel_builder(launcher_panel_build_t build, launcher_panel_open_t on_open)
{
    s_panel_builder = build;
    s_panel_on_open = on_open;
}

void launcher_open_panel(void)
{
    lvgl_port_lock(0);
    if (s_panel) {
        panel_set_open(true);
    }
    lvgl_port_unlock();
}

bool launcher_panel_is_open(void)
{
    return s_panel_open;
}
