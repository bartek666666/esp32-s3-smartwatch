#include <stdio.h>
#include <time.h>
#include "steps_app.h"
#include "steps.h"
#include "settings_store.h"
#include "tool_view.h"
#include "ui_theme.h"

#define UI_MS       2000
#define BAR_W       300
#define CHART_H     100
#define COL_W       34

static const char *const DAY_PL[7] = {"ND", "PN", "WT", "ŚR", "CZ", "PT", "SB"};    /* tm_wday order */
static const char *const DAY_EN[7] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
#define DAY_SHORT (ui_lang_en() ? DAY_EN : DAY_PL)
static const uint16_t GOALS[] = {4000, 6000, 8000, 10000, 12000, 15000};

static lv_obj_t *s_count, *s_fill, *s_cols[8];
static lv_timer_t *s_timer;

static void goal_next(settings_t *s, void *ctx)
{
    size_t i = 0;
    while (i < sizeof(GOALS) / sizeof(GOALS[0]) && GOALS[i] != s->step_goal) {
        i++;
    }
    s->step_goal = GOALS[(i + 1) % (sizeof(GOALS) / sizeof(GOALS[0]))];
}

static void show(void)
{
    const uint32_t today = steps_today();
    const uint32_t goal = settings_get()->step_goal ? settings_get()->step_goal : 8000;
    uint32_t hist[7];
    steps_history(hist);

    lv_label_set_text_fmt(s_count, "%lu", (unsigned long)today);
    const uint32_t pct = today * 100 / goal;
    lv_obj_set_width(s_fill, LV_MAX(1, (BAR_W - 4) * LV_MIN(pct, 100) / 100));
    lv_obj_set_style_bg_color(s_fill, pct >= 100 ? ui_pal.secondary : ui_pal.main, 0);
    char status[48];
    snprintf(status, sizeof(status), TR("CEL %lu  ::  %lu%%", "GOAL %lu  ::  %lu%%"), (unsigned long)goal, (unsigned long)pct);
    tool_view_set_status(status);

    /* columns: 6 days ago ... yesterday, today; scaled to the best day or the goal */
    uint32_t vals[7];
    uint32_t top = goal;
    for (int i = 0; i < 7; i++) {
        vals[i] = i < 6 ? hist[5 - i] : today;
        top = LV_MAX(top, vals[i]);
    }
    for (int i = 0; i < 7; i++) {
        lv_obj_t *bar = lv_obj_get_child(s_cols[i], 0);
        lv_obj_set_height(bar, LV_MAX(2, (int32_t)(vals[i] * CHART_H / top)));
        lv_obj_set_style_bg_color(bar, vals[i] >= goal ? ui_pal.secondary : ui_pal.main, 0);
    }
}

static void ui_cb(lv_timer_t *t)
{
    show();
}

static void act_goal(void)
{
    settings_update(goal_next, NULL);
    show();
}

static void on_close(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

void steps_app_open(void)
{
    lv_obj_t *c = tool_view_open_custom(TR("KROKI", "STEPS"), on_close);
    s_count = ui_theme_label(c, &font_hud_clock_72, ui_pal.main, "0");
    lv_obj_align(s_count, LV_ALIGN_TOP_MID, 0, 0);

    lv_obj_t *frame = lv_obj_create(c);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, BAR_W, 14);
    lv_obj_set_style_border_color(frame, ui_pal.main, 0);
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_style_pad_all(frame, 2, 0);
    lv_obj_align(frame, LV_ALIGN_TOP_MID, 0, 84);
    lv_obj_set_scrollable(frame, false);
    s_fill = lv_obj_create(frame);
    lv_obj_remove_style_all(s_fill);
    lv_obj_set_size(s_fill, 1, LV_PCT(100));
    lv_obj_set_style_bg_opa(s_fill, LV_OPA_COVER, 0);

    /* 7 columns, the day name under each; today on the right */
    lv_obj_t *chart = lv_obj_create(c);
    lv_obj_remove_style_all(chart);
    lv_obj_set_size(chart, 7 * COL_W + 6 * 8, CHART_H + 26);
    lv_obj_align(chart, LV_ALIGN_TOP_MID, 0, 116);
    lv_obj_set_flex_flow(chart, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(chart, 8, 0);
    lv_obj_set_scrollable(chart, false);
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    for (int i = 0; i < 7; i++) {
        lv_obj_t *col = lv_obj_create(chart);
        lv_obj_remove_style_all(col);
        lv_obj_set_size(col, COL_W, CHART_H + 26);
        lv_obj_set_scrollable(col, false);
        lv_obj_t *bar = lv_obj_create(col);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, COL_W - 8, 2);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, 0, -24);
        const int wday = ((t.tm_wday - (6 - i)) % 7 + 7) % 7;
        lv_obj_t *d = ui_theme_label(col, &font_hud_18, i == 6 ? ui_pal.main : ui_pal.secondary, DAY_SHORT[wday]);
        lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, 0);
        s_cols[i] = col;
    }

    tool_view_add_action(TR("CEL", "GOAL"), act_goal);
    s_timer = lv_timer_create(ui_cb, UI_MS, NULL);
    show();
}
