#include <string.h>
#include "alert.h"
#include "ui_theme.h"
#include "screen_power.h"

#define BLINK_MS    500
#define TIMEOUT_MS  (5 * 60 * 1000)

static alert_hooks_t s_hooks;
static lv_obj_t *s_root;
static lv_obj_t *s_text;
static lv_timer_t *s_blink;
static uint32_t s_started;
static bool s_phase;
static void (*s_on_snooze)(void);
static char s_title[32];

void alert_set_hooks(const alert_hooks_t *hooks)
{
    s_hooks = *hooks;
}

static void finish(bool missed)
{
    if (!s_root) {
        return;
    }
    lv_timer_delete(s_blink);
    s_blink = NULL;
    lv_obj_delete(s_root);
    s_root = NULL;
    s_text = NULL;
    screen_power_hold(false);
    if (s_hooks.sound) {
        s_hooks.sound(false);
    }
    if (missed && s_hooks.missed) {
        s_hooks.missed(s_title);
    }
}

static void blink_cb(lv_timer_t *t)
{
    if (lv_tick_elaps(s_started) > TIMEOUT_MS) {
        finish(true);
        return;
    }
    s_phase = !s_phase;
    lv_obj_set_style_text_color(s_text, s_phase ? ui_pal.main : ui_pal.secondary, 0);
    lv_obj_set_style_bg_opa(s_root, s_phase ? LV_OPA_COVER : 225, 0);
    lv_obj_move_foreground(s_root);     /* stay above tool views opened meanwhile */
}

static void stop_cb(lv_event_t *e)
{
    finish(false);
}

static void snooze_cb(lv_event_t *e)
{
    void (*cb)(void) = s_on_snooze;
    finish(false);
    if (cb) {
        cb();
    }
}

static lv_obj_t *button(const char *label, int32_t w, int32_t y, lv_color_t color, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(s_root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, 72);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_border_width(b, 3, 0);
    lv_obj_set_style_border_color(b, color, 0);
    lv_obj_set_style_bg_color(b, color, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, 120, LV_STATE_PRESSED);
    lv_obj_set_scrollable(b, false);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_center(ui_theme_label(b, &font_hud_32, color, label));
    return b;
}

void alert_show(const char *title, const char *text, void (*on_snooze)(void))
{
    finish(false);
    strlcpy(s_title, title, sizeof(s_title));
    s_on_snooze = on_snooze;
    screen_power_wake();
    screen_power_hold(true);

    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_style_bg_color(s_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_root, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_scrollable(s_root, false);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);         /* nothing below reacts while it rings */
    lv_obj_set_gesture_bubble(s_root, false);

    lv_obj_t *t = ui_theme_label(s_root, &font_hud_32, ui_pal.secondary, title);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 70);
    s_text = ui_theme_label(s_root, &font_hud_clock_72, ui_pal.main, text);
    lv_obj_align(s_text, LV_ALIGN_CENTER, 0, -50);

    if (on_snooze) {
        button(TR("DRZEMKA", "SNOOZE"), 220, 50, ui_pal.secondary, snooze_cb);
        button("STOP", 220, 135, ui_pal.main, stop_cb);
    } else {
        button("STOP", 240, 80, ui_pal.main, stop_cb);
    }

    s_started = lv_tick_get();
    s_phase = false;
    s_blink = lv_timer_create(blink_cb, BLINK_MS, NULL);
    if (s_hooks.sound) {
        s_hooks.sound(true);
    }
}

bool alert_close(void)
{
    if (!s_root) {
        return false;
    }
    finish(false);
    return true;
}

bool alert_is_open(void)
{
    return s_root != NULL;
}
