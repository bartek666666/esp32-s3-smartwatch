#include "tool_view.h"
#include "ui_theme.h"
#include "screen_power.h"

#define LIST_W      340
#define LIST_H      290
#define LIST_Y      12          /* offset of the list centre from the screen centre */
#define TOAST_MS    3000
#define CUSTOM_W    360         /* content area of a custom view */
#define CUSTOM_H    290
#define ACTION_W    84
#define ACTION_H    40
#define ACTION_X    96          /* action buttons left / right of the ✕ */
#define ACTION_Y    (-26)

static lv_obj_t *s_root;
static lv_obj_t *s_status;
static tool_view_close_cb_t s_on_close;
static int s_action_cnt;
static lv_obj_t *s_toast;
static lv_timer_t *s_toast_timer;

static void toast_hide(void)
{
    if (s_toast_timer) {
        lv_timer_delete(s_toast_timer);
        s_toast_timer = NULL;
    }
    if (s_toast) {
        lv_obj_delete(s_toast);
        s_toast = NULL;
    }
}

static void toast_timer_cb(lv_timer_t *t)
{
    s_toast_timer = NULL;           /* one-shot: LVGL deletes it after this call */
    toast_hide();
}

static void toast_click_cb(lv_event_t *e)
{
    toast_hide();
}

void tool_view_toast(const char *text, tool_toast_t kind)
{
    if (!s_root) {
        return;
    }
    toast_hide();
    const lv_color_t color = kind == TOOL_TOAST_ERR ? ui_pal.main : ui_pal.secondary;
    s_toast = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_toast);
    lv_obj_set_size(s_toast, 300, LV_SIZE_CONTENT);
    lv_obj_center(s_toast);
    lv_obj_set_style_pad_all(s_toast, 16, 0);
    lv_obj_set_style_bg_color(s_toast, ui_pal.bg_bottom, 0);
    lv_obj_set_style_bg_opa(s_toast, 240, 0);
    lv_obj_set_style_border_width(s_toast, 3, 0);
    lv_obj_set_style_border_color(s_toast, color, 0);
    lv_obj_set_style_radius(s_toast, 8, 0);
    lv_obj_set_scrollable(s_toast, false);
    lv_obj_add_event_cb(s_toast, toast_click_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *l = ui_theme_label(s_toast, &font_hud_24, color, "");
    lv_label_set_text_fmt(l, "%s %s", kind == TOOL_TOAST_OK ? LV_SYMBOL_OK : kind == TOOL_TOAST_ERR ? LV_SYMBOL_CLOSE
                          : LV_SYMBOL_REFRESH, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);

    if (kind != TOOL_TOAST_BUSY) {
        s_toast_timer = lv_timer_create(toast_timer_cb, TOAST_MS, NULL);
        lv_timer_set_repeat_count(s_toast_timer, 1);
    }
}

static void gesture_cb(lv_event_t *e)
{
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) {
        tool_view_close();
    }
}

static void close_cb(lv_event_t *e)
{
    tool_view_close();
}

static lv_obj_t *open_view(const char *title, tool_view_close_cb_t on_close, bool with_list)
{
    tool_view_close();
    s_on_close = on_close;
    s_action_cnt = 0;

    screen_power_hold(true);
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_scrollable(s_root, false);
    lv_obj_set_gesture_bubble(s_root, false);       /* swipes must not reach the carousel / panel */
    lv_obj_add_event_cb(s_root, gesture_cb, LV_EVENT_GESTURE, NULL);
    ui_theme_bg_create(s_root, NULL, NULL);

    lv_obj_t *t = ui_theme_label(s_root, &font_hud_24, ui_pal.main, "");
    lv_label_set_text_fmt(t, "// %s", title);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    s_status = ui_theme_label(s_root, &font_hud_18, ui_pal.secondary, "");
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, 64);

    lv_obj_t *content = lv_obj_create(s_root);
    lv_obj_remove_style_all(content);
    lv_obj_set_gesture_bubble(content, true);       /* swipe right on the content still closes */
    if (with_list) {
        lv_obj_set_size(content, LIST_W, LIST_H);
        lv_obj_align(content, LV_ALIGN_CENTER, 0, LIST_Y);
        lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(content, 6, 0);
        lv_obj_set_scroll_dir(content, LV_DIR_VER);
        lv_obj_set_scroll_elastic(content, false);
        lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_OFF);
    } else {
        lv_obj_set_size(content, CUSTOM_W, CUSTOM_H);
        lv_obj_align(content, LV_ALIGN_CENTER, 0, LIST_Y);
        lv_obj_set_scrollable(content, false);
    }

    lv_obj_t *x = ui_theme_label(s_root, &font_hud_24, ui_pal.main, LV_SYMBOL_CLOSE);
    lv_obj_set_clickable(x, true);
    lv_obj_set_ext_click_area(x, 20);
    lv_obj_align(x, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_add_event_cb(x, close_cb, LV_EVENT_CLICKED, NULL);
    return content;
}

lv_obj_t *tool_view_open(const char *title, tool_view_close_cb_t on_close)
{
    return open_view(title, on_close, true);
}

lv_obj_t *tool_view_open_custom(const char *title, tool_view_close_cb_t on_close)
{
    return open_view(title, on_close, false);
}

static void action_cb(lv_event_t *e)
{
    tool_view_action_cb_t cb = (tool_view_action_cb_t)lv_event_get_user_data(e);
    cb();
}

lv_obj_t *tool_view_add_action(const char *label, tool_view_action_cb_t cb)
{
    if (!s_root || s_action_cnt >= 2) {
        return NULL;
    }
    lv_obj_t *b = lv_obj_create(s_root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, ACTION_W, ACTION_H);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, s_action_cnt == 0 ? -ACTION_X : ACTION_X, ACTION_Y);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, ui_pal.secondary, 0);
    lv_obj_set_style_bg_color(b, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, 120, LV_STATE_PRESSED);
    lv_obj_set_scrollable(b, false);
    lv_obj_add_event_cb(b, action_cb, LV_EVENT_CLICKED, (void *)cb);
    lv_obj_t *l = ui_theme_label(b, &font_hud_18, ui_pal.secondary, label);
    lv_obj_center(l);
    s_action_cnt++;
    return b;
}

void tool_view_set_status(const char *text)
{
    if (s_status) {
        lv_label_set_text(s_status, text);
    }
}

bool tool_view_close(void)
{
    if (!s_root) {
        return false;
    }
    toast_hide();
    lv_obj_delete(s_root);
    s_root = NULL;
    s_status = NULL;
    screen_power_hold(false);
    tool_view_close_cb_t cb = s_on_close;
    s_on_close = NULL;
    if (cb) {
        cb();
    }
    return true;
}

bool tool_view_is_open(void)
{
    return s_root != NULL;
}
