/*
 * Round quick menu: overlay on lv_layer_top with non-clickable arc segments and ONE clickable
 * full-screen object; the hit segment comes from the touch angle and radius (v0.2's clickable
 * arcs never worked reliably).
 */
#include <math.h>
#include "quick_menu.h"
#include "ui_theme.h"

#define SEG_DEG         (360 / QUICK_MENU_SEGMENTS)
#define SEG_START_DEG   270             /* ui_polar angle where item 0 begins (9 o'clock) */
#define SEG_GAP_PX      8       /* constant-width gap: parallel segment edges */
#define SEG_R_OUT       225
#define SEG_WIDTH       72
#define SEG_R_IN        (SEG_R_OUT - SEG_WIDTH)
#define LABEL_R         ((SEG_R_OUT + SEG_R_IN) / 2)
#define CENTER_R        70
#define AUTO_CLOSE_MS   10000
#define ANIM_MS         200
#define MAX_DEPTH       3

static const quick_menu_item_t *s_root;

static const char *label_of(const quick_menu_item_t *it)
{
    return ui_lang_en() && it->label_en ? it->label_en : it->label;
}
static const quick_menu_item_t *s_items;    /* current level */
static const quick_menu_item_t *s_stack[MAX_DEPTH];     /* parents of the current level */
static const char *s_names[MAX_DEPTH + 1];
static int s_depth;
static lv_obj_t *s_overlay;
static lv_obj_t *s_arc[QUICK_MENU_SEGMENTS];
static lv_obj_t *s_label[QUICK_MENU_SEGMENTS];
static lv_obj_t *s_center;
static lv_timer_t *s_close_timer;

void quick_menu_set_items(const quick_menu_item_t *items)
{
    s_root = items;
}

/* Colors from ui_pal every time - a toggle (night mode) may have just changed the palette */
static void refresh(void)
{
    lv_obj_set_style_bg_color(s_overlay, ui_pal.bg_bottom, 0);
    lv_obj_set_style_bg_color(s_center, ui_pal.ink, 0);
    lv_obj_set_style_border_color(s_center, ui_pal.main, 0);
    lv_obj_t *center_label = lv_obj_get_child(s_center, 0);
    lv_obj_set_style_text_color(center_label, ui_pal.main, 0);
    lv_label_set_text_fmt(center_label, "// %s\n%s", s_names[s_depth], s_depth ? LV_SYMBOL_LEFT : LV_SYMBOL_CLOSE);

    for (int i = 0; i < QUICK_MENU_SEGMENTS; i++) {
        const quick_menu_item_t *it = &s_items[i];
        lv_color_t arc, text;
        lv_opa_t opa;
        if (!it->label) {
            arc = ui_pal.secondary;
            opa = 20;
            text = ui_pal.secondary;
        } else if (it->submenu) {
            arc = ui_pal.main;
            opa = 120;
            text = ui_pal.main;
        } else if (!it->is_on) {
            arc = ui_pal.secondary;
            opa = 70;
            text = ui_pal.secondary;
        } else if (it->is_on()) {
            arc = ui_pal.main;
            opa = 230;
            text = ui_pal.ink;
        } else {
            arc = ui_pal.main;
            opa = 60;
            text = ui_pal.main;
        }
        lv_obj_set_style_arc_color(s_arc[i], arc, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(s_arc[i], opa, LV_PART_MAIN);
        lv_obj_set_style_text_color(s_label[i], text, 0);
        if (!it->label) {
            lv_label_set_text(s_label[i], "");
        } else if (it->submenu) {
            lv_label_set_text_fmt(s_label[i], "%s\n" LV_SYMBOL_RIGHT, label_of(it));
        } else if (it->value) {
            lv_label_set_text_fmt(s_label[i], "%s\n%s", label_of(it), it->value());
        } else {
            lv_label_set_text(s_label[i], label_of(it));
        }
    }
}

static void close_timer_cb(lv_timer_t *t)
{
    quick_menu_close();
}

/* Segment index under the touch point, -1 = centre, -2 = outside the ring */
static int hit_test(lv_point_t p)
{
    const float dx = p.x - UI_CENTER, dy = p.y - UI_CENTER;
    const float r = sqrtf(dx * dx + dy * dy);
    if (r < SEG_R_IN - 10) {
        return -1;
    }
    if (r > UI_CENTER) {
        return -2;
    }
    float deg = atan2f(dx, -dy) * 180.0f / (float)M_PI;     /* 0 = top, clockwise */
    deg = fmodf(deg - SEG_START_DEG + 720.0f, 360.0f);
    return (int)(deg / SEG_DEG) % QUICK_MENU_SEGMENTS;
}

static void click_cb(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    const int idx = hit_test(p);
    lv_timer_reset(s_close_timer);
    if (idx < 0) {
        if (s_depth > 0) {
            s_items = s_stack[--s_depth];       /* centre = back one level */
            refresh();
        } else {
            quick_menu_close();
        }
        return;
    }
    const quick_menu_item_t *it = &s_items[idx];
    if (!it->label) {
        return;
    }
    if (it->submenu) {
        if (s_depth < MAX_DEPTH) {
            s_stack[s_depth++] = s_items;
            s_names[s_depth] = label_of(it);
            s_items = it->submenu;
            refresh();
        }
        return;
    }
    if (!it->is_on) {
        quick_menu_close();         /* shortcut: close first so the action can open something on top */
        it->action();
        return;
    }
    it->action();
    if (s_overlay) {
        refresh();
    }
}

static void anim_opa(void *obj, int32_t v)
{
    lv_obj_set_style_opa(obj, v, 0);
}

static lv_obj_t *segment(int i)
{
    lv_obj_t *arc = lv_arc_create(s_overlay);
    lv_obj_set_size(arc, SEG_R_OUT * 2, SEG_R_OUT * 2);
    lv_obj_center(arc);
    /* lv_arc: 0 deg = 3 o'clock; ui_polar: 0 = 12 o'clock */
    const int start = SEG_START_DEG + i * SEG_DEG - 90;
    lv_arc_set_bg_angles(arc, start % 360, (start + SEG_DEG) % 360);      /* gaps are drawn over it */
    lv_obj_set_style_arc_width(arc, SEG_WIDTH, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    return arc;
}

void quick_menu_open(void)
{
    if (s_overlay || !s_root) {
        return;
    }
    s_items = s_root;
    s_depth = 0;
    s_names[0] = TR("MENU", "MENU");
    s_overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_overlay);
    lv_obj_set_size(s_overlay, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_style_bg_color(s_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_overlay, 215, 0);
    lv_obj_set_scrollable(s_overlay, false);
    lv_obj_set_gesture_bubble(s_overlay, false);     /* swipes must not reach the carousel / panel */
    lv_obj_add_event_cb(s_overlay, click_cb, LV_EVENT_SHORT_CLICKED, NULL);

    for (int i = 0; i < QUICK_MENU_SEGMENTS; i++) {
        s_arc[i] = segment(i);
        s_label[i] = ui_theme_label(s_overlay, &font_hud_18, ui_pal.secondary, "");
        lv_obj_set_style_text_align(s_label[i], LV_TEXT_ALIGN_CENTER, 0);
        const lv_point_t c = ui_polar(LABEL_R, SEG_START_DEG + i * SEG_DEG + SEG_DEG / 2.0f);
        lv_obj_align(s_label[i], LV_ALIGN_CENTER, c.x - UI_CENTER, c.y - UI_CENTER);
    }

    /* gaps between segments: bars of constant width along each boundary, so the edges stay parallel
       (an angular gap widens towards the rim) */
    static lv_point_precise_t gap_pts[QUICK_MENU_SEGMENTS][2];
    for (int i = 0; i < QUICK_MENU_SEGMENTS; i++) {
        const float deg = SEG_START_DEG + i * SEG_DEG;
        const lv_point_t a = ui_polar(SEG_R_IN - 4, deg), b = ui_polar(SEG_R_OUT + 4, deg);
        gap_pts[i][0] = (lv_point_precise_t){a.x, a.y};
        gap_pts[i][1] = (lv_point_precise_t){b.x, b.y};
        lv_obj_t *gap = lv_line_create(s_overlay);
        lv_obj_set_size(gap, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
        lv_line_set_points(gap, gap_pts[i], 2);
        lv_obj_set_style_line_width(gap, SEG_GAP_PX, 0);
        lv_obj_set_style_line_color(gap, lv_color_black(), 0);
        lv_obj_set_clickable(gap, false);
    }

    s_center = lv_obj_create(s_overlay);
    lv_obj_remove_style_all(s_center);
    lv_obj_set_size(s_center, CENTER_R * 2, CENTER_R * 2);
    lv_obj_center(s_center);
    lv_obj_set_style_radius(s_center, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_center, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_center, 2, 0);
    lv_obj_set_clickable(s_center, false);
    lv_obj_t *x = ui_theme_label(s_center, &font_hud_18, ui_pal.main, "");
    lv_obj_set_style_text_align(x, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(x);

    refresh();

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_overlay);
    lv_anim_set_exec_cb(&a, anim_opa);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a, ANIM_MS);
    lv_anim_start(&a);

    s_close_timer = lv_timer_create(close_timer_cb, AUTO_CLOSE_MS, NULL);
}

void quick_menu_tap_cb(lv_event_t *e)
{
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_NONE) {
        quick_menu_open();
    }
}

bool quick_menu_close(void)
{
    if (!s_overlay) {
        return false;
    }
    lv_timer_delete(s_close_timer);
    s_close_timer = NULL;
    lv_obj_delete(s_overlay);       /* also stops the open animation (var deleted) */
    s_overlay = NULL;
    return true;
}
