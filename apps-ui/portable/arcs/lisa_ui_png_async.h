#pragma once
#include "lvgl.h"
typedef struct lisa_ui_png_job lisa_ui_png_job_t;
bool lisa_ui_png_is_png(const lv_img_dsc_t *src);
lisa_ui_png_job_t *lisa_ui_png_submit(const lv_img_dsc_t *src, uint32_t interval);
/* 0 pending, 1 ready, -1 failed; called only from the UI worker. */
int lisa_ui_png_result(lisa_ui_png_job_t *job, const lv_img_dsc_t **image);
void lisa_ui_png_release(lisa_ui_png_job_t *job);
