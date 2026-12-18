#include <stdio.h>
#include <string.h>
#include "chrono.h"
#include "alarms.h"
#include "tool_view.h"
#include "ring_picker.h"
#include "ui_theme.h"

#define ROW_W       330
#define CONTENT_Y   12                  /* tool_view content sits this much below the screen centre */

static const char *const DAY_SHORT_PL[7] = {"PN", "WT", "ŚR", "CZ", "PT", "SB", "ND"};
static const char *const DAY_SHORT_EN[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
static const char *const DAY_FULL_PL[7] = {"PONIEDZIAŁEK", "WTOREK", "ŚRODA", "CZWARTEK", "PIĄTEK", "SOBOTA", "NIEDZIELA"};
static const char *const DAY_FULL_EN[7] = {"MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY", "SUNDAY"};
#define DAY_SHORT (ui_lang_en() ? DAY_SHORT_EN : DAY_SHORT_PL)
#define DAY_FULL (ui_lang_en() ? DAY_FULL_EN : DAY_FULL_PL)

static int s_edit_idx;                  /* -1 = new alarm */
static alarm_t s_edit;
static bool s_confirm;                  /* USUŃ pressed once */
static bool s_to_days;                  /* editor closed by opening the day list */
static bool s_edit_hour = true;
static lv_obj_t *s_ring, *s_hh, *s_mm, *s_days, *s_btn_del;
static lv_obj_t *s_day_rows[7];

static void open_list(void);

static void days_text(uint8_t days, char *out, size_t size)
{
    if (!days) {
        strlcpy(out, TR("JEDNORAZOWO", "ONCE"), size);
    } else if (days == 0x7F) {
        strlcpy(out, TR("CODZIENNIE", "DAILY"), size);
    } else if (days == 0x1F) {
        strlcpy(out, TR("PN-PT", "MON-FRI"), size);
    } else if (days == 0x60) {
        strlcpy(out, TR("WEEKEND", "WEEKEND"), size);
    } else {
        out[0] = '\0';
        for (int d = 0; d < 7; d++) {
            if (days & (1u << d)) {
                strlcat(out, DAY_SHORT[d], size);
                strlcat(out, " ", size);
            }
        }
    }
}

/* ---------- editor ---------- */

static void edit_show(void)
{
    lv_label_set_text_fmt(s_hh, "%02u", s_edit.hour);
    lv_label_set_text_fmt(s_mm, "%02u", s_edit.min);
    lv_obj_set_style_text_color(s_hh, s_edit_hour ? ui_pal.main : ui_pal.secondary, 0);
    lv_obj_set_style_text_color(s_mm, s_edit_hour ? ui_pal.secondary : ui_pal.main, 0);
    ring_picker_set(s_ring, s_edit_hour ? s_edit.hour : s_edit.min, s_edit_hour ? 24 : 60);
    char days[40];
    days_text(s_edit.days, days, sizeof(days));
    lv_label_set_text_fmt(s_days, "%s " LV_SYMBOL_RIGHT, days);
    tool_view_set_status(s_edit_idx < 0 ? TR("NOWY", "NEW") : TR("EDYCJA", "EDIT"));
}

static void ring_cb(int value, void *user)
{
    if (s_edit_hour) {
        s_edit.hour = value;
    } else {
        s_edit.min = value;
    }
    edit_show();
}

static void field_cb(lv_event_t *e)
{
    s_edit_hour = lv_event_get_user_data(e) != NULL;
    edit_show();
}

static void open_editor(void *arg);
static void build_editor(void);

/* ---------- day list: big rows, toggled with a finger ---------- */

static void day_rows_show(void)
{
    for (int d = 0; d < 7; d++) {
        const bool on = s_edit.days & (1u << d);
        lv_obj_t *l = lv_obj_get_child(s_day_rows[d], 0);
        lv_label_set_text_fmt(l, "%s  %s", on ? LV_SYMBOL_OK : "  ", DAY_FULL[d]);
        lv_obj_set_style_text_color(l, on ? ui_pal.main : ui_pal.secondary, 0);
    }
    char days[40];
    days_text(s_edit.days, days, sizeof(days));
    tool_view_set_status(days);
}

static void day_row_cb(lv_event_t *e)
{
    s_edit.days ^= 1u << (int)(intptr_t)lv_event_get_user_data(e);
    day_rows_show();
}

static void act_days_done(void);

static void days_on_close(void)
{
    build_editor();                     /* back to the editor with the edited copy */
}

static void open_days(void *arg)
{
    s_to_days = true;
    lv_obj_t *list = tool_view_open(TR("DNI", "DAYS"), days_on_close);
    s_to_days = false;
    for (int d = 0; d < 7; d++) {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, ROW_W, 50);
        lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
        lv_obj_set_scrollable(row, false);
        lv_obj_add_event_cb(row, day_row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)d);
        lv_obj_align(ui_theme_label(row, &font_hud_32, ui_pal.main, ""), LV_ALIGN_LEFT_MID, 20, 0);
        s_day_rows[d] = row;
    }
    tool_view_add_action(TR("GOTOWE", "DONE"), act_days_done);
    day_rows_show();
}

static void act_days_done(void)
{
    tool_view_close();
}

static void days_cb(lv_event_t *e)
{
    lv_async_call(open_days, NULL);
}

static void act_delete(void)
{
    if (!s_confirm) {
        s_confirm = true;
        lv_label_set_text(lv_obj_get_child(s_btn_del, 0), TR("NA PEWNO?", "SURE?"));
        return;
    }
    alarms_delete(s_edit_idx);
    tool_view_close();                  /* back to the list (editor_on_close) */
}

static void act_save(void)
{
    s_edit.enabled = true;              /* saving means "wake me" */
    if (s_edit_idx < 0) {
        alarms_add(&s_edit);
    } else {
        alarms_set(s_edit_idx, &s_edit);
    }
    tool_view_close();
}

static void editor_on_close(void)
{
    if (!s_to_days) {
        open_list();
    }
}

static lv_obj_t *tap_label(lv_obj_t *parent, const lv_font_t *font, const char *text, lv_event_cb_t cb, void *user)
{
    lv_obj_t *l = ui_theme_label(parent, font, ui_pal.main, text);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(l, 8);
    lv_obj_add_event_cb(l, cb, LV_EVENT_CLICKED, user);
    return l;
}

static void open_editor(void *arg)
{
    s_edit_idx = (int)(intptr_t)arg;
    if (s_edit_idx < 0) {
        s_edit = (alarm_t){.hour = 7, .min = 0, .days = 0x1F, .enabled = true};     /* Mon-Fri */
    } else {
        alarms_get(s_edit_idx, &s_edit);
    }
    s_edit_hour = true;
    build_editor();
}

static void build_editor(void)
{
    s_confirm = false;
    lv_obj_t *c = tool_view_open_custom(s_edit_idx < 0 ? TR("NOWY BUDZIK", "NEW ALARM") : TR("BUDZIK", "ALARM"), editor_on_close);

    s_ring = ring_picker_create(c, 266, 24, ring_cb, NULL);
    lv_obj_align(s_ring, LV_ALIGN_CENTER, 0, -CONTENT_Y);

    lv_obj_t *row = lv_obj_create(c);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, -CONTENT_Y - 18);
    s_hh = tap_label(row, &font_hud_clock_72, "07", field_cb, (void *)1);
    ui_theme_label(row, &font_hud_clock_72, ui_pal.main, ":");
    s_mm = tap_label(row, &font_hud_clock_72, "00", field_cb, NULL);

    s_days = tap_label(c, &font_hud_24, "", days_cb, NULL);       /* opens the big day list */
    lv_obj_set_style_text_color(s_days, ui_pal.secondary, 0);
    lv_obj_set_ext_click_area(s_days, 24);
    lv_obj_align(s_days, LV_ALIGN_CENTER, 0, -CONTENT_Y + 50);

    s_btn_del = s_edit_idx >= 0 ? tool_view_add_action(TR("USUŃ", "DELETE"), act_delete) : NULL;
    tool_view_add_action(TR("ZAPISZ", "SAVE"), act_save);
    edit_show();
}

/* ---------- list ---------- */

static void row_cb(lv_event_t *e)
{
    lv_async_call(open_editor, lv_event_get_user_data(e));
}

static void reopen_list(void *arg)
{
    tool_view_close();                  /* closing the list has no callback: just rebuild it */
    open_list();
}

static void toggle_cb(lv_event_t *e)
{
    const int i = (int)(intptr_t)lv_event_get_user_data(e);
    alarm_t a;
    alarms_get(i, &a);
    a.enabled = !a.enabled;
    alarms_set(i, &a);
    lv_async_call(reopen_list, NULL);
}

static lv_obj_t *list_row(lv_obj_t *list, void *user)
{
    lv_obj_t *row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ROW_W, 58);
    lv_obj_set_style_bg_color(row, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 50, LV_STATE_PRESSED);
    lv_obj_set_scrollable(row, false);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED, user);
    return row;
}

static void open_list(void)
{
    lv_obj_t *list = tool_view_open(TR("BUDZIKI", "ALARMS"), NULL);
    const int cnt = alarms_count();
    for (int i = 0; i < cnt; i++) {
        alarm_t a;
        alarms_get(i, &a);
        lv_obj_t *row = list_row(list, (void *)(intptr_t)i);

        const lv_color_t col = a.enabled ? ui_pal.main : ui_pal.bg_top;
        lv_obj_t *t = ui_theme_label(row, &font_hud_32, col, "");
        lv_label_set_text_fmt(t, "%02u:%02u", a.hour, a.min);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, 10, 0);
        char days[40];
        days_text(a.days, days, sizeof(days));
        lv_obj_t *d = ui_theme_label(row, &font_hud_18, a.enabled ? ui_pal.secondary : ui_pal.bg_top, days);
        lv_obj_align(d, LV_ALIGN_LEFT_MID, 110, 0);
        lv_obj_t *on = ui_theme_label(row, &font_hud_24, col, a.enabled ? TR("WŁ.", "ON") : TR("WYŁ.", "OFF"));
        lv_obj_align(on, LV_ALIGN_RIGHT_MID, -10, 0);
        lv_obj_add_flag(on, LV_OBJ_FLAG_CLICKABLE);         /* tap = on/off, the rest of the row = edit */
        lv_obj_set_ext_click_area(on, 14);
        lv_obj_add_event_cb(on, toggle_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    if (cnt < ALARMS_MAX) {
        lv_obj_t *add = list_row(list, (void *)(intptr_t)-1);
        lv_obj_center(ui_theme_label(add, &font_hud_32, ui_pal.secondary, TR(LV_SYMBOL_PLUS " DODAJ", LV_SYMBOL_PLUS " ADD")));
    }
    time_t when;
    char status[48];
    strlcpy(status, TR("BRAK AKTYWNYCH", "NONE ACTIVE"), sizeof(status));
    if (alarms_next(time(NULL), &when)) {
        struct tm t;
        localtime_r(&when, &t);
        snprintf(status, sizeof(status), TR("NAJBLIŻSZY: %s %02d:%02d", "NEXT: %s %02d:%02d"), DAY_SHORT[(t.tm_wday + 6) % 7], t.tm_hour,
                 t.tm_min);
    }
    tool_view_set_status(status);
}

void alarm_app_open(void)
{
    open_list();
}
