/*
 * Stage 1 test screen - checks exactly what broke the previous LVGL 9 attempt:
 * orientation (sw rotate), RGB565 byte swap, RGB565A8 image with alpha + rotation,
 * wide arcs and touch coordinates. FPS/CPU comes from the LVGL perf monitor.
 * Stage 2: time from time_service (needle = real seconds) and accelerometer.
 */
#include <time.h>
#include "test_screen.h"
#include "time_service.h"
#include "qmi8658.h"

#define ONE_G           9.807f

LV_IMAGE_DECLARE(img_test_needle);

#define CENTER          233
#define NEEDLE_PIVOT_X  0
#define NEEDLE_PIVOT_Y  4   /* v0.2 hour needle 78x8, pivot as in v0.2 (0,4) */

static lv_obj_t *s_needle;
static lv_obj_t *s_touch_label;
static lv_obj_t *s_touch_dot;
static lv_obj_t *s_time_label;
static lv_obj_t *s_date_label;
static lv_obj_t *s_acc_label;
static lv_timer_t *s_timer;

static void tick_cb(lv_timer_t *t)
{
    const time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);

    /* needle points right at 0 deg; 12 o'clock = -90 deg; 0.1 deg units */
    lv_image_set_rotation(s_needle, local.tm_sec * 60 - 900);

    if (time_service_is_valid()) {
        lv_label_set_text_fmt(s_time_label, "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
        lv_label_set_text_fmt(s_date_label, "%02d.%02d.%04d", local.tm_mday, local.tm_mon + 1, local.tm_year + 1900);
    } else {
        lv_label_set_text(s_time_label, "--:--:--");
        lv_label_set_text(s_date_label, "ustaw: time set");
    }

    if (qmi8658_is_ready()) {
        float acc[3], gyro[3];
        qmi8658_read_xyz(acc, gyro);
        lv_label_set_text_fmt(s_acc_label, "acc %.2f %.2f %.2f g", acc[0] / ONE_G, acc[1] / ONE_G, acc[2] / ONE_G);
    } else {
        lv_label_set_text(s_acc_label, "IMU: kalibracja...");
    }
}

static lv_obj_t *text_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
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

static void test_create(lv_obj_t *root)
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
    lv_obj_align(s_touch_label, LV_ALIGN_CENTER, 0, 150);

    s_touch_dot = lv_obj_create(root);
    lv_obj_remove_style_all(s_touch_dot);
    lv_obj_set_size(s_touch_dot, 20, 20);
    lv_obj_set_style_radius(s_touch_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_touch_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_touch_dot, lv_color_hex(0xFF00FF), 0);
    lv_obj_set_hidden(s_touch_dot, true);
    lv_obj_set_clickable(s_touch_dot, false);

    s_time_label = text_label(root, &lv_font_montserrat_24, 0xFFFFFF, 50);
    s_date_label = text_label(root, &lv_font_montserrat_16, 0xAAAAAA, 80);
    s_acc_label = text_label(root, &lv_font_montserrat_16, 0x00FFFF, 110);

    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

static void test_show(void)
{
    tick_cb(s_timer);
    lv_timer_resume(s_timer);
}

static void test_hide(void)
{
    lv_timer_pause(s_timer);
}

const app_t test_screen_app = {
    .name = "Test LVGL 9",
    .on_create = test_create,
    .on_show = test_show,
    .on_hide = test_hide,
};
