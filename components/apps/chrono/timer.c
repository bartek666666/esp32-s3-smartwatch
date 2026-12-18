#include <stdio.h>
#include "chrono.h"
#include "tool_view.h"
#include "ring_picker.h"
#include "alert.h"
#include "ui_theme.h"
#include "esp_timer.h"
#include "esp_lvgl_port.h"

#define UI_MS           200
#define PROGRESS_STEPS  1000
#define CONTENT_Y       12      /* tool_view content sits this much below the screen centre */

static int s_set_sec = 5 * 60;          /* chosen duration */
static bool s_running;
static int64_t s_end_us;                /* running: when it rings */
static int64_t s_left_us;               /* paused: what is left (0 = not started) */
static esp_timer_handle_t s_tmr;

static lv_obj_t *s_ring, *s_min, *s_sec, *s_quick;
static lv_obj_t *s_btn_start;
static lv_timer_t *s_timer;
static bool s_edit_min = true;          /* the ring edits minutes / seconds */

static int64_t left_us(void)
{
    if (s_running) {
        const int64_t l = s_end_us - esp_timer_get_time();
        return l > 0 ? l : 0;
    }
    return s_left_us ? s_left_us : (int64_t)s_set_sec * 1000000;
}

static void expired_async(void *arg)
{
    s_running = false;
    s_left_us = 0;
    char text[16];
    snprintf(text, sizeof(text), "%02d:%02d", s_set_sec / 60, s_set_sec % 60);
    alert_show(TR("MINUTNIK", "TIMER"), text, NULL);
}

static void tmr_cb(void *arg)
{
    lvgl_port_lock(0);                  /* esp_timer task: hand over to LVGL */
    lv_async_call(expired_async, NULL);
    lvgl_port_unlock();
}

static void show(void)
{
    if (!s_timer) {
        return;
    }
    const int64_t l = left_us();
    const int secs = (int)((l + 999999) / 1000000);
    lv_label_set_text_fmt(s_min, "%02d", secs / 60);
    lv_label_set_text_fmt(s_sec, "%02d", secs % 60);
    const bool editing = !s_running && !s_left_us;
    lv_obj_set_style_text_color(s_min, !editing || s_edit_min ? ui_pal.main : ui_pal.secondary, 0);
    lv_obj_set_style_text_color(s_sec, !editing || !s_edit_min ? ui_pal.main : ui_pal.secondary, 0);
    ring_picker_set_enabled(s_ring, editing);
    if (editing) {
        ring_picker_set(s_ring, s_edit_min ? s_set_sec / 60 : s_set_sec % 60, 60);
    } else {
        const int64_t total = (int64_t)s_set_sec * 1000000;
        ring_picker_set(s_ring, total ? (int)(l * (PROGRESS_STEPS - 1) / total) : 0, PROGRESS_STEPS);
    }
    if (editing) {
        lv_obj_remove_flag(s_quick, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_quick, LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(lv_obj_get_child(s_btn_start, 0), s_running ? TR("STOP", "STOP") : TR("START", "START"));
    tool_view_set_status(s_running ? TR("ODLICZA", "COUNTING") : s_left_us ? TR("PAUZA", "PAUSED") : TR("USTAW CZAS", "SET TIME"));
}

static void ui_cb(lv_timer_t *t)
{
    if (s_running) {
        show();
    }
}

static void ring_cb(int value, void *user)
{
    if (s_running || s_left_us) {
        return;
    }
    s_set_sec = s_edit_min ? value * 60 + s_set_sec % 60 : s_set_sec / 60 * 60 + value;
    show();
}

static void select_cb(lv_event_t *e)
{
    s_edit_min = lv_event_get_user_data(e) != NULL;
    show();
}

static void quick_cb(lv_event_t *e)
{
    s_set_sec = (int)(intptr_t)lv_event_get_user_data(e) * 60;
    s_edit_min = true;
    show();
}

static void act_start(void)
{
    if (s_running) {
        esp_timer_stop(s_tmr);
        s_left_us = left_us();
        s_running = false;
    } else {
        const int64_t l = left_us();
        if (l <= 0) {
            tool_view_toast(TR("USTAW CZAS", "SET TIME"), TOOL_TOAST_ERR);
            return;
        }
        s_end_us = esp_timer_get_time() + l;
        esp_timer_start_once(s_tmr, l);
        s_running = true;
        s_left_us = 0;
    }
    show();
}

static void act_reset(void)
{
    esp_timer_stop(s_tmr);
    s_running = false;
    s_left_us = 0;
    show();
}

static void on_close(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

static lv_obj_t *clickable_label(lv_obj_t *parent, const lv_font_t *font, const char *text, lv_event_cb_t cb,
                                 void *user)
{
    lv_obj_t *l = ui_theme_label(parent, font, ui_pal.main, text);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(l, 10);
    lv_obj_add_event_cb(l, cb, LV_EVENT_CLICKED, user);
    return l;
}

void timer_open(void)
{
    if (!s_tmr) {
        const esp_timer_create_args_t args = {.callback = tmr_cb, .name = "minutnik"};
        esp_timer_create(&args, &s_tmr);
    }
    lv_obj_t *c = tool_view_open_custom(TR("MINUTNIK", "TIMER"), on_close);
    s_ring = ring_picker_create(c, 266, 60, ring_cb, NULL);
    lv_obj_align(s_ring, LV_ALIGN_CENTER, 0, -CONTENT_Y);   /* centre of the dial, not of the content */

    lv_obj_t *row = lv_obj_create(c);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, -CONTENT_Y - 14);
    s_min = clickable_label(row, &font_hud_clock_72, "05", select_cb, (void *)1);
    ui_theme_label(row, &font_hud_clock_72, ui_pal.main, ":");
    s_sec = clickable_label(row, &font_hud_clock_72, "00", select_cb, NULL);

    s_quick = lv_obj_create(c);
    lv_obj_remove_style_all(s_quick);
    lv_obj_set_size(s_quick, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_quick, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_quick, 18, 0);
    lv_obj_align(s_quick, LV_ALIGN_CENTER, 0, -CONTENT_Y + 48);
    static const int QUICK[] = {1, 5, 10, 25};
    for (size_t i = 0; i < sizeof(QUICK) / sizeof(QUICK[0]); i++) {
        char t[4];
        snprintf(t, sizeof(t), "%d", QUICK[i]);
        lv_obj_t *q = clickable_label(s_quick, &font_hud_24, t, quick_cb, (void *)(intptr_t)QUICK[i]);
        lv_obj_set_style_text_color(q, ui_pal.secondary, 0);
    }

    s_btn_start = tool_view_add_action(TR("START", "START"), act_start);
    tool_view_add_action(TR("ZERUJ", "RESET"), act_reset);
    s_timer = lv_timer_create(ui_cb, UI_MS, NULL);
    show();
}
