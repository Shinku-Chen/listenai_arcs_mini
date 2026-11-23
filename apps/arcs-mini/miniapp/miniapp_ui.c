#include "miniapp.h"
#include "miniapp_draw.h"

#if MINIAPP_HAS_SCREEN

#include "miniapp_ai.h"

#include <string.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "alarm_ring.h"
#include "lisa_mem.h"
#include "lisa_ui.h"
#include "lisa_ui_fonts.h"
#include "lisa_ui_invoke.h"
#include "lisa_ui_nav_scr.h"
#include "lisa_ui_nav_scr_ids.h"
#include "lvgl.h"
#include "models/model_voice.h"
#include "views/lisa_ui_llm_primary.h"
#include "semphr.h"
#include "task.h"

typedef struct {
    lv_obj_t *root;
    lv_timer_t *render_timer;
    lv_obj_t *camera_view;
    uint32_t camera_image_id;
    uint32_t applied_sequence;
} miniapp_page_t;

static miniapp_page_t *s_page;
static SemaphoreHandle_t s_nav_done;
static int s_nav_result;
static uint32_t s_nav_generation;
static uint32_t s_nav_completed;
static SemaphoreHandle_t s_scene_lock;
// Keep command buffers in PSRAM; no per-command LVGL objects are allocated.
static miniapp_scene_t *s_pending_scene;
static miniapp_scene_t *s_render_scene;
static uint32_t s_camera_image_id;
static uint32_t s_camera_countdown;
static uint16_t s_camera_width, s_camera_height;
static bool s_camera_visible;
static bool s_camera_rendered;
static uint32_t s_camera_closed_sequence;
static uint32_t s_scene_sequence;
static uint32_t s_applied_sequence;
static bool s_page_open;
static bool s_status_bar_enabled;
static bool s_status_bar_visible = true;
static void miniapp_status_bar_layout_worker(void *arg, uint32_t len);

static bool miniapp_status_bar_active(void)
{
    return s_status_bar_enabled && s_status_bar_visible;
}

static void miniapp_apply_page_layout(miniapp_page_t *page)
{
    if (!page || !page->root) return;
    const lv_coord_t top = miniapp_status_bar_active() ? MINIAPP_STATUS_BAR_HEIGHT : 0;
    lv_obj_set_pos(page->root, 0, top);
    lv_obj_set_size(page->root, MINIAPP_SCREEN_WIDTH,
                    MINIAPP_SCREEN_HEIGHT - top);
}

static void miniapp_draw_event(lv_event_t *event)
{
    lv_obj_t *obj = lv_event_get_target(event);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    miniapp_draw_scene(lv_event_get_draw_ctx(event), s_render_scene, area.x1, area.y1);
}

/* Resolve the frame only while drawing. The camera worker may release its
 * buffers before the UI timer hides the preview; LVGL must never retain a
 * pointer into that storage. The image lock also protects buffer swaps. */
static void miniapp_camera_draw_event(lv_event_t *event)
{
    miniapp_page_t *page = lv_event_get_user_data(event);
    miniapp_ai_image_lock();
    const lv_img_dsc_t *image = miniapp_ai_image_get(page->camera_image_id);
    if (image) {
        lv_area_t area;
        lv_obj_get_coords(lv_event_get_target(event), &area);
        lv_draw_img_dsc_t dsc;
        lv_draw_img_dsc_init(&dsc);
        lv_draw_img(lv_event_get_draw_ctx(event), &dsc, &area, image);
    }
    miniapp_ai_image_unlock();
}

static void miniapp_camera_view_update(miniapp_page_t *page, uint32_t image_id,
                                       uint32_t countdown, uint16_t width, uint16_t height)
{
    if (!page->camera_view) {
        /* This is a child view of the miniapp page, not a navigation to home. */
        page->camera_view = lisa_ui_llm_primary_create(lv_obj_get_parent(page->root));
        lisa_ui_llm_primary_t *view = (lisa_ui_llm_primary_t *)page->camera_view;
        lisa_ui_llm_primary_set_status_icons_visible(page->camera_view, false);
        lisa_ui_llm_primary_set_status_text(page->camera_view, "拍照预览");
        lv_obj_add_flag(view->emoji_anim, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(view->img, LV_OBJ_FLAG_FLOATING);
        lv_obj_clear_flag(view->img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(view->img, miniapp_camera_draw_event, LV_EVENT_DRAW_MAIN, page);
    }
    page->camera_image_id = image_id;
    lisa_ui_llm_primary_t *view = (lisa_ui_llm_primary_t *)page->camera_view;
    lv_obj_set_size(view->img, width, height);
    lisa_ui_llm_primary_camera_frame_align(page->camera_view);
    if (countdown) {
        char content[64];
        snprintf(content, sizeof(content), "\n%u秒后自动拍照", (unsigned)countdown);
        lisa_ui_llm_primary_set_content_text(page->camera_view, content);
        lv_obj_set_style_translate_y(view->content_label, 6, LV_PART_MAIN);
        lisa_ui_llm_primary_button_hint_hide(page->camera_view);
    } else {
        lisa_ui_llm_primary_set_content_text(page->camera_view, "");
        lv_obj_set_style_translate_y(view->content_label, 0, LV_PART_MAIN);
        lisa_ui_llm_primary_button_hint_show(page->camera_view, "单击：拍照\n长按：取消");
    }
    lv_obj_add_flag(page->root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(view->img);
}

static void miniapp_render_timer_cb(lv_timer_t *timer)
{
    miniapp_page_t *page = timer ? timer->user_data : NULL;
    if (!page || !s_render_scene || !s_pending_scene || !s_scene_lock || xSemaphoreTake(s_scene_lock, 0) != pdTRUE) {
        return;
    }
    uint32_t sequence = s_scene_sequence;
    if (sequence == page->applied_sequence) {
        xSemaphoreGive(s_scene_lock);
        return;
    }
    bool camera_visible = s_camera_visible;
    uint32_t image_id = s_camera_image_id, countdown = s_camera_countdown;
    uint16_t width = s_camera_width, height = s_camera_height;
    lv_area_t damage;
    bool changed = miniapp_scene_damage(s_render_scene, s_pending_scene, &damage);
    miniapp_scene_copy(s_render_scene, s_pending_scene);
    xSemaphoreGive(s_scene_lock);
    page->applied_sequence = sequence;
    if (camera_visible) {
        miniapp_camera_view_update(page, image_id, countdown, width, height);
        lv_refr_now(lv_obj_get_disp(page->root));
    } else if (page->camera_view) {
        lv_obj_del(page->camera_view);
        page->camera_view = NULL;
        page->camera_image_id = 0;
        lv_obj_clear_flag(page->root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(page->root);
        lv_refr_now(lv_obj_get_disp(page->root));
    } else if (changed) {
        lv_area_t coords;
        lv_obj_get_coords(page->root, &coords);
        damage.x1 += coords.x1;
        damage.x2 += coords.x1;
        damage.y1 += coords.y1;
        damage.y2 += coords.y1;
        lv_obj_invalidate_area(page->root, &damage);
        lv_refr_now(lv_obj_get_disp(page->root));
    }
    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    s_camera_rendered = camera_visible;
    s_applied_sequence = sequence;
    xSemaphoreGive(s_scene_lock);
}

static int miniapp_page_open(const struct lisa_ui_nav_scr *scr, void **data)
{
    (void)scr;
    miniapp_page_t *page = lisa_ui_malloc(sizeof(*page));
    if (!page) {
        return -1;
    }
    memset(page, 0, sizeof(*page));
    page->root = lv_obj_create(lv_scr_act());
    if (!page->root) {
        lisa_ui_free(page);
        return -1;
    }
    lv_obj_clear_flag(page->root, LV_OBJ_FLAG_SCROLLABLE);
    miniapp_apply_page_layout(page);
    lv_obj_set_style_pad_all(page->root, 0, 0);
    lv_obj_set_style_border_width(page->root, 0, 0);
    lv_obj_set_style_radius(page->root, 0, 0);
    lv_obj_set_style_bg_color(page->root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(page->root, LV_OPA_COVER, 0);

    lv_obj_add_event_cb(page->root, miniapp_draw_event, LV_EVENT_DRAW_MAIN, NULL);
    lv_timer_t *refresh = _lv_disp_get_refr_timer(lv_obj_get_disp(page->root));
    page->render_timer = lv_timer_create(miniapp_render_timer_cb,
                                        refresh ? refresh->period : LV_DISP_DEF_REFR_PERIOD, page);
    if (!page->render_timer) {
        lv_obj_del(page->root);
        lisa_ui_free(page);
        return -1;
    }
    s_page = page;
    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    s_page_open = true;
    xSemaphoreGive(s_scene_lock);
    lv_timer_ready(page->render_timer);
    model_voice_on();
    *data = page;
    return 0;
}

static int miniapp_page_close(const struct lisa_ui_nav_scr *scr, void *data)
{
    (void)scr;
    miniapp_page_t *page = data;
    s_page = NULL;
    if (page) {
        if (page->render_timer) {
            lv_timer_del(page->render_timer);
            page->render_timer = NULL;
        }
        if (page->camera_view) lv_obj_del(page->camera_view);
        if (page->root) {
            lv_obj_del(page->root);
        }
        lisa_ui_free(page);
    }
    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    s_page_open = false;
    s_camera_rendered = false;
    xSemaphoreGive(s_scene_lock);
    miniapp_runtime_ui_closed();
    return 0;
}

static int miniapp_page_pause(const struct lisa_ui_nav_scr *scr, void *data)
{
    (void)scr;
    miniapp_page_t *page = data;
    lv_timer_pause(page->render_timer);
    lv_obj_add_flag(page->root, LV_OBJ_FLAG_HIDDEN);
    if (page->camera_view) lv_obj_add_flag(page->camera_view, LV_OBJ_FLAG_HIDDEN);
    return 0;
}

static int miniapp_page_resume(const struct lisa_ui_nav_scr *scr, void *data)
{
    (void)scr;
    miniapp_page_t *page = data;
    if (page->camera_view) lv_obj_clear_flag(page->camera_view, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(page->root, LV_OBJ_FLAG_HIDDEN);
    lv_timer_resume(page->render_timer);
    lv_timer_ready(page->render_timer);
    model_voice_on();
    return 0;
}

static const struct lisa_ui_nav_scr s_miniapp_nav_scr = {
    .unique_id = LISA_UI_NAV_SCR_ID_MINIAPP,
    .open = miniapp_page_open,
    .close = miniapp_page_close,
    .pause = miniapp_page_pause,
    .resume = miniapp_page_resume,
};

static void miniapp_nav_open_worker(void *arg, uint32_t len)
{
    if (!arg || len != sizeof(uint32_t)) return;
    uint32_t generation = *(uint32_t *)arg;
    taskENTER_CRITICAL();
    bool current = generation == s_nav_generation;
    taskEXIT_CRITICAL();
    if (!current) return;
    int result;
    if (alarm_ring_is_active() || lv_disp_get_hor_res(NULL) != MINIAPP_SCREEN_WIDTH ||
        lv_disp_get_ver_res(NULL) != MINIAPP_SCREEN_HEIGHT) {
        result = -1;
    } else if (lisa_ui_nav_scr_get_top_id() == LISA_UI_NAV_SCR_ID_MINIAPP) {
        result = 0;
    } else {
        result = lisa_ui_nav_scr_nav_to(LISA_UI_NAV_SCR_ID_MINIAPP);
    }
    if (result == 0 && s_page) {
        /* home_nav_scr_pause() may have queued model_voice_off() before the
         * miniapp page was opened. Re-assert the miniapp foreground voice
         * state after navigation so that queued UI lifecycle work cannot
         * leave can_wakeup disabled. */
        model_voice_on();
        miniapp_render_timer_cb(s_page->render_timer);
    }
    taskENTER_CRITICAL();
    s_nav_completed = generation;
    s_nav_result = result;
    taskEXIT_CRITICAL();
    xSemaphoreGive(s_nav_done);
}

static void miniapp_nav_close_worker(void *arg, uint32_t len)
{
    (void)arg;
    (void)len;
    if (!miniapp_is_active() && lisa_ui_nav_scr_get_top_id() == LISA_UI_NAV_SCR_ID_MINIAPP) {
        (void)lisa_ui_nav_scr_nav_default();
    }
}

int miniapp_ui_init(void)
{
    if (s_scene_lock) return 0;
    s_nav_done = xSemaphoreCreateBinary();
    if (!s_nav_done) {
        return -1;
    }
    s_pending_scene = lisa_mem_calloc(1, sizeof(*s_pending_scene));
    s_render_scene = lisa_mem_calloc(1, sizeof(*s_render_scene));
    if (!s_pending_scene || !s_render_scene) {
        lisa_mem_free(s_pending_scene);
        lisa_mem_free(s_render_scene);
        s_pending_scene = NULL;
        s_render_scene = NULL;
        vSemaphoreDelete(s_nav_done);
        s_nav_done = NULL;
        return -1;
    }
    s_scene_lock = xSemaphoreCreateMutex();
    if (!s_scene_lock) {
        lisa_mem_free(s_pending_scene);
        lisa_mem_free(s_render_scene);
        s_pending_scene = NULL;
        s_render_scene = NULL;
        vSemaphoreDelete(s_nav_done);
        s_nav_done = NULL;
        return -1;
    }
    int result = lisa_ui_nav_scr_add(&s_miniapp_nav_scr);
    if (result != 0) {
        vSemaphoreDelete(s_scene_lock);
        vSemaphoreDelete(s_nav_done);
        lisa_mem_free(s_pending_scene);
        lisa_mem_free(s_render_scene);
        s_scene_lock = NULL;
        s_nav_done = NULL;
        s_pending_scene = s_render_scene = NULL;
    }
    return result;
}

void miniapp_ui_set_status_bar_enabled(bool enabled)
{
    taskENTER_CRITICAL();
    s_status_bar_enabled = enabled;
    s_status_bar_visible = true;
    taskEXIT_CRITICAL();
    if (s_page) {
        (void)lisa_ui_invoke_ui_delayed(miniapp_status_bar_layout_worker, NULL, 0, 0);
    }
}

bool miniapp_ui_status_bar_enabled(void)
{
    return s_status_bar_enabled && s_status_bar_visible;
}

static void miniapp_status_bar_layout_worker(void *arg, uint32_t len)
{
    (void)arg;
    (void)len;
    miniapp_apply_page_layout(s_page);
    if (s_page && s_page->root) {
        lv_obj_invalidate(s_page->root);
        lv_refr_now(lv_obj_get_disp(s_page->root));
    }
}

void miniapp_ui_set_status_bar_visible(bool visible)
{
    taskENTER_CRITICAL();
    s_status_bar_visible = visible;
    taskEXIT_CRITICAL();
    if (s_page) {
        (void)lisa_ui_invoke_ui_delayed(miniapp_status_bar_layout_worker, NULL, 0, 0);
    }
}

int miniapp_ui_open(void)
{
    taskENTER_CRITICAL();
    uint32_t generation = ++s_nav_generation;
    taskEXIT_CRITICAL();
    (void)xSemaphoreTake(s_nav_done, 0);
    if (lisa_ui_invoke_ui_delayed(miniapp_nav_open_worker, &generation, sizeof(generation), 0) != 0) {
        return -1;
    }
    TickType_t start = xTaskGetTickCount();
    TickType_t remaining = pdMS_TO_TICKS(2000);
    while (xSemaphoreTake(s_nav_done, remaining) == pdTRUE) {
        taskENTER_CRITICAL();
        bool completed = s_nav_completed == generation;
        int result = s_nav_result;
        taskEXIT_CRITICAL();
        if (completed) return result;
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed >= pdMS_TO_TICKS(2000)) break;
        remaining = pdMS_TO_TICKS(2000) - elapsed;
    }
    taskENTER_CRITICAL();
    ++s_nav_generation; /* Cancel an open that has not reached the UI yet. */
    taskEXIT_CRITICAL();
    return -1;
}

int miniapp_ui_close(void)
{
    s_status_bar_enabled = false;
    s_status_bar_visible = true;
    return lisa_ui_invoke_ui_delayed(miniapp_nav_close_worker, NULL, 0, 0);
}

int miniapp_ui_present(const miniapp_scene_t *scene)
{
    if (!scene || !s_pending_scene || !s_scene_lock) {
        return -1;
    }

    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    miniapp_scene_copy(s_pending_scene, scene);
    s_scene_sequence++;
    xSemaphoreGive(s_scene_lock);
    return 0;
}

int miniapp_ui_wait_frame(uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    do {
        xSemaphoreTake(s_scene_lock, portMAX_DELAY);
        bool ready = s_page_open && s_applied_sequence == s_scene_sequence;
        xSemaphoreGive(s_scene_lock);
        if (ready) {
            return 0;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    } while (xTaskGetTickCount() - start < pdMS_TO_TICKS(timeout_ms));
    return -1;
}

/* Publish camera state only; all native widgets are owned by the UI task.
 * App presents keep updating s_pending_scene while the preview covers it. */
void miniapp_ui_camera_present(uint32_t image_id, uint32_t countdown)
{
    if (!s_scene_lock) return;
    uint16_t width = 0, height = 0;
    if (image_id) {
        miniapp_ai_image_lock();
        const lv_img_dsc_t *image = miniapp_ai_image_get(image_id);
        if (image) {
            width = image->header.w;
            height = image->header.h;
        }
        miniapp_ai_image_unlock();
        if (!width || !height) return;
    }
    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    s_camera_image_id = image_id;
    s_camera_countdown = countdown;
    s_camera_width = width;
    s_camera_height = height;
    if (image_id) {
        s_camera_visible = true;
        ++s_scene_sequence;
    } else if (s_camera_visible) {
        s_camera_visible = false;
        s_camera_closed_sequence = ++s_scene_sequence;
    }
    xSemaphoreGive(s_scene_lock);
}

bool miniapp_ui_camera_restored(void)
{
    if (!s_scene_lock) return true;
    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    bool restored = !s_camera_visible && !s_camera_rendered &&
        (int32_t)(s_applied_sequence - s_camera_closed_sequence) >= 0;
    xSemaphoreGive(s_scene_lock);
    return restored;
}

static bool scene_uses_image(const miniapp_scene_t *scene, uint32_t id)
{
    for (unsigned i = 0; scene && i < scene->image_count; ++i)
        if (scene->images[i].image_id == id) return true;
    return false;
}

bool miniapp_ui_image_in_use(uint32_t image_id)
{
    if (!s_scene_lock) return false;
    xSemaphoreTake(s_scene_lock, portMAX_DELAY);
    bool used = s_page_open && (scene_uses_image(s_pending_scene, image_id) ||
                               scene_uses_image(s_render_scene, image_id) ||
                               (s_camera_visible && s_camera_image_id == image_id));
    xSemaphoreGive(s_scene_lock);
    return used;
}
#else
void miniapp_ui_camera_present(uint32_t image_id, uint32_t countdown) { (void)image_id; (void)countdown; }
bool miniapp_ui_camera_restored(void) { return true; }
bool miniapp_ui_image_in_use(uint32_t image_id) { (void)image_id; return false; }
int miniapp_ui_init(void) { return 0; }
int miniapp_ui_open(void) { return 0; }
int miniapp_ui_close(void) { return 0; }
int miniapp_ui_present(const miniapp_scene_t *scene) { (void)scene; return -1; }
int miniapp_ui_wait_frame(uint32_t timeout_ms) { (void)timeout_ms; return 0; }
void miniapp_ui_set_status_bar_enabled(bool enabled) { (void)enabled; }
void miniapp_ui_set_status_bar_visible(bool visible) { (void)visible; }
bool miniapp_ui_status_bar_enabled(void) { return false; }
#endif
