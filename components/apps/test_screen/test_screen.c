/*
 * Stage 1 test screen - checks exactly what broke the previous LVGL 9 attempt:
 * orientation (sw rotate), RGB565 byte swap, RGB565A8 image with alpha + rotation,
 * wide arcs and touch coordinates. FPS/CPU comes from the LVGL perf monitor.
 */
#include "test_screen.h"

LV_IMAGE_DECLARE(img_test_needle);

#define CENTER          233
#define NEEDLE_PIVOT_X  0
#define NEEDLE_PIVOT_Y  4   /* v0.2 hour needle 78x8, pivot as in v0.2 (0,4) */

static lv_obj_t *s_needle;
static lv_obj_t *s_touch_label;
static lv_obj_t *s_touch_dot;
static lv_timer_t *s_timer;
static int32_t s_angle;

static void tick_cb(lv_timer_t *t)
{
    s_angle = (s_angle + 60) % 3600;   /* 6 deg per second, 0.1 deg units */
    lv_image_set_rotation(s_needle, s_angle);
}

static void touch_cb(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_label_set_text_fmt(s_touch_label, "x:%d y:%d", (int)p.x, (int)p.y);
    lv_obj_set_pos(s_touch_dot, p.x - 10, p.y - 10);
    lv_obj_set_hidden(s_touch_dot, false);
}

static lv_obj_t *color_box(lv_obj_t *parent, uint32_t color, int32_t x)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 60, 40);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(color), 0);
    lv_obj_align(box, LV_ALIGN_CENTER, x, -110);
    lv_obj_set_clickable(box, false);
    return box;
}

static void test_enter(lv_obj_t *root)
{
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_clickable(root, true);
    lv_obj_add_event_cb(root, touch_cb, LV_EVENT_PRESSING, NULL);

    /* Orientation */
    lv_obj_t *top = lv_label_create(root);
    lv_label_set_text(top, LV_SYMBOL_UP " GORA");
    lv_obj_set_style_text_font(top, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(top, lv_color_white(), 0);
    lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 30);

    /* Byte swap: must be red / green / blue left to right */
    color_box(root, 0xFF0000, -70);
    color_box(root, 0x00FF00, 0);
    color_box(root, 0x0000FF, 70);

    /* Wide arc like the twilight arcs (60 px) */
    lv_obj_t *arc = lv_arc_create(root);
    lv_obj_set_size(arc, 440, 440);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 200, 340);
    lv_obj_set_style_arc_width(arc, 60, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 60, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x101830), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x3080FF), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);

    /* RGB565A8 needle, rotated around the screen center */
    s_needle = lv_image_create(root);
    lv_image_set_src(s_needle, &img_test_needle);
    lv_obj_set_pos(s_needle, CENTER - NEEDLE_PIVOT_X, CENTER - NEEDLE_PIVOT_Y);
    lv_image_set_pivot(s_needle, NEEDLE_PIVOT_X, NEEDLE_PIVOT_Y);
    lv_obj_set_clickable(s_needle, false);

    /* Touch */
    s_touch_label = lv_label_create(root);
    lv_label_set_text(s_touch_label, "dotknij ekranu");
    lv_obj_set_style_text_font(s_touch_label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_touch_label, lv_color_hex(0xFFFF00), 0);
    lv_obj_align(s_touch_label, LV_ALIGN_CENTER, 0, 70);

    s_touch_dot = lv_obj_create(root);
    lv_obj_remove_style_all(s_touch_dot);
    lv_obj_set_size(s_touch_dot, 20, 20);
    lv_obj_set_style_radius(s_touch_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_touch_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_touch_dot, lv_color_hex(0xFF00FF), 0);
    lv_obj_set_hidden(s_touch_dot, true);
    lv_obj_set_clickable(s_touch_dot, false);

    s_angle = 0;
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
}

static void test_exit(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

const app_t test_screen_app = {
    .name = "Test LVGL 9",
    .on_enter = test_enter,
    .on_exit = test_exit,
};
