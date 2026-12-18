#include <stdio.h>
#include "chrono.h"
#include "tool_view.h"
#include "ui_theme.h"
#include "esp_timer.h"

#define MAX_LAPS    20
#define UI_MS       50

static bool s_running;
static int64_t s_start_us;              /* when the current run started */
static int64_t s_acc_us;                /* time of the previous runs */
static int64_t s_laps[MAX_LAPS];        /* total time at each lap */
static int s_lap_cnt;

static lv_obj_t *s_time, *s_cc, *s_laps_list;
static lv_obj_t *s_btn_start, *s_btn_lap;
static lv_timer_t *s_timer;

static int64_t elapsed_us(void)
{
    return s_acc_us + (s_running ? esp_timer_get_time() - s_start_us : 0);
}

static void fmt(int64_t us, char *main, size_t main_size, char *cc, size_t cc_size)
{
    const int64_t cs = us / 10000;
    const int h = (int)(cs / 360000), m = (int)(cs / 6000 % 60), s = (int)(cs / 100 % 60);
    if (h) {
        snprintf(main, main_size, "%d:%02d:%02d", h, m, s);
    } else {
        snprintf(main, main_size, "%02d:%02d", m, s);
    }
    snprintf(cc, cc_size, ".%02d", (int)(cs % 100));
}

static void set_label(lv_obj_t *btn, const char *text)
{
    lv_label_set_text(lv_obj_get_child(btn, 0), text);
}

static void update_buttons(void)
{
    set_label(s_btn_start, s_running ? TR("STOP", "STOP") : TR("START", "START"));
    set_label(s_btn_lap, s_running ? TR("OKRĄŻ.", "LAP") : TR("ZERUJ", "RESET"));
    tool_view_set_status(s_running ? TR("LICZY", "RUNNING") : elapsed_us() ? TR("ZATRZYMANY", "STOPPED") : TR("GOTOWY", "READY"));
}

static void add_lap_row(int i)
{
    char total[16], tcc[8], split[16], scc[8];
    fmt(s_laps[i], total, sizeof(total), tcc, sizeof(tcc));
    fmt(s_laps[i] - (i ? s_laps[i - 1] : 0), split, sizeof(split), scc, sizeof(scc));
    lv_obj_t *l = ui_theme_label(s_laps_list, &font_hud_24, ui_pal.secondary, "");
    lv_label_set_text_fmt(l, "#%-2d  %s%s   +%s%s", i + 1, total, tcc, split, scc);
    lv_obj_move_to_index(l, 0);        /* newest on top */
}

static void ui_cb(lv_timer_t *t)
{
    char main[16], cc[8];
    fmt(elapsed_us(), main, sizeof(main), cc, sizeof(cc));
    lv_label_set_text(s_time, main);
    lv_label_set_text(s_cc, cc);
}

static void act_start(void)
{
    if (s_running) {
        s_acc_us += esp_timer_get_time() - s_start_us;
        s_running = false;
    } else {
        s_start_us = esp_timer_get_time();
        s_running = true;
    }
    update_buttons();
    ui_cb(s_timer);
}

static void act_lap(void)
{
    if (s_running) {
        if (s_lap_cnt < MAX_LAPS) {
            s_laps[s_lap_cnt] = elapsed_us();
            add_lap_row(s_lap_cnt++);
        } else {
            tool_view_toast(TR("MAKS. 20 OKRĄŻEŃ", "MAX 20 LAPS"), TOOL_TOAST_ERR);
        }
    } else {
        s_acc_us = 0;
        s_lap_cnt = 0;
        lv_obj_clean(s_laps_list);
    }
    update_buttons();
    ui_cb(s_timer);
}

static void on_close(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

void stopwatch_open(void)
{
    lv_obj_t *c = tool_view_open_custom(TR("STOPER", "STOPWATCH"), on_close);
    s_time = ui_theme_label(c, &font_hud_clock_72, ui_pal.main, "00:00");
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, -20, 10);
    s_cc = ui_theme_label(c, &font_hud_32, ui_pal.main, ".00");
    lv_obj_align_to(s_cc, s_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -8);

    s_laps_list = lv_obj_create(c);
    lv_obj_remove_style_all(s_laps_list);
    lv_obj_set_size(s_laps_list, 300, 170);
    lv_obj_align(s_laps_list, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_flex_flow(s_laps_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_laps_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_laps_list, 4, 0);
    lv_obj_set_scroll_dir(s_laps_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_laps_list, LV_SCROLLBAR_MODE_OFF);
    for (int i = 0; i < s_lap_cnt; i++) {
        add_lap_row(i);
    }

    s_btn_start = tool_view_add_action(TR("START", "START"), act_start);
    s_btn_lap = tool_view_add_action(TR("ZERUJ", "RESET"), act_lap);
    s_timer = lv_timer_create(ui_cb, UI_MS, NULL);
    update_buttons();
    ui_cb(s_timer);
}
