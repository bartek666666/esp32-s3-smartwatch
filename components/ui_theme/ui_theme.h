#pragma once

#include "lvgl.h"

/*
 * HUD look shared with the phone wallpaper (vault 2.062, hud-wallpaper Palette.kt):
 * main = frames, clock, warnings; secondary = data, actions. Background and ink derive from main.
 */
typedef struct {
    lv_color_t main;        /* CORAL #FF4D4D */
    lv_color_t secondary;   /* CYAN  #5CF2E6 */
    lv_color_t bg_top;      /* #2B0E13 */
    lv_color_t bg_bottom;   /* #0A0D16 */
    lv_color_t ink;         /* #140609 - text on filled main-colored bars */
} ui_palette_t;

extern ui_palette_t ui_pal;

LV_FONT_DECLARE(font_hud_18);
LV_FONT_DECLARE(font_hud_24);
LV_FONT_DECLARE(font_hud_32);
LV_FONT_DECLARE(font_hud_clock_72);

#define UI_SCREEN_SIZE  466
#define UI_CENTER       233

/* Default palette (same as the phone). */
void ui_theme_init(void);

/* Palette from two colors (0xRRGGBB); background and ink derived like Palette.load() on the phone.
 * Rebuild the UI afterwards (launcher_rebuild_all) - widgets read ui_pal when created. */
void ui_theme_set_colors(uint32_t main, uint32_t secondary);

#define UI_DEFAULT_MAIN         0xFF4D4D
#define UI_DEFAULT_SECONDARY    0x5CF2E6
#define UI_NIGHT_MAIN           0xFF3B3B
#define UI_NIGHT_SECONDARY      0x8A1C1C

/* 16 presets from the phone's color picker (SettingsActivity.kt swatches) */
extern const uint32_t ui_color_presets[16];

/* Draws face-specific static content on top of the base background (called once, layer of the canvas). */
typedef void (*ui_bg_draw_cb_t)(lv_layer_t *layer, void *user);

/*
 * Full-screen static HUD background rendered ONCE into a canvas in PSRAM (~434 KB):
 * vertical gradient, faint grid, scanlines, segmented outer ring + optional extra drawing.
 */
lv_obj_t *ui_theme_bg_create(lv_obj_t *parent, ui_bg_draw_cb_t extra, void *user);

/* Re-renders the canvas from scratch (palette change, daily content like the sun ring). */
void ui_theme_bg_redraw(lv_obj_t *canvas, ui_bg_draw_cb_t extra, void *user);

/* Text label in HUD font/color, not clickable (gestures pass through). */
lv_obj_t *ui_theme_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text);

/* Thin bordered box (main color frame on translucent ink), not clickable. */
lv_obj_t *ui_theme_frame(lv_obj_t *parent, int32_t w, int32_t h);

/*
 * UI language (settings_t.lang): every user-facing string is written next to its use as
 * TR("POLSKI", "ENGLISH"). After a change the UI is rebuilt (launcher_rebuild_all), like after a
 * palette change. Console and log messages stay Polish.
 */
extern bool ui_lang_en_flag;
static inline bool ui_lang_en(void)
{
    return ui_lang_en_flag;
}
#define TR(pl, en)  (ui_lang_en() ? (en) : (pl))
void ui_theme_set_lang(bool en);

/* Polar helpers for round layouts; angle in degrees, 0 = 12 o'clock, clockwise. */
lv_point_t ui_polar(int32_t radius, float angle_deg);
