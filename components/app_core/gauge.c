#include <stdlib.h>
#include "gauge.h"
#include "ui_theme.h"
#include "esp_heap_caps.h"

#define RSSI_MIN    (-100)
#define RSSI_MAX    (-30)
#define EMA_NUM     3           /* smoothed = (3 * old + new) / 4 */
#define TREND_DB    3           /* difference that counts as a trend */
#define TREND_SAMPLES 10

typedef struct {
    lv_obj_t *arc;
    lv_obj_t *value;
    lv_obj_t *trend;
    lv_obj_t *dot;
    int32_t smooth_x4;          /* smoothed RSSI * 4 */
    int32_t ref_x4;             /* reference for the trend, refreshed every TREND_SAMPLES */
    int samples;
    bool have;
} gauge_t;

static void dot_opa_cb(void *obj, int32_t v)
{
    lv_obj_set_style_bg_opa(obj, v, 0);
}

/* Pulse period 1200 ms at -100 dBm .. 150 ms at -30 dBm */
static void restart_pulse(gauge_t *g, int rssi)
{
    int pct = (rssi - RSSI_MIN) * 100 / (RSSI_MAX - RSSI_MIN);
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    const uint32_t period = 1200 - (uint32_t)pct * 1050 / 100;
    lv_anim_delete(g->dot, dot_opa_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g->dot);
    lv_anim_set_exec_cb(&a, dot_opa_cb);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_10);
    lv_anim_set_duration(&a, period);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void delete_cb(lv_event_t *e)
{
    gauge_t *g = lv_event_get_user_data(e);
    lv_anim_delete(g->dot, dot_opa_cb);
    free(g);
}

lv_obj_t *gauge_create(lv_obj_t *parent, int32_t size)
{
    gauge_t *g = heap_caps_calloc(1, sizeof(gauge_t), MALLOC_CAP_SPIRAM);
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, size, size);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_clickable(root, false);
    lv_obj_set_user_data(root, g);
    lv_obj_add_event_cb(root, delete_cb, LV_EVENT_DELETE, g);

    g->arc = lv_arc_create(root);
    lv_obj_set_size(g->arc, size, size);
    lv_obj_center(g->arc);
    lv_arc_set_bg_angles(g->arc, 135, 45);
    lv_arc_set_range(g->arc, RSSI_MIN, RSSI_MAX);
    lv_arc_set_value(g->arc, RSSI_MIN);
    lv_obj_set_style_arc_width(g->arc, 18, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g->arc, 18, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g->arc, ui_pal.secondary, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(g->arc, 40, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g->arc, ui_pal.secondary, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g->arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(g->arc, false, LV_PART_INDICATOR);
    lv_obj_remove_style(g->arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(g->arc, false);

    g->value = ui_theme_label(root, &font_hud_32, ui_pal.secondary, "--");
    lv_obj_align(g->value, LV_ALIGN_CENTER, 0, -14);
    lv_obj_t *unit = ui_theme_label(root, &font_hud_18, ui_pal.secondary, "dBm");
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, 18);
    g->trend = ui_theme_label(root, &font_hud_24, ui_pal.main, "");
    lv_obj_align(g->trend, LV_ALIGN_CENTER, 0, 50);

    g->dot = lv_obj_create(root);
    lv_obj_remove_style_all(g->dot);
    lv_obj_set_size(g->dot, 16, 16);
    lv_obj_set_style_radius(g->dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g->dot, ui_pal.main, 0);
    lv_obj_set_style_bg_opa(g->dot, LV_OPA_TRANSP, 0);
    lv_obj_align(g->dot, LV_ALIGN_CENTER, 0, -60);
    return root;
}

void gauge_set(lv_obj_t *gauge, int rssi, bool valid)
{
    gauge_t *g = lv_obj_get_user_data(gauge);
    if (!valid) {
        g->have = false;
        lv_label_set_text(g->value, "--");
        lv_label_set_text(g->trend, "");
        lv_arc_set_value(g->arc, RSSI_MIN);
        lv_anim_delete(g->dot, dot_opa_cb);
        lv_obj_set_style_bg_opa(g->dot, LV_OPA_TRANSP, 0);
        return;
    }
    if (!g->have) {
        g->smooth_x4 = g->ref_x4 = rssi * 4;
        g->samples = 0;
        g->have = true;
    } else {
        g->smooth_x4 = (g->smooth_x4 * EMA_NUM + rssi * 4) / (EMA_NUM + 1);
    }
    const int s = g->smooth_x4 / 4;
    lv_label_set_text_fmt(g->value, "%d", s);
    lv_arc_set_value(g->arc, s < RSSI_MIN ? RSSI_MIN : s > RSSI_MAX ? RSSI_MAX : s);
    if (++g->samples >= TREND_SAMPLES) {
        const int diff = (g->smooth_x4 - g->ref_x4) / 4;
        lv_label_set_text(g->trend, diff >= TREND_DB ? TR(LV_SYMBOL_UP " CIEPLEJ", LV_SYMBOL_UP " WARMER") : diff <= -TREND_DB ? TR(LV_SYMBOL_DOWN " ZIMNIEJ", LV_SYMBOL_DOWN " COLDER") : "");
        g->ref_x4 = g->smooth_x4;
        g->samples = 0;
    }
    if (g->samples % 5 == 1) {
        restart_pulse(g, s);    /* re-time the pulse now and then, not on every sample */
    }
}
