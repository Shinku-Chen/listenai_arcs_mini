/* Application-owned asynchronous PNG decoding. No LVGL calls from the worker. */
#include "lisa_ui_png_async.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "png.h"
#include "esp_heap_caps.h"
#include <string.h>

struct lisa_ui_png_job {
    lv_img_dsc_t image;
    uint8_t *input, *pixels, *row;
    size_t size, offset;
    uint32_t budget_ms, rest_ms;
    TickType_t slice_start;
    int state;
    bool detached;
};
static QueueHandle_t jobs;
static bool occupied;

/* This project's public heap_caps_malloc/calloc traps on OOM. The base
 * allocator is the non-fatal implementation used by the SDK internally.
 * Decoder buffers belong to ordinary PSRAM, not LVGL's restricted PID2 pool. */
extern void *heap_caps_malloc_base(size_t size, uint32_t caps);
static void *try_alloc(size_t size)
{
    return heap_caps_malloc_base(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void *try_calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size) return NULL;
    void *p = try_alloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}

static void destroy_job(lisa_ui_png_job_t *j)
{
    heap_caps_free(j->row);
    heap_caps_free(j->pixels);
    heap_caps_free(j->input);
    heap_caps_free(j);
}

/* Cooperative checkpoints preserve libpng/zlib state across the sleep. A
 * checkpoint cannot interrupt a single libpng call. Wall spans include time
 * preempted by higher-priority tasks; they are not CPU execution time. */
static void checkpoint(lisa_ui_png_job_t *j)
{
    uint32_t elapsed = (xTaskGetTickCount() - j->slice_start) * portTICK_PERIOD_MS;
    if (elapsed >= j->budget_ms) {
        vTaskDelay(pdMS_TO_TICKS(j->rest_ms) + 1);
        j->slice_start = xTaskGetTickCount();
    }
}
static void read_memory(png_structp png, png_bytep dst, png_size_t n)
{
    lisa_ui_png_job_t *j = png_get_io_ptr(png);
    if (j->offset > j->size || n > j->size - j->offset) png_error(png, "truncated input");
    /* Bound each copy between checkpoints; libpng work itself is still
     * cooperative, never a hard real-time deadline. */
    while (n) {
        size_t chunk = n > 1024 ? 1024 : n;
        memcpy(dst, j->input + j->offset, chunk);
        j->offset += chunk;
        dst += chunk;
        n -= chunk;
        checkpoint(j);
    }
}
static png_voidp alloc_png(png_structp p, png_alloc_size_t n)
{
    (void)p;
    return try_alloc(n);
}
static void free_png(png_structp p, png_voidp ptr)
{
    (void)p;
    heap_caps_free(ptr);
}
static void convert_row(uint8_t *out, const uint8_t *in, unsigned width)
{
#if LV_COLOR_DEPTH != 16
#error Async PNG currently requires RGB565
#endif
    for (unsigned x = 0; x < width; x++) {
        uint8_t r=in[x*4], g=in[x*4+1], b=in[x*4+2], a=in[x*4+3];
        if (r <= 251) r += 4;
        if (g <= 253) g += 2;
        if (b <= 251) b += 4;
        lv_color_t c = lv_color_make(r,g,b);
        out[x*3]=c.full & 255;
        out[x*3+1]=c.full >> 8;
        out[x*3+2]=a;
    }
}
static bool decode(lisa_ui_png_job_t *j)
{
    png_structp png = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL,
                                               NULL, alloc_png, free_png);
    if (!png) return false;
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png, NULL, NULL); return false; }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, NULL);
        return false;
    }
    png_set_read_fn(png, j, read_memory);
    png_set_user_limits(png, 512, 512);
    png_read_info(png, info);
    unsigned w = png_get_image_width(png, info), h = png_get_image_height(png, info);
    int color = png_get_color_type(png, info), depth = png_get_bit_depth(png, info);
    if (depth == 16) png_set_strip_16(png);
    if (color == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    bool trns = png_get_valid(png, info, PNG_INFO_tRNS) != 0;
    if (trns) png_set_tRNS_to_alpha(png);
    if (color == PNG_COLOR_TYPE_GRAY || color == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    if (!(color & PNG_COLOR_MASK_ALPHA) && !trns) png_set_add_alpha(png, 255, PNG_FILLER_AFTER);
    int passes = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    if (!w || !h || png_get_rowbytes(png, info) != w * 4) png_error(png, "invalid RGBA size");
    /* Non-interlaced images need only one RGBA row plus the final RGB565+A
     * frame. Interlaced images retain RGBA until all Adam7 passes complete. */
    j->pixels = try_calloc(w * h, passes == 1 ? 3 : 4);
    if (!j->pixels) png_error(png, "out of memory");
    if (passes == 1) {
        j->row = try_alloc(w * 4);
        if (!j->row) png_error(png, "out of memory");
    }
    for (int pass = 0; pass < passes; pass++) {
        for (unsigned y = 0; y < h; y++) {
            uint8_t *row = passes == 1 ? j->row : j->pixels + y * w * 4;
            png_read_row(png, row, NULL);
            if (passes == 1) convert_row(j->pixels + y * w * 3, row, w);
            checkpoint(j);
        }
    }
    png_read_end(png, info);
    png_destroy_read_struct(&png, &info, NULL);
    if (passes != 1) {
        for (unsigned y = 0; y < h; y++) {
            /* Forward compaction is safe: 3*i never exceeds 4*i, and
             * convert_row loads all four source bytes before writing. */
            convert_row(j->pixels + y * w * 3, j->pixels + y * w * 4, w);
            checkpoint(j);
        }
    }
    heap_caps_free(j->row);
    j->row = NULL;
    j->image.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
    j->image.header.w = w;
    j->image.header.h = h;
    j->image.data_size = w*h*3;
    j->image.data = j->pixels;
    return true;
}
static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        lisa_ui_png_job_t *j;
        xQueueReceive(jobs, &j, portMAX_DELAY);
        TickType_t start = xTaskGetTickCount();
        j->slice_start = start;
        bool ok = decode(j);
        checkpoint(j);
        /* Always leave an input-processing gap before admitting another job. */
        vTaskDelay(pdMS_TO_TICKS(j->rest_ms) + 1);
        taskENTER_CRITICAL();
        bool detached = j->detached;
        j->state = ok ? 1 : -1;
        occupied = false;
        taskEXIT_CRITICAL();
        if (detached) destroy_job(j);
    }
}
bool lisa_ui_png_is_png(const lv_img_dsc_t *src)
{
    return src && src->data && src->data_size >= 8 &&
           memcmp(src->data, "\x89PNG\r\n\x1a\n", 8) == 0;
}
lisa_ui_png_job_t *lisa_ui_png_submit(const lv_img_dsc_t *src, uint32_t interval)
{
    if (!jobs) {
        jobs = xQueueCreate(1, sizeof(lisa_ui_png_job_t *));
        if (!jobs) return NULL;
        if (xTaskCreate(worker, "png.decode", 4096, NULL, 3, NULL) != pdPASS) {
            vQueueDelete(jobs); jobs = NULL; return NULL;
        }
    }
    taskENTER_CRITICAL();
    bool busy = occupied;
    if (!busy) occupied = true;
    taskEXIT_CRITICAL();
    if (busy) return NULL;
    lisa_ui_png_job_t *j = try_calloc(1, sizeof(*j));
    if (j) {
        j->size = src->data_size;
        j->input = try_alloc(j->size);
        if (j->input) {
            memcpy(j->input, src->data, j->size);
            if (interval == 0) interval = 100;
            j->budget_ms = interval >= 100 ? 80 : (interval * 4 / 5);
            if (!j->budget_ms) j->budget_ms = 1;
            j->rest_ms = interval >= 100 ? 20 : (interval - j->budget_ms);
            if (xQueueSend(jobs, &j, 0) == pdPASS) return j;
        }
        destroy_job(j);
    }
    taskENTER_CRITICAL(); occupied = false; taskEXIT_CRITICAL();
    return NULL;
}
int lisa_ui_png_result(lisa_ui_png_job_t *j, const lv_img_dsc_t **image)
{
    taskENTER_CRITICAL(); int state = j->state; taskEXIT_CRITICAL();
    if (state == 1) *image = &j->image;
    return state;
}
void lisa_ui_png_release(lisa_ui_png_job_t *j)
{
    if (!j) return;
    taskENTER_CRITICAL();
    bool done = j->state != 0;
    if (!done) j->detached = true;
    taskEXIT_CRITICAL();
    if (done) destroy_job(j);
}
