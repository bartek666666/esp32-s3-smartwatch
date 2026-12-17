#include "tool_view.h"
#include "ui_theme.h"

#define LIST_W      340
#define LIST_H      290
#define LIST_Y      12          /* offset of the list centre from the screen centre */

static lv_obj_t *s_root;
static lv_obj_t *s_status;
static tool_view_close_cb_t s_on_close;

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

lv_obj_t *tool_view_open(const char *title, tool_view_close_cb_t on_close)
{
    tool_view_close();
    s_on_close = on_close;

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

    lv_obj_t *list = lv_obj_create(s_root);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, LIST_W, LIST_H);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, LIST_Y);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scroll_elastic(list, false);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_gesture_bubble(list, true);          /* swipe right on the list still closes */

    lv_obj_t *x = ui_theme_label(s_root, &font_hud_24, ui_pal.main, LV_SYMBOL_CLOSE);
    lv_obj_set_clickable(x, true);
    lv_obj_set_ext_click_area(x, 20);
    lv_obj_align(x, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_add_event_cb(x, close_cb, LV_EVENT_CLICKED, NULL);
    return list;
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
    lv_obj_delete(s_root);
    s_root = NULL;
    s_status = NULL;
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
