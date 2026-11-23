#ifndef LISA_UI_BUTTON_HINT_H
#define LISA_UI_BUTTON_HINT_H

#include "lvgl.h"

/* Physical function-key marker and its instructions share one visibility state. */
lv_obj_t *lisa_ui_button_hint_create(lv_obj_t *parent);
void lisa_ui_button_hint_show(lv_obj_t *obj, const char *text);
void lisa_ui_button_hint_hide(lv_obj_t *obj);

#endif
