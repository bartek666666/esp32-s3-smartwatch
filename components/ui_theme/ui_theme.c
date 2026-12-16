#include "ui_theme.h"
#include <math.h>

#define GRID_STEP       40
#define SCANLINE_STEP   3
#define RING_RADIUS     230
#define RING_SEGMENTS   24
#define RING_GAP_DEG    3

ui_palette_t ui_pal;

void ui_theme_init(void)
{
    ui_pal.main = lv_color_hex(0xFF4D4D);
    ui_pal.secondary = lv_color_hex(0x5CF2E6);
    ui_pal.bg_top = lv_color_hex(0x2B0E13);
    ui_pal.bg_bottom = lv_color_hex(0x0A0D16);
    ui_pal.ink = lv_color_hex(0x140609);
}

lv_point_t ui_polar(int32_t radius, float angle_deg)
{
    const float a = (angle_deg - 90.0f) * (float)M_PI / 180.0f;
    return (lv_point_t){
        .x = UI_CENTER + (int32_t)lroundf(radius * cosf(a)),
        .y = UI_CENTER + (int32_t)lroundf(radius * sinf(a)),
    };
}

static void hline(lv_layer_t *layer, int32_t y, lv_color_t color, lv_opa_t opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1 = (lv_point_precise_t){0, y};
    d.p2 = (lv_point_precise_t){UI_SCREEN_SIZE - 1, y};
    d.color = color;
    d.opa = opa;
    d.width = 1;
    lv_draw_line(layer, &d);
}

static void vline(lv_layer_t *layer, int32_t x, lv_color_t color, lv_opa_t opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1 = (lv_point_precise_t){x, 0};
    d.p2 = (lv_point_precise_t){x, UI_SCREEN_SIZE - 1};
    d.color = color;
    d.opa = opa;
    d.width = 1;
    lv_draw_line(layer, &d);
}

static void draw_base(lv_layer_t *layer)
{
    lv_draw_rect_dsc_t bg;
    lv_draw_rect_dsc_init(&bg);
    bg.bg_opa = LV_OPA_COVER;
    bg.bg_grad.dir = LV_GRAD_DIR_VER;
    bg.bg_grad.stops_count = 2;
    bg.bg_grad.stops[0] = (lv_grad_stop_t){.color = ui_pal.bg_top, .opa = LV_OPA_COVER, .frac = 0};
    bg.bg_grad.stops[1] = (lv_grad_stop_t){.color = ui_pal.bg_bottom, .opa = LV_OPA_COVER, .frac = 255};
    const lv_area_t all = {0, 0, UI_SCREEN_SIZE - 1, UI_SCREEN_SIZE - 1};
    lv_draw_rect(layer, &bg, &all);

    for (int32_t p = GRID_STEP / 2 + 13; p < UI_SCREEN_SIZE; p += GRID_STEP) {
        hline(layer, p, ui_pal.secondary, 14);
        vline(layer, p, ui_pal.secondary, 14);
    }
    for (int32_t y = 0; y < UI_SCREEN_SIZE; y += SCANLINE_STEP) {
        hline(layer, y, lv_color_black(), 45);
    }

    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.center = (lv_point_t){UI_CENTER, UI_CENTER};
    ring.radius = RING_RADIUS;
    ring.width = 3;
    ring.color = ui_pal.main;
    ring.opa = 170;
    const int seg = 360 / RING_SEGMENTS;
    for (int i = 0; i < RING_SEGMENTS; i++) {
        ring.start_angle = i * seg + RING_GAP_DEG;
        ring.end_angle = (i + 1) * seg - RING_GAP_DEG;
        lv_draw_arc(layer, &ring);
    }
}

lv_obj_t *ui_theme_bg_create(lv_obj_t *parent, ui_bg_draw_cb_t extra, void *user)
{
    lv_draw_buf_t *buf = lv_draw_buf_create(UI_SCREEN_SIZE, UI_SCREEN_SIZE, LV_COLOR_FORMAT_RGB565, 0);
    LV_ASSERT_MALLOC(buf);
    lv_obj_t *canvas = lv_canvas_create(parent);
    lv_canvas_set_draw_buf(canvas, buf);
    lv_obj_set_pos(canvas, 0, 0);
    lv_obj_set_clickable(canvas, false);
    ui_theme_bg_redraw(canvas, extra, user);
    return canvas;
}

void ui_theme_bg_redraw(lv_obj_t *canvas, ui_bg_draw_cb_t extra, void *user)
{
    lv_layer_t layer;
    lv_canvas_init_layer(canvas, &layer);
    draw_base(&layer);
    if (extra) {
        extra(&layer, user);
    }
    lv_canvas_finish_layer(canvas, &layer);
}

lv_obj_t *ui_theme_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text ? text : "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_clickable(l, false);
    return l;
}

lv_obj_t *ui_theme_frame(lv_obj_t *parent, int32_t w, int32_t h)
{
    lv_obj_t *f = lv_obj_create(parent);
    lv_obj_remove_style_all(f);
    lv_obj_set_size(f, w, h);
    lv_obj_set_style_border_width(f, 2, 0);
    lv_obj_set_style_border_color(f, ui_pal.main, 0);
    lv_obj_set_style_border_opa(f, 200, 0);
    lv_obj_set_style_bg_color(f, ui_pal.ink, 0);
    lv_obj_set_style_bg_opa(f, 160, 0);
    lv_obj_set_style_pad_all(f, 4, 0);
    lv_obj_set_clickable(f, false);
    lv_obj_set_scrollable(f, false);
    return f;
}
