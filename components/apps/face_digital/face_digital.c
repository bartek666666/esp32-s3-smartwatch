/*
 * Watch face B: the phone's TIME card (hud-wallpaper HudRenderer.mainCard) laid out on a circle.
 * Static parts (hazard stripe, dim seconds scale) live on the background canvas; the lit seconds
 * scale is 60 small line objects so a tick redraws only its own few pixels.
 */
#include <math.h>
#include <stdio.h>
#include <time.h>
#include "face_digital.h"
#include "ui_theme.h"
#include "quick_menu.h"
#include "notif_ui.h"
#include "sun_calc.h"
#include "time_service.h"
#include "settings_store.h"
#include "board_battery.h"
#include "alarms.h"
#include "steps.h"

#define SCALE_R_OUT     212
#define SCALE_R_IN      200
#define SCALE_R_IN_5    192     /* every 5th tick is longer */
#define STRIPE_Y        80
#define STRIPE_H        18
#define STRIPE_STEP     23
#define STRIPE_W        12
#define STRIPE_R        195     /* stripes stay inside this circle */
#define BAT_BAR_W       120
#define BAT_LOW         15      /* % - blinking warning below */
#define BAT_USB_MV      4350    /* above a charged LiPo = no battery, running from USB */
#define BAT_PERIOD      5       /* seconds between battery reads */

static lv_obj_t *s_alarm, *s_hhmm, *s_sec, *s_week, *s_date, *s_sun_label, *s_bat_label, *s_bat_fill, *s_warn;
static lv_obj_t *s_tick[60];
static lv_point_precise_t s_tick_pts[60][2];
static lv_timer_t *s_timer;
static lv_obj_t *s_badge;
static int s_lit = -1;          /* last lit second, -1 = none */
static int s_sun_yday = -1;
static uint32_t s_ticks;
static bool s_bat_low;

static const char *const WDAY_PL[] = {"ND", "PN", "WT", "ŚR", "CZ", "PT", "SB"};
static const char *const WDAY_EN[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
#define WDAY (ui_lang_en() ? WDAY_EN : WDAY_PL)

static void draw_static(lv_layer_t *layer, void *user)
{
    /* hazard stripe: CORAL parallelograms (two triangles each), only those fully inside the circle */
    lv_draw_triangle_dsc_t tri;
    lv_draw_triangle_dsc_init(&tri);
    tri.color = ui_pal.main;
    tri.opa = 230;
    const int dy = UI_CENTER - STRIPE_Y - STRIPE_H;
    const int half = (int)sqrtf((float)(STRIPE_R * STRIPE_R - dy * dy));
    const int slant = STRIPE_H * 6 / 10;
    for (int x = UI_CENTER - half; x + slant + STRIPE_W <= UI_CENTER + half; x += STRIPE_STEP) {
        const int y0 = STRIPE_Y, y1 = STRIPE_Y + STRIPE_H;
        tri.p[0] = (lv_point_precise_t){x, y1};
        tri.p[1] = (lv_point_precise_t){x + slant, y0};
        tri.p[2] = (lv_point_precise_t){x + slant + STRIPE_W, y0};
        lv_draw_triangle(layer, &tri);
        tri.p[1] = (lv_point_precise_t){x + slant + STRIPE_W, y0};
        tri.p[2] = (lv_point_precise_t){x + STRIPE_W, y1};
        lv_draw_triangle(layer, &tri);
    }

    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = ui_pal.main;
    l.width = 2;
    l.p1 = (lv_point_precise_t){UI_CENTER - half, STRIPE_Y + STRIPE_H + 6};
    l.p2 = (lv_point_precise_t){UI_CENTER + half, STRIPE_Y + STRIPE_H + 6};
    lv_draw_line(layer, &l);

    /* dim seconds scale */
    l.color = ui_pal.secondary;
    for (int s = 0; s < 60; s++) {
        const bool five = (s % 5) == 0;
        const lv_point_t a = ui_polar(five ? SCALE_R_IN_5 : SCALE_R_IN, s * 6.0f);
        const lv_point_t b = ui_polar(SCALE_R_OUT, s * 6.0f);
        l.p1 = (lv_point_precise_t){a.x, a.y};
        l.p2 = (lv_point_precise_t){b.x, b.y};
        l.opa = five ? 140 : 60;
        l.width = five ? 3 : 2;
        lv_draw_line(layer, &l);
    }
}

/* Lit tick: object covers only its own bounding box, points are relative to it */
static lv_obj_t *tick_create(lv_obj_t *root, int s)
{
    const bool five = (s % 5) == 0;
    const lv_point_t a = ui_polar(five ? SCALE_R_IN_5 : SCALE_R_IN, s * 6.0f);
    const lv_point_t b = ui_polar(SCALE_R_OUT, s * 6.0f);
    const int32_t x0 = LV_MIN(a.x, b.x) - 2, y0 = LV_MIN(a.y, b.y) - 2;
    s_tick_pts[s][0] = (lv_point_precise_t){a.x - x0, a.y - y0};
    s_tick_pts[s][1] = (lv_point_precise_t){b.x - x0, b.y - y0};

    lv_obj_t *t = lv_line_create(root);
    lv_line_set_points(t, s_tick_pts[s], 2);
    lv_obj_set_pos(t, x0, y0);
    lv_obj_set_style_line_color(t, five ? ui_pal.main : ui_pal.secondary, 0);
    lv_obj_set_style_line_width(t, five ? 3 : 2, 0);
    lv_obj_set_clickable(t, false);
    lv_obj_set_hidden(t, true);
    return t;
}

static void set_seconds(int sec)
{
    if (sec < s_lit) {                       /* new minute (or time set backwards) */
        for (int i = 0; i <= s_lit; i++) {
            lv_obj_set_hidden(s_tick[i], true);
        }
        s_lit = -1;
    }
    for (int i = s_lit + 1; i <= sec; i++) {
        lv_obj_set_hidden(s_tick[i], false);
    }
    s_lit = sec;
}

static void update_sun(const struct tm *local, time_t now)
{
    const settings_t *cfg = settings_get();
    sun_times_t sun;
    sun_calc(local->tm_year + 1900, local->tm_mon + 1, local->tm_mday, cfg->lat, cfg->lon,
             time_service_utc_offset_min(now), &sun);
    s_sun_yday = local->tm_yday;

    char rise[12] = "--:--", set[12] = "--:--";
    if (sun.rise.status == SUN_EV_OK) {
        snprintf(rise, sizeof(rise), "%02d:%02d", sun.rise.minute / 60, sun.rise.minute % 60);
    }
    if (sun.set.status == SUN_EV_OK) {
        snprintf(set, sizeof(set), "%02d:%02d", sun.set.minute / 60, sun.set.minute % 60);
    }
    lv_label_set_text_fmt(s_sun_label, TR("WSCH %s · ZACH %s", "RISE %s · SET %s"), rise, set);
}

static void update_battery(void)
{
    const uint32_t mv = board_battery_mv();
    if (mv > BAT_USB_MV) {
        lv_label_set_text(s_bat_label, TR("ZASILANIE USB", "USB POWER"));
        lv_obj_set_width(s_bat_fill, BAT_BAR_W - 4);
        s_bat_low = false;
        return;
    }
    const uint8_t pct = board_battery_percent(mv);
    lv_label_set_text_fmt(s_bat_label, "BAT %u%%", pct);
    lv_obj_set_width(s_bat_fill, LV_MAX(1, (BAT_BAR_W - 4) * pct / 100));
    s_bat_low = pct < BAT_LOW;
    lv_obj_set_style_bg_color(s_bat_fill, s_bat_low ? ui_pal.main : ui_pal.secondary, 0);
}

static void tick_cb(lv_timer_t *t)
{
    notif_ui_badge_update(s_badge);
    if (s_ticks++ % BAT_PERIOD == 0) {
        update_battery();
    }
    lv_obj_set_hidden(s_warn, !s_bat_low || (s_ticks & 1));

    if (!time_service_is_valid()) {
        lv_label_set_text(s_hhmm, "--:--");
        lv_label_set_text(s_sec, "");
        lv_label_set_text(s_date, TR("USTAW CZAS", "SET TIME"));
        set_seconds(0);
        return;
    }
    const time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    if (local.tm_yday != s_sun_yday) {
        update_sun(&local, now);
    }

    lv_label_set_text_fmt(s_hhmm, "%02d:%02d", local.tm_hour, local.tm_min);
    time_t next;
    if (alarms_next(now, &next) && next - now < 24 * 3600) {
        struct tm at;
        localtime_r(&next, &at);
        lv_label_set_text_fmt(s_alarm, TR("KROKI %lu   " LV_SYMBOL_BELL " %02d:%02d", "STEPS %lu   " LV_SYMBOL_BELL " %02d:%02d"), (unsigned long)steps_today(),
                              at.tm_hour, at.tm_min);
    } else {
        lv_label_set_text_fmt(s_alarm, TR("KROKI %lu", "STEPS %lu"), (unsigned long)steps_today());
    }
    lv_label_set_text_fmt(s_sec, ":%02d", local.tm_sec);
    lv_label_set_text_fmt(s_date, "%s %02d.%02d.%04d", WDAY[local.tm_wday], local.tm_mday, local.tm_mon + 1,
                          local.tm_year + 1900);
    char week[12];
    strftime(week, sizeof(week), TR("TYDZ %V", "WEEK %V"), &local);
    lv_label_set_text(s_week, week);
    set_seconds(local.tm_sec);
}

static void face_create(lv_obj_t *root)
{
    lv_obj_t *bg = ui_theme_bg_create(root, draw_static, NULL);
    lv_obj_set_clickable(bg, true);     /* tap = quick menu; swipes still scroll the carousel */
    lv_obj_add_event_cb(bg, quick_menu_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    for (int s = 0; s < 60; s++) {
        s_tick[s] = tick_create(root, s);
    }

    s_alarm = ui_theme_label(root, &font_hud_18, ui_pal.secondary, "");      /* steps + alarm within 24 h */
    lv_obj_align(s_alarm, LV_ALIGN_TOP_MID, 0, 50);          /* above the hazard stripe */
    lv_obj_t *title = ui_theme_label(root, &font_hud_24, ui_pal.main, "// TIME");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 108, 112);
    s_week = ui_theme_label(root, &font_hud_24, ui_pal.main, "");
    lv_obj_align(s_week, LV_ALIGN_TOP_RIGHT, -108, 112);

    /* HH:MM + :SS on one baseline */
    lv_obj_t *row = lv_obj_create(root);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, 4, 0);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 140);
    lv_obj_set_clickable(row, false);
    lv_obj_set_scrollable(row, false);
    s_hhmm = ui_theme_label(row, &font_hud_clock_72, ui_pal.main, "--:--");
    s_sec = ui_theme_label(row, &font_hud_32, ui_pal.secondary, "");
    lv_obj_set_style_pad_bottom(s_sec, 10, 0);

    /* filled bar with the date, like TODAY on the phone */
    lv_obj_t *bar = lv_obj_create(root);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 270, 32);
    lv_obj_set_style_bg_color(bar, ui_pal.main, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 232);
    lv_obj_set_clickable(bar, false);
    s_date = ui_theme_label(bar, &font_hud_24, ui_pal.ink, "");
    lv_obj_center(s_date);

    s_sun_label = ui_theme_label(root, &font_hud_18, ui_pal.secondary, "");
    lv_obj_align(s_sun_label, LV_ALIGN_TOP_MID, 0, 278);

    /* battery: label + framed bar + blinking warning */
    s_bat_label = ui_theme_label(root, &font_hud_18, ui_pal.main, "BAT --");
    lv_obj_align(s_bat_label, LV_ALIGN_TOP_MID, 0, 312);
    lv_obj_t *frame = lv_obj_create(root);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, BAT_BAR_W, 12);
    lv_obj_set_style_border_color(frame, ui_pal.main, 0);
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_style_pad_all(frame, 2, 0);
    lv_obj_align(frame, LV_ALIGN_TOP_MID, 0, 340);
    lv_obj_set_clickable(frame, false);
    lv_obj_set_scrollable(frame, false);
    s_bat_fill = lv_obj_create(frame);
    lv_obj_remove_style_all(s_bat_fill);
    lv_obj_set_size(s_bat_fill, 1, LV_PCT(100));
    lv_obj_set_style_bg_color(s_bat_fill, ui_pal.secondary, 0);
    lv_obj_set_style_bg_opa(s_bat_fill, LV_OPA_COVER, 0);
    lv_obj_set_clickable(s_bat_fill, false);
    s_warn = ui_theme_label(root, &lv_font_montserrat_24, ui_pal.main, LV_SYMBOL_WARNING);
    lv_obj_align_to(s_warn, frame, LV_ALIGN_OUT_RIGHT_MID, 10, 0);
    lv_obj_set_hidden(s_warn, true);

    s_badge = notif_ui_badge_create(root);
    lv_obj_align(s_badge, LV_ALIGN_TOP_MID, 0, 366);
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

static void face_show(void)
{
    s_ticks = 0;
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
    s_lit = -1;
    s_sun_yday = -1;
    s_bat_low = false;
}

const app_t face_digital_app = {
    .name = "Tarcza cyfrowa",
    .on_create = face_create,
    .on_show = face_show,
    .on_hide = face_hide,
    .on_destroy = face_destroy,
};
