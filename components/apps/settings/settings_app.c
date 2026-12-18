/*
 * Settings page: vertical list, rows snap to the screen center.
 * Every change goes through settings_update() (persisted by the settings_store worker) or
 * time_service_set_utc(); time edits always start from the CURRENT local time (v0.2 bug: stale copy).
 */
#include <stdio.h>
#include <time.h>
#include "settings_app.h"
#include "settings_store.h"
#include "time_service.h"
#include "ui_theme.h"
#include "tool_view.h"

#define ROW_W       300
#define ROW_H       64
#define BTN_SIZE    48

typedef enum {
    F_HOUR, F_MIN, F_DAY, F_MON, F_YEAR, F_LAT, F_LON,
} field_t;

static lv_obj_t *s_time_vals[5];    /* F_HOUR..F_YEAR value labels, refreshed every second */
static lv_obj_t *s_loc_vals[2];
static lv_timer_t *s_timer;

/* ---------- helpers ---------- */

static lv_obj_t *row_create(lv_obj_t *list, const char *title)
{
    lv_obj_t *row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, ROW_H);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, ui_pal.main, 0);
    lv_obj_set_style_border_opa(row, 90, 0);
    lv_obj_set_scrollable(row, false);
    lv_obj_t *t = ui_theme_label(row, &font_hud_18, ui_pal.main, title);
    lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 2);
    return row;
}

static lv_obj_t *value_label(lv_obj_t *row)
{
    lv_obj_t *v = ui_theme_label(row, &font_hud_24, ui_pal.secondary, "");
    lv_obj_align(v, LV_ALIGN_BOTTOM_LEFT, 0, -4);
    return v;
}

static lv_obj_t *hud_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, BTN_SIZE, BTN_SIZE);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, ui_pal.main, 0);
    lv_obj_set_style_bg_color(b, ui_pal.main, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_t *l = ui_theme_label(b, &font_hud_24, ui_pal.secondary, text);
    lv_obj_set_style_text_color(l, ui_pal.ink, LV_STATE_PRESSED);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, user);
    lv_obj_add_event_cb(b, cb, LV_EVENT_LONG_PRESSED_REPEAT, user);
    return b;
}

static int days_in_month(int year, int mon /* 0..11 */)
{
    static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return d[mon] + (mon == 1 && leap);
}

/* ---------- time & location steppers ---------- */

static void refresh_time(void)
{
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    const bool ok = time_service_is_valid();
    lv_label_set_text_fmt(s_time_vals[F_HOUR], ok ? "%02d" : "--", t.tm_hour);
    lv_label_set_text_fmt(s_time_vals[F_MIN], ok ? "%02d" : "--", t.tm_min);
    lv_label_set_text_fmt(s_time_vals[F_DAY], ok ? "%02d" : "--", t.tm_mday);
    lv_label_set_text_fmt(s_time_vals[F_MON], ok ? "%02d" : "--", t.tm_mon + 1);
    lv_label_set_text_fmt(s_time_vals[F_YEAR], ok ? "%04d" : "----", t.tm_year + 1900);
}

static void refresh_loc(void)
{
    const settings_t *s = settings_get();
    lv_label_set_text_fmt(s_loc_vals[0], "%.1f°", s->lat);
    lv_label_set_text_fmt(s_loc_vals[1], "%.1f°", s->lon);
}

static void step_time(field_t f, int dir)
{
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    switch (f) {
    case F_HOUR: t.tm_hour = (t.tm_hour + dir + 24) % 24; break;
    case F_MIN:  t.tm_min = (t.tm_min + dir + 60) % 60; t.tm_sec = 0; break;
    case F_DAY:  t.tm_mday = (t.tm_mday - 1 + dir + days_in_month(t.tm_year + 1900, t.tm_mon)) %
                             days_in_month(t.tm_year + 1900, t.tm_mon) + 1; break;
    case F_MON:  t.tm_mon = (t.tm_mon + dir + 12) % 12; break;
    case F_YEAR: t.tm_year = t.tm_year + dir < 100 ? 199 : (t.tm_year + dir > 199 ? 100 : t.tm_year + dir); break;
    default: return;
    }
    const int dim = days_in_month(t.tm_year + 1900, t.tm_mon);
    if (t.tm_mday > dim) {
        t.tm_mday = dim;        /* 31.01 -> month+ = 28/29.02, not 03.03 */
    }
    t.tm_isdst = -1;
    time_service_set_utc(mktime(&t));
    refresh_time();
}

typedef struct {
    field_t field;
    float delta;
} loc_step_t;

static void loc_apply(settings_t *s, void *ctx)
{
    const loc_step_t *st = ctx;
    if (st->field == F_LAT) {
        s->lat = s->lat + st->delta > 90.0f ? 90.0f : (s->lat + st->delta < -90.0f ? -90.0f : s->lat + st->delta);
    } else {
        s->lon += st->delta;
        if (s->lon > 180.0f) s->lon -= 360.0f;
        if (s->lon < -180.0f) s->lon += 360.0f;
    }
}

static void stepper_cb(lv_event_t *e)
{
    const intptr_t code = (intptr_t)lv_event_get_user_data(e);   /* field * 2 + (dir > 0) */
    const field_t f = code / 2;
    const int dir = (code % 2) ? 1 : -1;
    if (f == F_LAT || f == F_LON) {
        const loc_step_t st = {f, dir * 0.1f};
        settings_update(loc_apply, (void *)&st);
        refresh_loc();
    } else {
        step_time(f, dir);
    }
}

static lv_obj_t *stepper_row(lv_obj_t *list, const char *title, field_t f)
{
    lv_obj_t *row = row_create(list, title);
    lv_obj_t *v = value_label(row);
    lv_obj_t *minus = hud_button(row, "-", stepper_cb, (void *)(intptr_t)(f * 2));
    lv_obj_align(minus, LV_ALIGN_RIGHT_MID, -BTN_SIZE - 10, 0);
    lv_obj_t *plus = hud_button(row, "+", stepper_cb, (void *)(intptr_t)(f * 2 + 1));
    lv_obj_align(plus, LV_ALIGN_RIGHT_MID, 0, 0);
    return v;
}

/* ---------- tap-to-cycle rows ---------- */

typedef enum {
    T_LANG, T_AIRPLANE, T_FACE, T_NIGHT, T_TIMEOUT, T_RAISE, T_AOD, T_BOOT_LONG, T_BOOT_DOUBLE, T_COLOR_MAIN, T_COLOR_SEC, T_COLOR_RESET, T_CNT
} toggle_t;

static lv_obj_t *s_toggle_vals[T_CNT];
static const uint8_t TIMEOUTS[] = {15, 30, 60, 0};
static const char *const *s_boot_names;
static int s_boot_cnt;

void settings_app_set_boot_actions(const char *const *names, int count)
{
    s_boot_names = names;
    s_boot_cnt = count;
}

static const char *boot_name(uint8_t i)
{
    return i < s_boot_cnt ? s_boot_names[i] : "-";
}

static int preset_index(uint32_t c)
{
    for (int i = 0; i < 16; i++) {
        if (ui_color_presets[i] == c) {
            return i;
        }
    }
    return -1;
}

static void refresh_toggles(void)
{
    const settings_t *s = settings_get();
    lv_label_set_text(s_toggle_vals[T_FACE], s->face == SETTINGS_FACE_DIGITAL ? TR("CYFROWA", "DIGITAL") : TR("24H SŁOŃCE", "24H SUN"));
    lv_label_set_text(s_toggle_vals[T_NIGHT], s->night ? TR("WŁ.", "ON") : TR("WYŁ.", "OFF"));
    if (s->screen_timeout) {
        lv_label_set_text_fmt(s_toggle_vals[T_TIMEOUT], "%u S", s->screen_timeout);
    } else {
        lv_label_set_text(s_toggle_vals[T_TIMEOUT], TR("NIGDY", "NEVER"));
    }
    lv_label_set_text(s_toggle_vals[T_LANG], s->lang ? "ENGLISH" : "POLSKI");
    lv_label_set_text(s_toggle_vals[T_AIRPLANE], s->airplane ? TR("WŁ.", "ON") : TR("WYŁ.", "OFF"));
    lv_label_set_text(s_toggle_vals[T_RAISE], s->raise_wake ? TR("WŁ.", "ON") : TR("WYŁ.", "OFF"));
    lv_label_set_text(s_toggle_vals[T_AOD], s->aod ? TR("WŁ.", "ON") : TR("WYŁ.", "OFF"));
    lv_label_set_text(s_toggle_vals[T_BOOT_LONG], boot_name(s->boot_long));
    lv_label_set_text(s_toggle_vals[T_BOOT_DOUBLE], boot_name(s->boot_double));
    lv_label_set_text_fmt(s_toggle_vals[T_COLOR_MAIN], "#%06lX", (unsigned long)s->color_main);
    lv_obj_set_style_text_color(s_toggle_vals[T_COLOR_MAIN], lv_color_hex(s->color_main), 0);
    lv_label_set_text_fmt(s_toggle_vals[T_COLOR_SEC], "#%06lX", (unsigned long)s->color_secondary);
    lv_obj_set_style_text_color(s_toggle_vals[T_COLOR_SEC], lv_color_hex(s->color_secondary), 0);
    lv_label_set_text(s_toggle_vals[T_COLOR_RESET], TR("DOMYŚLNE", "DEFAULT"));
}

static void toggle_apply(settings_t *s, void *ctx)
{
    switch ((toggle_t)(intptr_t)ctx) {
    case T_FACE: s->face = s->face == SETTINGS_FACE_DIGITAL ? SETTINGS_FACE_SUN24 : SETTINGS_FACE_DIGITAL; break;
    case T_NIGHT: s->night = !s->night; break;
    case T_TIMEOUT: {
        size_t i = 0;
        while (i < sizeof(TIMEOUTS) && TIMEOUTS[i] != s->screen_timeout) {
            i++;
        }
        s->screen_timeout = TIMEOUTS[(i + 1) % sizeof(TIMEOUTS)];
        break;
    }
    case T_RAISE: s->raise_wake = !s->raise_wake; break;
    case T_LANG: s->lang = !s->lang; break;
    case T_AIRPLANE: s->airplane = !s->airplane; break;
    case T_AOD: s->aod = !s->aod; break;
    case T_BOOT_LONG: s->boot_long = s_boot_cnt ? (s->boot_long + 1) % s_boot_cnt : 0; break;
    case T_BOOT_DOUBLE: s->boot_double = s_boot_cnt ? (s->boot_double + 1) % s_boot_cnt : 0; break;
    case T_CNT: break;
    case T_COLOR_MAIN: s->color_main = ui_color_presets[(preset_index(s->color_main) + 1) % 16]; break;
    case T_COLOR_SEC: s->color_secondary = ui_color_presets[(preset_index(s->color_secondary) + 1) % 16]; break;
    case T_COLOR_RESET: s->color_main = UI_DEFAULT_MAIN; s->color_secondary = UI_DEFAULT_SECONDARY; break;
    }
}

/* BOOT long / double press: pick the action from a list */
static toggle_t s_pick_for;

typedef struct {
    toggle_t which;
    uint8_t action;
} boot_pick_t;

static void boot_apply(settings_t *s, void *ctx)
{
    const boot_pick_t *p = ctx;
    if (p->which == T_BOOT_LONG) {
        s->boot_long = p->action;
    } else {
        s->boot_double = p->action;
    }
}

static void boot_row_cb(lv_event_t *e)
{
    const boot_pick_t p = {s_pick_for, (uint8_t)(intptr_t)lv_event_get_user_data(e)};
    settings_update(boot_apply, (void *)&p);
    refresh_toggles();
    tool_view_close();
}

static void open_boot_list(void *arg)
{
    s_pick_for = (toggle_t)(intptr_t)arg;
    const uint8_t cur = s_pick_for == T_BOOT_LONG ? settings_get()->boot_long : settings_get()->boot_double;
    lv_obj_t *list = tool_view_open(s_pick_for == T_BOOT_LONG ? TR("BOOT DŁUGIE", "BOOT LONG") : TR("BOOT PODWÓJNE", "BOOT DOUBLE"), NULL);
    tool_view_set_status(TR("WYBIERZ AKCJĘ", "CHOOSE ACTION"));
    for (int i = 0; i < s_boot_cnt; i++) {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, ROW_W, 46);
        lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
        lv_obj_set_scrollable(row, false);
        lv_obj_add_event_cb(row, boot_row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = ui_theme_label(row, &font_hud_24, i == cur ? ui_pal.main : ui_pal.secondary, "");
        lv_label_set_text_fmt(l, "%s  %s", i == cur ? LV_SYMBOL_OK : "   ", s_boot_names[i]);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 16, 0);
    }
}

static void toggle_cb(lv_event_t *e)
{
    const toggle_t t = (toggle_t)(intptr_t)lv_event_get_user_data(e);
    if (t == T_BOOT_LONG || t == T_BOOT_DOUBLE) {
        lv_async_call(open_boot_list, (void *)(intptr_t)t);
        return;
    }
    /* palette changes rebuild the whole UI (deferred) - this row is recreated, refresh only if it survives */
    settings_update(toggle_apply, lv_event_get_user_data(e));
    refresh_toggles();
}

static void toggle_row(lv_obj_t *list, const char *title, toggle_t t)
{
    lv_obj_t *row = row_create(list, title);
    lv_obj_set_clickable(row, true);
    lv_obj_set_style_bg_color(row, ui_pal.main, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, toggle_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)t);
    s_toggle_vals[t] = value_label(row);
}

/* ---------- brightness ---------- */

static void bright_apply(settings_t *s, void *ctx)
{
    s->brightness = (uint8_t)(intptr_t)ctx;
}

static void slider_cb(lv_event_t *e)
{
    const int32_t v = lv_slider_get_value(lv_event_get_target_obj(e));
    settings_update(bright_apply, (void *)(intptr_t)v);
}

static void brightness_row(lv_obj_t *list)
{
    lv_obj_t *row = row_create(list, TR("JASNOŚĆ", "BRIGHTNESS"));
    lv_obj_t *sl = lv_slider_create(row);
    lv_obj_set_size(sl, ROW_W - 20, 14);
    lv_obj_align(sl, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_slider_set_range(sl, 10, 255);
    lv_slider_set_value(sl, settings_get()->brightness, LV_ANIM_OFF);
    lv_obj_set_style_radius(sl, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, ui_pal.ink, LV_PART_MAIN);
    lv_obj_set_style_border_color(sl, ui_pal.main, LV_PART_MAIN);
    lv_obj_set_style_border_width(sl, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, ui_pal.secondary, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, ui_pal.main, LV_PART_KNOB);
    lv_obj_set_style_radius(sl, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(sl, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* ---------- app ---------- */

static void tick_cb(lv_timer_t *t)
{
    refresh_time();
}

static void settings_create(lv_obj_t *root)
{
    ui_theme_bg_create(root, NULL, NULL);

    lv_obj_t *title = ui_theme_label(root, &font_hud_24, ui_pal.main, TR("// USTAWIENIA", "// SETTINGS"));
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 34);

    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, ROW_W + 20, 330);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, 20);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 4, 0);
    lv_obj_set_style_pad_ver(list, (330 - ROW_H) / 2, 0);   /* first/last row can reach the center */
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_CENTER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    toggle_row(list, TR("JĘZYK", "LANGUAGE"), T_LANG);

    toggle_row(list, TR("TRYB SAMOLOTOWY", "AIRPLANE MODE"), T_AIRPLANE);
    toggle_row(list, TR("TARCZA", "FACE"), T_FACE);
    brightness_row(list);
    toggle_row(list, TR("TRYB NOCNY", "NIGHT MODE"), T_NIGHT);
    toggle_row(list, TR("WYGASZANIE", "SCREEN TIMEOUT"), T_TIMEOUT);
    toggle_row(list, TR("PODNIESIENIE", "RAISE TO WAKE"), T_RAISE);
    toggle_row(list, TR("ZAWSZE WŁ. (AOD)", "ALWAYS ON (AOD)"), T_AOD);
    toggle_row(list, TR("BOOT DŁUGIE", "BOOT LONG"), T_BOOT_LONG);
    toggle_row(list, TR("BOOT PODWÓJNE", "BOOT DOUBLE"), T_BOOT_DOUBLE);
    s_time_vals[F_HOUR] = stepper_row(list, TR("GODZINA", "HOUR"), F_HOUR);
    s_time_vals[F_MIN] = stepper_row(list, TR("MINUTA", "MINUTE"), F_MIN);
    s_time_vals[F_DAY] = stepper_row(list, TR("DZIEŃ", "DAY"), F_DAY);
    s_time_vals[F_MON] = stepper_row(list, TR("MIESIĄC", "MONTH"), F_MON);
    s_time_vals[F_YEAR] = stepper_row(list, TR("ROK", "YEAR"), F_YEAR);
    s_loc_vals[0] = stepper_row(list, TR("SZEROKOŚĆ GEO.", "LATITUDE"), F_LAT);
    s_loc_vals[1] = stepper_row(list, TR("DŁUGOŚĆ GEO.", "LONGITUDE"), F_LON);
    toggle_row(list, TR("KOLOR GŁÓWNY", "MAIN COLOUR"), T_COLOR_MAIN);
    toggle_row(list, TR("KOLOR DANYCH", "DATA COLOUR"), T_COLOR_SEC);
    toggle_row(list, TR("RESET KOLORÓW", "RESET COLOURS"), T_COLOR_RESET);

    refresh_toggles();
    refresh_time();
    refresh_loc();

    s_timer = lv_timer_create(tick_cb, 1000, NULL);
    lv_timer_pause(s_timer);
}

static void settings_show(void)
{
    refresh_time();
    lv_timer_resume(s_timer);
}

static void settings_hide(void)
{
    lv_timer_pause(s_timer);
}

static void settings_destroy(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

const app_t settings_app = {
    .name = "Ustawienia",
    .on_create = settings_create,
    .on_show = settings_show,
    .on_hide = settings_hide,
    .on_destroy = settings_destroy,
};
