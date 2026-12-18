/*
 * Ring keyboard: non-clickable lv_arc segments + one clickable full-screen object whose tap is
 * mapped to a segment by angle and radius (same pattern as quick_menu.c). Centre buttons are
 * ordinary clickable objects on top of it.
 */
#include <math.h>
#include <string.h>
#include "ring_kb.h"
#include "ui_theme.h"

#define TEXT_MAX        64
#define MAX_SEGS        32
#define GROUPS          8
#define R_OUT           230
#define R_WIDTH         60
#define R_IN            (R_OUT - R_WIDTH)
#define LABEL_R         (R_OUT - R_WIDTH / 2)
#define GAP_DEG         1
#define FLASH_MS        150
#define SHOWN_CHARS     14      /* tail of the text shown in the centre */
#define BTN_W           74
#define BTN_H           42

typedef enum { SET_LOWER, SET_UPPER, SET_SYM, SET_CNT } charset_t;
static const char *const SETS[SET_CNT] = {
    "abcdefghijklmnopqrstuvwxyz",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
    "0123456789!@#$%&*-_.+=?/:;,()",
};

static bool s_grouped;                  /* layout survives between openings (RAM) */
static charset_t s_set;
static int s_group = -1;                /* expanded group in the GROUPS layout, -1 = none */

static lv_obj_t *s_root;
static lv_obj_t *s_text_label;
static lv_obj_t *s_btn_case, *s_btn_sym, *s_btn_layout;
static lv_obj_t *s_arc[MAX_SEGS];
static lv_obj_t *s_seg_label[MAX_SEGS];
static int s_seg_cnt;
static int s_flash = -1;
static lv_timer_t *s_flash_timer;

static char s_text[TEXT_MAX + 1];
static size_t s_max_len;
static ring_kb_done_cb_t s_done;
static void *s_user;

/* ---------- segments of the current view ---------- */

/* Segment i of the current view: its characters (1 = insert, more = group), NULL = "back" */
static int seg_chars(int i, char *out)
{
    const char *set = SETS[s_set];
    const int len = (int)strlen(set);
    if (!s_grouped) {
        out[0] = set[i];
        out[1] = '\0';
        return 1;
    }
    const int per = (len + GROUPS - 1) / GROUPS;
    if (s_group < 0) {
        const int start = i * per;
        const int n = start + per > len ? len - start : per;
        memcpy(out, set + start, n);
        out[n] = '\0';
        return n;
    }
    const int start = s_group * per;
    const int n = start + per > len ? len - start : per;
    if (i >= n) {
        out[0] = '\0';                  /* the last segment = back */
        return 0;
    }
    out[0] = set[start + i];
    out[1] = '\0';
    return 1;
}

static int view_seg_cnt(void)
{
    const int len = (int)strlen(SETS[s_set]);
    if (!s_grouped) {
        return len;
    }
    const int per = (len + GROUPS - 1) / GROUPS;
    if (s_group < 0) {
        return (len + per - 1) / per;
    }
    const int start = s_group * per;
    return (start + per > len ? len - start : per) + 1;
}

static float seg_deg(void)
{
    return 360.0f / s_seg_cnt;
}

static void style_segments(void)
{
    for (int i = 0; i < s_seg_cnt; i++) {
        char chars[8];
        const int n = seg_chars(i, chars);
        const bool flash = i == s_flash;
        lv_obj_set_style_arc_color(s_arc[i], n == 0 ? ui_pal.main : ui_pal.secondary, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(s_arc[i], flash ? 230 : n > 1 ? 90 : 55, LV_PART_MAIN);
        lv_obj_set_style_text_color(s_seg_label[i], flash ? ui_pal.ink : n == 0 ? ui_pal.main : ui_pal.secondary, 0);
    }
}

static void build_ring(void)
{
    for (int i = 0; i < s_seg_cnt; i++) {
        lv_obj_delete(s_arc[i]);
        lv_obj_delete(s_seg_label[i]);
    }
    s_seg_cnt = view_seg_cnt();
    s_flash = -1;
    const float deg = seg_deg();
    for (int i = 0; i < s_seg_cnt; i++) {
        lv_obj_t *arc = lv_arc_create(s_root);
        lv_obj_set_size(arc, R_OUT * 2, R_OUT * 2);
        lv_obj_center(arc);
        /* segment i centred at i*deg from 12 o'clock; lv_arc 0 deg = 3 o'clock */
        const int start = (int)lroundf(i * deg - deg / 2 + GAP_DEG - 90 + 720) % 360;
        const int end = (int)lroundf(i * deg + deg / 2 - GAP_DEG - 90 + 720) % 360;
        lv_arc_set_bg_angles(arc, start, end);
        lv_obj_set_style_arc_width(arc, R_WIDTH, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
        lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
        lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
        lv_obj_set_clickable(arc, false);
        s_arc[i] = arc;

        char chars[8];
        const int n = seg_chars(i, chars);
        const lv_font_t *font = n > 1 ? &font_hud_18 : s_seg_cnt > 20 ? &font_hud_24 : &font_hud_32;
        s_seg_label[i] = ui_theme_label(s_root, font, ui_pal.secondary,
                                        n == 0 ? LV_SYMBOL_LEFT : chars);
        const lv_point_t c = ui_polar(LABEL_R, i * deg);
        lv_obj_align(s_seg_label[i], LV_ALIGN_CENTER, c.x - UI_CENTER, c.y - UI_CENTER);
    }
    style_segments();
}

/* ---------- centre ---------- */

static void show_text(void)
{
    const size_t len = strlen(s_text);
    char buf[SHOWN_CHARS + 8];
    if (len > SHOWN_CHARS) {
        strcpy(buf, "..");
        strcat(buf, s_text + len - (SHOWN_CHARS - 2));
    } else {
        strcpy(buf, s_text);
    }
    strcat(buf, "_");
    lv_label_set_text(s_text_label, buf);
}

static void show_mode_buttons(void)
{
    lv_label_set_text(lv_obj_get_child(s_btn_case, 0), s_set == SET_UPPER ? "ABC" : "abc");
    lv_label_set_text(lv_obj_get_child(s_btn_sym, 0), s_set == SET_SYM ? "abc" : "123");
    lv_label_set_text(lv_obj_get_child(s_btn_layout, 0), s_grouped ? TR("GRUPY", "GROUPS") : TR("WSZYST", "ALL"));
}

static void insert(char c)
{
    const size_t len = strlen(s_text);
    if (len < s_max_len) {
        s_text[len] = c;
        s_text[len + 1] = '\0';
        show_text();
    }
}

static void flash_end_cb(lv_timer_t *t)
{
    s_flash = -1;
    if (s_root) {
        style_segments();
    }
}

static void flash(int i)
{
    s_flash = i;
    style_segments();
    lv_timer_reset(s_flash_timer);
    lv_timer_resume(s_flash_timer);
}

/* Segment index under the touch point, -1 = not on the ring */
static int hit_test(lv_point_t p)
{
    const float dx = p.x - UI_CENTER, dy = p.y - UI_CENTER;
    const float r = sqrtf(dx * dx + dy * dy);
    if (r < R_IN - 8 || r > UI_CENTER + 5) {
        return -1;
    }
    float deg = atan2f(dx, -dy) * 180.0f / (float)M_PI + seg_deg() / 2;    /* 0 = start of segment 0 */
    deg = fmodf(deg + 720.0f, 360.0f);
    return (int)(deg / seg_deg()) % s_seg_cnt;
}

static void ring_click_cb(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    const int i = hit_test(p);
    if (i < 0) {
        return;
    }
    char chars[8];
    const int n = seg_chars(i, chars);
    if (n == 1) {
        insert(chars[0]);
        if (s_grouped) {
            s_group = -1;               /* back to the groups after a character */
            build_ring();
        }
        flash(s_grouped ? -1 : i);
    } else if (n > 1) {
        s_group = i;
        build_ring();
    } else {
        s_group = -1;                   /* back */
        build_ring();
    }
}

static void finish(const char *text)
{
    static char result[TEXT_MAX + 1];
    ring_kb_done_cb_t done = s_done;
    void *user = s_user;
    if (text) {
        strcpy(result, text);
    }
    lv_timer_delete(s_flash_timer);
    s_flash_timer = NULL;
    lv_obj_delete(s_root);
    s_root = NULL;
    s_seg_cnt = 0;
    s_done = NULL;
    if (done) {
        done(text ? result : NULL, user);
    }
}

static void btn_cb(lv_event_t *e)
{
    const char *what = lv_event_get_user_data(e);
    if (strcmp(what, "case") == 0) {
        s_set = s_set == SET_LOWER ? SET_UPPER : SET_LOWER;
    } else if (strcmp(what, "sym") == 0) {
        s_set = s_set == SET_SYM ? SET_LOWER : SET_SYM;
    } else if (strcmp(what, "layout") == 0) {
        s_grouped = !s_grouped;
    } else if (strcmp(what, "del") == 0) {
        const size_t len = strlen(s_text);
        if (len) {
            s_text[len - 1] = '\0';
            show_text();
        }
        return;
    } else if (strcmp(what, "space") == 0) {
        insert(' ');
        return;
    } else if (strcmp(what, "ok") == 0) {
        finish(s_text);
        return;
    } else {
        finish(NULL);
        return;
    }
    s_group = -1;
    show_mode_buttons();
    build_ring();
}

static lv_obj_t *button(const char *text, const char *what, int32_t x, int32_t y, int32_t w)
{
    lv_obj_t *b = lv_obj_create(s_root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, BTN_H);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, ui_pal.secondary, 0);
    lv_obj_set_style_border_opa(b, 150, 0);
    lv_obj_set_style_bg_color(b, ui_pal.secondary, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, 120, LV_STATE_PRESSED);
    lv_obj_set_scrollable(b, false);
    lv_obj_set_gesture_bubble(b, false);
    lv_obj_add_event_cb(b, btn_cb, LV_EVENT_CLICKED, (void *)what);
    lv_obj_t *l = ui_theme_label(b, &font_hud_18, ui_pal.secondary, text);
    lv_obj_center(l);
    return b;
}

void ring_kb_open(const char *title, const char *initial, size_t max_len, ring_kb_done_cb_t done, void *user)
{
    ring_kb_close();
    s_done = done;
    s_user = user;
    s_max_len = max_len < TEXT_MAX ? max_len : TEXT_MAX;
    strncpy(s_text, initial ? initial : "", s_max_len);
    s_text[s_max_len] = '\0';
    s_set = SET_LOWER;
    s_group = -1;

    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, UI_SCREEN_SIZE, UI_SCREEN_SIZE);
    lv_obj_set_style_bg_color(s_root, ui_pal.bg_bottom, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(s_root, false);
    lv_obj_set_gesture_bubble(s_root, false);
    lv_obj_add_event_cb(s_root, ring_click_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t *t = ui_theme_label(s_root, &font_hud_18, ui_pal.main, "");
    lv_label_set_text_fmt(t, "// %s", title);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, 240);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -112);
    s_text_label = ui_theme_label(s_root, &font_hud_24, ui_pal.secondary, "");
    lv_obj_align(s_text_label, LV_ALIGN_CENTER, 0, -76);

    s_btn_case = button("abc", "case", -82, -26, BTN_W);
    s_btn_sym = button("123", "sym", 0, -26, BTN_W);
    button(LV_SYMBOL_BACKSPACE, "del", 82, -26, BTN_W);
    s_btn_layout = button(TR("WSZYST", "ALL"), "layout", -82, 24, BTN_W);
    button(TR("SPACJA", "SPACE"), "space", 0, 24, BTN_W);
    button("OK", "ok", 82, 24, BTN_W);
    button(LV_SYMBOL_CLOSE, "cancel", 0, 74, BTN_W);

    s_flash_timer = lv_timer_create(flash_end_cb, FLASH_MS, NULL);
    lv_timer_pause(s_flash_timer);

    show_text();
    show_mode_buttons();
    build_ring();
}

bool ring_kb_close(void)
{
    if (!s_root) {
        return false;
    }
    finish(NULL);
    return true;
}

bool ring_kb_is_open(void)
{
    return s_root != NULL;
}
