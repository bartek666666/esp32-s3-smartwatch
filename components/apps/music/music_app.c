/*
 * Music remote page. Hexagon outlines are static (background canvas), buttons are transparent
 * clickable objects on top. State changes may come from any task -> lv_async_call.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "music_app.h"
#include "music_remote.h"
#include "ui_theme.h"
#include "esp_lvgl_port.h"

#define BTN_Y           310     /* centre of the transport row */
#define BTN_STEP        104
#define HEX_R           38
#define BAR_W           300
#define VOL_Y           386

static lv_obj_t *s_header, *s_app, *s_title, *s_artist, *s_bar, *s_pos, *s_dur, *s_vol, *s_offline;
static lv_obj_t *s_play_label;
static lv_obj_t *s_controls[5];
static lv_timer_t *s_timer;
static bool s_visible, s_refresh_pending;

static void hexagon(lv_layer_t *layer, int cx, int cy, int r, lv_color_t color, lv_opa_t opa)
{
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = color;
    l.opa = opa;
    l.width = 2;
    for (int i = 0; i < 6; i++) {
        const float a0 = (60.0f * i + 30.0f) * (float)M_PI / 180.0f;
        const float a1 = (60.0f * (i + 1) + 30.0f) * (float)M_PI / 180.0f;
        l.p1 = (lv_point_precise_t){cx + r * cosf(a0), cy + r * sinf(a0)};
        l.p2 = (lv_point_precise_t){cx + r * cosf(a1), cy + r * sinf(a1)};
        lv_draw_line(layer, &l);
    }
}

static void draw_static(lv_layer_t *layer, void *user)
{
    for (int i = -1; i <= 1; i++) {
        hexagon(layer, UI_CENTER + i * BTN_STEP, BTN_Y, HEX_R, ui_pal.secondary, i == 0 ? 220 : 140);
    }
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = ui_pal.main;
    l.opa = 120;
    l.width = 1;
    l.p1 = (lv_point_precise_t){UI_CENTER - 140, 134};
    l.p2 = (lv_point_precise_t){UI_CENTER + 140, 134};
    lv_draw_line(layer, &l);
}

static void fmt_time(char *buf, size_t n, uint32_t s)
{
    snprintf(buf, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void refresh(void)
{
    music_state_t st;
    music_remote_get(&st);

    lv_obj_set_hidden(s_offline, st.connected);
    lv_obj_set_hidden(s_title, !st.connected);
    lv_obj_set_hidden(s_artist, !st.connected);
    for (int i = 0; i < 5; i++) {
        lv_obj_set_state(s_controls[i], LV_STATE_DISABLED, !st.connected);
    }
    lv_label_set_text(s_header, st.connected && !st.playing ? TR("// AUDIO :: PAUZA", "// AUDIO :: PAUSED") : "// AUDIO");
    lv_label_set_text(s_app, st.connected ? st.app : "");

    /* set texts only on change: a circular-scroll label restarts its animation on every set */
    if (strcmp(lv_label_get_text(s_title), st.title) != 0) {
        lv_label_set_text(s_title, st.title[0] ? st.title : "---");
    }
    lv_label_set_text(s_artist, st.artist);
    lv_label_set_text(s_play_label, st.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);

    char a[12], b[12];
    fmt_time(a, sizeof(a), st.position_s);
    fmt_time(b, sizeof(b), st.duration_s);
    lv_label_set_text(s_pos, st.connected ? a : "");
    lv_label_set_text(s_dur, st.connected && st.duration_s ? b : "");
    lv_bar_set_value(s_bar, st.duration_s ? (int32_t)(st.position_s * 1000 / st.duration_s) : 0, LV_ANIM_OFF);
    lv_label_set_text_fmt(s_vol, LV_SYMBOL_VOLUME_MAX " %u%%", st.volume);
}

static void tick_cb(lv_timer_t *t)
{
    refresh();
}

static void refresh_async(void *arg)
{
    s_refresh_pending = false;
    if (s_visible) {
        refresh();
    }
}

static void on_state(void)
{
    lvgl_port_lock(0);
    if (!s_refresh_pending) {
        s_refresh_pending = true;
        lv_async_call(refresh_async, NULL);
    }
    lvgl_port_unlock();
}

static void btn_cb(lv_event_t *e)
{
    music_remote_command((music_cmd_t)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *button(lv_obj_t *root, music_cmd_t cmd, int32_t cx, int32_t cy, int32_t size, const char *symbol,
                        const lv_font_t *font)
{
    lv_obj_t *b = lv_obj_create(root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, size, size);
    lv_obj_set_pos(b, cx - size / 2, cy - size / 2);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, 90, LV_STATE_PRESSED);
    lv_obj_set_style_opa(b, 70, LV_STATE_DISABLED);
    lv_obj_set_scrollable(b, false);
    lv_obj_add_event_cb(b, btn_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)cmd);
    lv_obj_t *l = ui_theme_label(b, font, ui_pal.secondary, symbol);
    lv_obj_center(l);
    s_controls[cmd] = b;
    return l;
}

static void music_create(lv_obj_t *root)
{
    ui_theme_bg_create(root, draw_static, NULL);

    s_header = ui_theme_label(root, &font_hud_24, ui_pal.main, "// AUDIO");
    lv_obj_align(s_header, LV_ALIGN_TOP_MID, 0, 72);
    s_app = ui_theme_label(root, &font_hud_18, ui_pal.main, "");
    lv_obj_set_style_text_opa(s_app, 190, 0);
    lv_obj_align(s_app, LV_ALIGN_TOP_MID, 0, 104);

    s_title = ui_theme_label(root, &font_hud_32, ui_pal.secondary, "");
    lv_obj_set_width(s_title, 320);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 146);
    s_artist = ui_theme_label(root, &font_hud_24, ui_pal.main, "");
    lv_obj_set_width(s_artist, 300);
    lv_obj_set_style_text_align(s_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(s_artist, LV_ALIGN_TOP_MID, 0, 188);

    s_offline = ui_theme_label(root, &font_hud_24, ui_pal.main, TR("BRAK POŁĄCZENIA\nZ TELEFONEM", "NO PHONE\nCONNECTION"));
    lv_obj_set_style_text_align(s_offline, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_offline, LV_ALIGN_TOP_MID, 0, 150);

    s_bar = lv_bar_create(root);
    lv_obj_remove_style_all(s_bar);
    lv_obj_set_size(s_bar, BAR_W, 10);
    lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, 234);
    lv_bar_set_range(s_bar, 0, 1000);
    lv_obj_set_style_bg_color(s_bar, ui_pal.secondary, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_bar, 45, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_bar, ui_pal.secondary, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_bar, 220, LV_PART_INDICATOR);
    lv_obj_set_clickable(s_bar, false);
    s_pos = ui_theme_label(root, &font_hud_18, ui_pal.secondary, "");
    lv_obj_align_to(s_pos, s_bar, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 4);
    s_dur = ui_theme_label(root, &font_hud_18, ui_pal.secondary, "");
    lv_obj_align_to(s_dur, s_bar, LV_ALIGN_OUT_BOTTOM_RIGHT, 0, 4);

    button(root, MUSIC_CMD_PREV, UI_CENTER - BTN_STEP, BTN_Y, HEX_R * 2, LV_SYMBOL_PREV, &font_hud_24);
    s_play_label = button(root, MUSIC_CMD_PLAY_PAUSE, UI_CENTER, BTN_Y, HEX_R * 2, LV_SYMBOL_PLAY, &font_hud_24);
    button(root, MUSIC_CMD_NEXT, UI_CENTER + BTN_STEP, BTN_Y, HEX_R * 2, LV_SYMBOL_NEXT, &font_hud_24);
    button(root, MUSIC_CMD_VOL_DOWN, UI_CENTER - 92, VOL_Y, 56, LV_SYMBOL_MINUS, &font_hud_24);
    button(root, MUSIC_CMD_VOL_UP, UI_CENTER + 92, VOL_Y, 56, LV_SYMBOL_PLUS, &font_hud_24);
    s_vol = ui_theme_label(root, &font_hud_24, ui_pal.secondary, "");
    lv_obj_align(s_vol, LV_ALIGN_TOP_MID, 0, VOL_Y - 14);

    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

static void music_show(void)
{
    s_visible = true;
    refresh();
    lv_timer_resume(s_timer);
}

static void music_hide(void)
{
    s_visible = false;
    lv_timer_pause(s_timer);
}

static void music_destroy(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_visible = false;
}

static bool s_subscribed;

static void music_create_once(lv_obj_t *root)
{
    if (!s_subscribed) {
        music_remote_subscribe(on_state);
        s_subscribed = true;
    }
    music_create(root);
}

const app_t music_app = {
    .name = "Muzyka",
    .on_create = music_create_once,
    .on_show = music_show,
    .on_hide = music_hide,
    .on_destroy = music_destroy,
};
