/*
 * Watch face A: 24 h dial (noon at the top, midnight at the bottom) with the day/twilight ring,
 * concept from smartwatch_v0.2 restyled as HUD (vault 2.062).
 * The dial, numbers and sun ring live on the static background canvas, redrawn once a day.
 */
#include <stdio.h>
#include <time.h>
#include "face_sun24.h"
#include "ui_theme.h"
#include "quick_menu.h"
#include "notif_ui.h"
#include "sun_calc.h"
#include "time_service.h"
#include "settings_store.h"
#include "esp_log.h"

LV_IMAGE_DECLARE(img_needle_hour);
LV_IMAGE_DECLARE(img_needle_min);
LV_IMAGE_DECLARE(img_needle_sec);

#define RING_R_OUT      223     /* sun ring, inside the theme's outer ring (230) */
#define RING_WIDTH      22
#define TICK_R_OUT      196
#define NUM_RADIUS      166

static const char *TAG = "face_sun24";

static lv_obj_t *s_bg;
static lv_obj_t *s_hour, *s_min, *s_sec;
static lv_obj_t *s_time_label, *s_date_label, *s_sun_label;
static lv_timer_t *s_timer;
static lv_obj_t *s_badge;
static sun_times_t s_sun;
static int s_sun_yday = -1;

static const char *const WDAY_PL[] = {"ND", "PN", "WT", "ŚR", "CZ", "PT", "SB"};
static const char *const WDAY_EN[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
#define WDAY (ui_lang_en() ? WDAY_EN : WDAY_PL)

/* Dial angle for local minute-of-day: 0:00 at the bottom (90 deg in LVGL = 6 o'clock), clockwise */
static int32_t minute_to_lv_deg(int minute)
{
    return (minute / 4 + 90) % 360;
}

/* Is the sun above the given twilight level at this minute? */
static bool above(const sun_event_t *dawn, const sun_event_t *dusk, int minute)
{
    if (dawn->status == SUN_EV_ALWAYS_ABOVE) {
        return true;
    }
    if (dawn->status == SUN_EV_ALWAYS_BELOW || dusk->status != SUN_EV_OK) {
        return dusk->status == SUN_EV_ALWAYS_ABOVE;
    }
    if (dawn->minute <= dusk->minute) {
        return minute >= dawn->minute && minute < dusk->minute;
    }
    return minute >= dawn->minute || minute < dusk->minute;   /* interval wraps midnight */
}

/* 0 = night, 1 = astronomical, 2 = nautical, 3 = civil twilight, 4 = day */
static int phase_at(int minute)
{
    return above(&s_sun.astro_dawn, &s_sun.astro_dusk, minute) + above(&s_sun.naut_dawn, &s_sun.naut_dusk, minute) +
           above(&s_sun.civil_dawn, &s_sun.civil_dusk, minute) + above(&s_sun.rise, &s_sun.set, minute);
}

static lv_color_t phase_color(int phase)
{
    switch (phase) {
    case 0: return lv_color_mix(ui_pal.secondary, ui_pal.bg_bottom, 20);
    case 1: return lv_color_mix(ui_pal.secondary, ui_pal.bg_bottom, 70);
    case 2: return lv_color_mix(ui_pal.secondary, ui_pal.bg_bottom, 130);
    case 3: return lv_color_mix(ui_pal.secondary, ui_pal.bg_bottom, 210);
    default: return lv_color_mix(ui_pal.main, ui_pal.bg_bottom, 200);
    }
}

static void draw_sun_ring(lv_layer_t *layer)
{
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = (lv_point_t){UI_CENTER, UI_CENTER};
    arc.radius = RING_R_OUT;
    arc.width = RING_WIDTH;

    /* one sample per 4 minutes = 1 degree; merge runs of equal phase into single arcs */
    int run_start = 0;
    int run_phase = phase_at(0);
    for (int m = 4; m <= 1440; m += 4) {
        const int p = m < 1440 ? phase_at(m) : -1;
        if (p != run_phase) {
            arc.color = phase_color(run_phase);
            arc.start_angle = minute_to_lv_deg(run_start);
            arc.end_angle = minute_to_lv_deg(m % 1440);
            if (arc.end_angle == arc.start_angle) {
                arc.end_angle += 360;
            }
            lv_draw_arc(layer, &arc);
            run_start = m;
            run_phase = p;
        }
    }

    /* sunrise / sunset markers across the ring */
    const sun_event_t *marks[] = {&s_sun.rise, &s_sun.set};
    for (int i = 0; i < 2; i++) {
        if (marks[i]->status != SUN_EV_OK) {
            continue;
        }
        const float deg = marks[i]->minute / 4.0f + 180.0f;    /* ui_polar: 0 = top */
        lv_draw_line_dsc_t l;
        lv_draw_line_dsc_init(&l);
        const lv_point_t a = ui_polar(RING_R_OUT - RING_WIDTH - 4, deg);
        const lv_point_t b = ui_polar(RING_R_OUT + 3, deg);
        l.p1 = (lv_point_precise_t){a.x, a.y};
        l.p2 = (lv_point_precise_t){b.x, b.y};
        l.color = ui_pal.main;
        l.width = 3;
        lv_draw_line(layer, &l);
    }
}

static void draw_dial(lv_layer_t *layer, void *user)
{
    draw_sun_ring(layer);

    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    for (int q = 0; q < 96; q++) {                   /* every 15 min */
        const bool hour = (q % 4) == 0;
        const bool even = (q % 8) == 0;
        const float deg = q * 3.75f + 180.0f;
        const int len = even ? 16 : (hour ? 10 : 4);
        const lv_point_t a = ui_polar(TICK_R_OUT - len, deg);
        const lv_point_t b = ui_polar(TICK_R_OUT, deg);
        l.p1 = (lv_point_precise_t){a.x, a.y};
        l.p2 = (lv_point_precise_t){b.x, b.y};
        l.color = even ? ui_pal.main : ui_pal.secondary;
        l.opa = even ? LV_OPA_COVER : (hour ? 200 : 110);
        l.width = even ? 3 : (hour ? 2 : 1);
        lv_draw_line(layer, &l);
    }

    lv_draw_label_dsc_t t;
    lv_draw_label_dsc_init(&t);
    t.font = &font_hud_24;
    t.color = ui_pal.secondary;
    t.align = LV_TEXT_ALIGN_CENTER;
    char buf[4];
    for (int h = 0; h < 24; h += 2) {
        snprintf(buf, sizeof(buf), "%d", h == 0 ? 24 : h);
        t.text = buf;
        t.text_local = 1;
        const lv_point_t c = ui_polar(NUM_RADIUS, h * 15.0f + 180.0f);
        const lv_area_t area = {c.x - 20, c.y - 13, c.x + 20, c.y + 13};
        lv_draw_label(layer, &t, &area);
    }
}

static void update_sun(const struct tm *local, time_t now)
{
    const settings_t *cfg = settings_get();
    sun_calc(local->tm_year + 1900, local->tm_mon + 1, local->tm_mday, cfg->lat, cfg->lon,
             time_service_utc_offset_min(now), &s_sun);
    s_sun_yday = local->tm_yday;
    ui_theme_bg_redraw(s_bg, draw_dial, NULL);

    char rise[12] = "--:--", set[12] = "--:--";
    if (s_sun.rise.status == SUN_EV_OK) {
        snprintf(rise, sizeof(rise), "%02d:%02d", s_sun.rise.minute / 60, s_sun.rise.minute % 60);
    }
    if (s_sun.set.status == SUN_EV_OK) {
        snprintf(set, sizeof(set), "%02d:%02d", s_sun.set.minute / 60, s_sun.set.minute % 60);
    }
    lv_label_set_text_fmt(s_sun_label, TR("WSCH %s  ZACH %s", "RISE %s  SET %s"), rise, set);
    ESP_LOGI(TAG, "Słońce %04d-%02d-%02d: wschód %s, zachód %s, noc astro: %s", local->tm_year + 1900,
             local->tm_mon + 1, local->tm_mday, rise, set,
             s_sun.astro_dusk.status == SUN_EV_OK ? "tak" : "brak");
}

static void tick_cb(lv_timer_t *t)
{
    notif_ui_badge_update(s_badge);
    const time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);

    if (!time_service_is_valid()) {
        lv_label_set_text(s_time_label, "--:--");
        lv_label_set_text(s_date_label, TR("USTAW CZAS", "SET TIME"));
        return;
    }
    if (local.tm_yday != s_sun_yday) {      /* first run, midnight, or time was set */
        update_sun(&local, now);
    }

    /* needles point right at 0 deg; LVGL angles in 0.1 deg, clockwise */
    const int day_min = local.tm_hour * 60 + local.tm_min;
    lv_image_set_rotation(s_hour, (day_min * 10 / 4 + 900) % 3600);          /* 24 h hand, 0:00 down */
    lv_image_set_rotation(s_min, (local.tm_min * 60 + local.tm_sec + 2700) % 3600);
    lv_image_set_rotation(s_sec, (local.tm_sec * 60 + 2700) % 3600);

    lv_label_set_text_fmt(s_time_label, "%02d:%02d", local.tm_hour, local.tm_min);
    lv_label_set_text_fmt(s_date_label, "%s %02d.%02d", WDAY[local.tm_wday], local.tm_mday, local.tm_mon + 1);
}

static lv_obj_t *needle(lv_obj_t *parent, const lv_image_dsc_t *img, lv_color_t color)
{
    lv_obj_t *n = lv_image_create(parent);
    lv_image_set_src(n, img);
    const int32_t py = img->header.h / 2;
    lv_obj_set_pos(n, UI_CENTER, UI_CENTER - py);
    lv_image_set_pivot(n, 0, py);
    lv_obj_set_style_image_recolor(n, color, 0);
    lv_obj_set_style_image_recolor_opa(n, LV_OPA_COVER, 0);
    lv_obj_set_clickable(n, false);
    return n;
}

static void face_create(lv_obj_t *root)
{
    s_bg = ui_theme_bg_create(root, draw_dial, NULL);
    lv_obj_set_clickable(s_bg, true);   /* tap = quick menu; swipes still scroll the carousel */
    lv_obj_add_event_cb(s_bg, quick_menu_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);

    s_sun_label = ui_theme_label(root, &font_hud_18, ui_pal.main, "");
    lv_obj_align(s_sun_label, LV_ALIGN_CENTER, 0, -62);

    lv_obj_t *frame = ui_theme_frame(root, 150, 74);
    lv_obj_align(frame, LV_ALIGN_CENTER, 0, 72);
    s_time_label = ui_theme_label(frame, &font_hud_32, ui_pal.main, "--:--");
    lv_obj_align(s_time_label, LV_ALIGN_TOP_MID, 0, -4);
    s_date_label = ui_theme_label(frame, &font_hud_18, ui_pal.secondary, "");
    lv_obj_align(s_date_label, LV_ALIGN_BOTTOM_MID, 0, 0);

    s_hour = needle(root, &img_needle_hour, ui_pal.main);
    s_min = needle(root, &img_needle_min, ui_pal.main);
    s_sec = needle(root, &img_needle_sec, ui_pal.secondary);

    lv_obj_t *hub = lv_obj_create(root);
    lv_obj_remove_style_all(hub);
    lv_obj_set_size(hub, 12, 12);
    lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(hub, ui_pal.main, 0);
    lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(hub, ui_pal.ink, 0);
    lv_obj_set_style_border_width(hub, 2, 0);
    lv_obj_set_pos(hub, UI_CENTER - 6, UI_CENTER - 6);
    lv_obj_set_clickable(hub, false);

    s_badge = notif_ui_badge_create(root);
    lv_obj_align(s_badge, LV_ALIGN_CENTER, 0, -104);
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

static void face_show(void)
{
    tick_cb(s_timer);
    lv_timer_resume(s_timer);
}

static void face_hide(void)
{
    lv_timer_pause(s_timer);
}

static void face_destroy(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
    s_sun_yday = -1;
}

const app_t face_sun24_app = {
    .name = "Tarcza 24h",
    .on_create = face_create,
    .on_show = face_show,
    .on_hide = face_hide,
    .on_destroy = face_destroy,
};
