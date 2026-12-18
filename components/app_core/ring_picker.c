#include "ring_picker.h"
#include "ui_theme.h"

typedef struct {
    ring_picker_cb_t cb;
    void *user;
} picker_t;

static void changed_cb(lv_event_t *e)
{
    lv_obj_t *arc = lv_event_get_target_obj(e);
    const picker_t *p = lv_event_get_user_data(e);
    if (p->cb) {
        p->cb(lv_arc_get_value(arc), p->user);
    }
}

static void delete_cb(lv_event_t *e)
{
    lv_free(lv_event_get_user_data(e));
}

lv_obj_t *ring_picker_create(lv_obj_t *parent, int32_t size, int max, ring_picker_cb_t cb, void *user)
{
    picker_t *p = lv_malloc(sizeof(picker_t));
    p->cb = cb;
    p->user = user;
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_rotation(arc, 270);              /* 0 at the top */
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, max - 1);
    lv_arc_set_change_rate(arc, 3600);          /* follow the finger, no slow-down */
    lv_obj_set_style_arc_width(arc, 22, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 22, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, ui_pal.bg_top, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, ui_pal.main, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(arc, ui_pal.secondary, LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, 4, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_SCROLL_CHAIN | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(arc, changed_cb, LV_EVENT_VALUE_CHANGED, p);
    lv_obj_add_event_cb(arc, delete_cb, LV_EVENT_DELETE, p);
    return arc;
}

void ring_picker_set(lv_obj_t *ring, int value, int max)
{
    lv_arc_set_range(ring, 0, max - 1);
    lv_arc_set_value(ring, value);
}

int ring_picker_get(lv_obj_t *ring)
{
    return lv_arc_get_value(ring);
}

void ring_picker_set_enabled(lv_obj_t *ring, bool enabled)
{
    if (enabled) {
        lv_obj_add_flag(ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(ring, LV_OPA_COVER, LV_PART_KNOB);
    } else {
        lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(ring, LV_OPA_TRANSP, LV_PART_KNOB);
    }
}
