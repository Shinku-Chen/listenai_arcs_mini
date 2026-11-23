#include "lisa_ui_button_hint.h"
#include "lisa_ui_fonts.h"

#if defined(CONFIG_BOARD_ARCS_MINI) && !defined(CONFIG_BOARD_ARCS_MINI_DOLL_V2)
#define MINI_BUTTON_HINT 1
#ifdef CONFIG_BOARD_ARCS_MINI3
#define KEY_MARKER_WIDTH 15
#define KEY_MARKER_HEIGHT 15
#else
/* Match Boot: keypad position 7, direction 4, with 9 px bottom clearance. */
#define KEY_MARKER_WIDTH 11
#define KEY_MARKER_HEIGHT 21
#endif
#else
LV_IMG_DECLARE(icons_icon_finger_png);
#endif

typedef struct {
    lv_obj_t obj;
    lv_obj_t *marker;
    lv_obj_t *label;
    lv_opa_t marker_opa;
} button_hint_t;

#ifdef MINI_BUTTON_HINT
static void button_hint_draw_marker(lv_event_t *event)
{
    const button_hint_t *hint = lv_event_get_user_data(event);
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target(event), &area);
#ifdef CONFIG_BOARD_ARCS_MINI3
    const lv_point_t points[] = {{area.x1, area.y1}, {area.x2, area.y1}, {area.x2, area.y2}};
#else
    const lv_point_t points[] = {{area.x1, (area.y1 + area.y2) / 2},
                                 {area.x2, area.y1}, {area.x2, area.y2}};
#endif
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_white();
    dsc.bg_opa = hint->marker_opa;
    lv_draw_triangle(lv_event_get_draw_ctx(event), &dsc, points);
}

static void button_hint_pulse(void *obj, int32_t opacity)
{
    button_hint_t *hint = obj;
    hint->marker_opa = (lv_opa_t)opacity;
    lv_obj_invalidate(hint->marker);
}

static void button_hint_start_pulse(lv_obj_t *obj)
{
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, obj);
    lv_anim_set_exec_cb(&anim, button_hint_pulse);
    lv_anim_set_values(&anim, LV_OPA_COVER, 96);
    lv_anim_set_time(&anim, 650);
    lv_anim_set_playback_time(&anim, 650);
    lv_anim_set_repeat_delay(&anim, 300);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in_out);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&anim);
}
#endif

static void button_hint_constructor(const lv_obj_class_t *class_p, lv_obj_t *obj)
{
    LV_UNUSED(class_p);
    button_hint_t *hint = (button_hint_t *)obj;
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, lv_pct(100), lv_pct(100));
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_HIDDEN);

#ifdef MINI_BUTTON_HINT
    hint->marker_opa = LV_OPA_COVER;
    hint->marker = lv_obj_create(obj);
    lv_obj_remove_style_all(hint->marker);
    lv_obj_set_size(hint->marker, KEY_MARKER_WIDTH, KEY_MARKER_HEIGHT);
    lv_obj_clear_flag(hint->marker, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(hint->marker, button_hint_draw_marker, LV_EVENT_DRAW_MAIN, hint);
#ifdef CONFIG_BOARD_ARCS_MINI3
    lv_obj_align(hint->marker, LV_ALIGN_TOP_RIGHT, 0, 0);
#else
    lv_obj_align(hint->marker, LV_ALIGN_BOTTOM_LEFT, 0, -9);
#endif
#else
    hint->marker = lv_img_create(obj);
    lv_img_set_src(hint->marker, &icons_icon_finger_png);
    lv_obj_align(hint->marker, LV_ALIGN_BOTTOM_LEFT, 0, -10);
#endif

    hint->label = lv_label_create(obj);
    lv_label_set_text_static(hint->label, "");
    lv_label_set_long_mode(hint->label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(hint->label, lv_color_white(), 0);
    lv_obj_set_style_text_font(hint->label, &lv_font_chinese_16, 0);
    lv_obj_set_style_text_align(hint->label, LV_TEXT_ALIGN_LEFT, 0);
#ifdef MINI_BUTTON_HINT
    lv_obj_set_width(hint->label, lv_pct(80));
    lv_obj_set_style_text_line_space(hint->label, 4, 0);
    /* The font's final ink rows extend below its nominal line height. */
    lv_obj_set_style_pad_bottom(hint->label, 4, 0);
    lv_obj_align(hint->label, LV_ALIGN_BOTTOM_MID, 0, -8);
#else
    lv_obj_set_width(hint->label, lv_pct(70));
    lv_obj_align_to(hint->label, hint->marker, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
#endif
}

static const lv_obj_class_t button_hint_class = {
    .base_class = &lv_obj_class,
    .instance_size = sizeof(button_hint_t),
    .constructor_cb = button_hint_constructor,
};

lv_obj_t *lisa_ui_button_hint_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_class_create_obj(&button_hint_class, parent);
    lv_obj_class_init_obj(obj);
    return obj;
}

void lisa_ui_button_hint_show(lv_obj_t *obj, const char *text)
{
    if (!obj || !lv_obj_has_class(obj, &button_hint_class)) {
        return;
    }
    button_hint_t *hint = (button_hint_t *)obj;
    lv_label_set_text(hint->label, text ? text : "");
#ifdef MINI_BUTTON_HINT
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        button_hint_start_pulse(obj);
    }
#endif
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(obj);
}

void lisa_ui_button_hint_hide(lv_obj_t *obj)
{
    if (obj) {
#ifdef MINI_BUTTON_HINT
        lv_anim_del(obj, button_hint_pulse);
#endif
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}
