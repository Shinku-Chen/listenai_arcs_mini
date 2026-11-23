#include "shell.h"

#if defined(CONFIG_APPLICATION_UI) && CONFIG_APPLICATION_UI && \
    defined(CONFIG_LV_USE_SNAPSHOT) && CONFIG_LV_USE_SNAPSHOT && \
    defined(CONFIG_ZLIB) && CONFIG_ZLIB
#include "FreeRTOS.h"
#include "semphr.h"
#include "adb_shell.h"
#include "lisa_log.h"
#include "lisa_mem.h"
#include "lisa_ui_invoke.h"
#include "extra/others/snapshot/lv_snapshot.h"
#include "lvgl.h"
#include "zlib.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

#define SCREENSHOT_TIMEOUT_MS 10000U

typedef struct {
    SemaphoreHandle_t done;
    SemaphoreHandle_t release;
    lv_img_dsc_t *snapshot;
    int status;
} screenshot_request_t;

static void put_u32_be(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value >> 24);
    dst[1] = (uint8_t)(value >> 16);
    dst[2] = (uint8_t)(value >> 8);
    dst[3] = (uint8_t)value;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, uint32_t size)
{
    while (size-- > 0U) {
        crc ^= *data++;
        for (unsigned bit = 0; bit < 8U; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (uint32_t)-(int32_t)(crc & 1U));
        }
    }
    return crc;
}

static uint32_t png_chunk(uint8_t *dst, const char type[4], const uint8_t *data, uint32_t size)
{
    put_u32_be(dst, size);
    memcpy(dst + 4U, type, 4U);
    if (size > 0U) {
        memcpy(dst + 8U, data, size);
    }
    put_u32_be(dst + 8U + size,
               crc32_update(0xFFFFFFFFU, dst + 4U, size + 4U) ^ 0xFFFFFFFFU);
    return size + 12U;
}

static void screenshot_ui_worker(void *arg, uint32_t len)
{
    screenshot_request_t *request = *(screenshot_request_t **)arg;
    (void)len;
    request->status = -1;
    request->snapshot = lv_snapshot_take(lv_scr_act(), LV_IMG_CF_TRUE_COLOR);
    if (request->snapshot != NULL && request->snapshot->data != NULL) {
        request->status = 0;
    }
    xSemaphoreGive(request->done);
    xSemaphoreTake(request->release, portMAX_DELAY);
    if (request->snapshot != NULL) {
        lv_snapshot_free(request->snapshot);
    }
    vSemaphoreDelete(request->done);
    vSemaphoreDelete(request->release);
    lisa_mem_free(request);
}

static int snapshot_to_png(const lv_img_dsc_t *snapshot, uint8_t **png_out, uint32_t *size_out)
{
    if (snapshot == NULL || snapshot->data == NULL || png_out == NULL || size_out == NULL ||
        snapshot->header.cf != LV_IMG_CF_TRUE_COLOR || snapshot->header.w == 0U ||
        snapshot->header.h == 0U) {
        return -1;
    }

    uint32_t width = snapshot->header.w;
    uint32_t height = snapshot->header.h;
    if (width > (UINT32_MAX - 1U) / 3U) {
        return -1;
    }
    uint32_t row_size = 1U + width * 3U;
    if (height > UINT32_MAX / row_size) {
        return -1;
    }
    uint32_t raw_size = row_size * height;
    uLongf compressed_size = compressBound(raw_size);
    if (compressed_size > UINT32_MAX - 57U) {
        return -1;
    }

    uint8_t *raw = lisa_mem_alloc(raw_size);
    uint8_t *compressed = lisa_mem_alloc((size_t)compressed_size);
    uint8_t *png = lisa_mem_alloc(8U + 25U + 12U + (uint32_t)compressed_size + 12U);
    if (raw == NULL || compressed == NULL || png == NULL) {
        lisa_mem_free(raw);
        lisa_mem_free(compressed);
        lisa_mem_free(png);
        return -1;
    }

    const lv_color_t *pixels = (const lv_color_t *)snapshot->data;
    uint32_t offset = 0U;
    for (uint32_t y = 0U; y < height; ++y) {
        raw[offset++] = 0U;
        for (uint32_t x = 0U; x < width; ++x) {
            lv_color32_t color = { .full = lv_color_to32(pixels[y * width + x]) };
            raw[offset++] = LV_COLOR_GET_R32(color);
            raw[offset++] = LV_COLOR_GET_G32(color);
            raw[offset++] = LV_COLOR_GET_B32(color);
        }
    }
    if (compress2(compressed, &compressed_size, raw, raw_size, Z_BEST_SPEED) != Z_OK) {
        lisa_mem_free(raw);
        lisa_mem_free(compressed);
        lisa_mem_free(png);
        return -1;
    }

    static const uint8_t signature[] = {0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU};
    memcpy(png, signature, sizeof(signature));
    uint32_t png_offset = sizeof(signature);
    uint8_t ihdr[13] = {0};
    put_u32_be(ihdr, width);
    put_u32_be(ihdr + 4U, height);
    ihdr[8] = 8U;
    ihdr[9] = 2U;
    png_offset += png_chunk(png + png_offset, "IHDR", ihdr, sizeof(ihdr));
    png_offset += png_chunk(png + png_offset, "IDAT", compressed, (uint32_t)compressed_size);
    png_offset += png_chunk(png + png_offset, "IEND", NULL, 0U);

    lisa_mem_free(raw);
    lisa_mem_free(compressed);
    *png_out = png;
    *size_out = png_offset;
    return 0;
}

static int screencap_cmd(int argc, char **argv)
{
    (void)argv;
    if (argc > 2) {
        shellPrint(shellGetCurrent(), "Usage: screencap\r\n");
        return -1;
    }

    screenshot_request_t *request = lisa_mem_alloc(sizeof(*request));
    if (request == NULL) {
        return -1;
    }
    memset(request, 0, sizeof(*request));
    request->done = xSemaphoreCreateBinary();
    request->release = xSemaphoreCreateBinary();
    screenshot_request_t *request_ptr = request;
    if (request->done == NULL || request->release == NULL ||
        lisa_ui_invoke_ui_delayed(screenshot_ui_worker, &request_ptr, sizeof(request_ptr), 0) != 0) {
        if (request->done != NULL) {
            vSemaphoreDelete(request->done);
        }
        if (request->release != NULL) {
            vSemaphoreDelete(request->release);
        }
        lisa_mem_free(request);
        return -1;
    }

    int ret = -1;
    if (xSemaphoreTake(request->done, pdMS_TO_TICKS(SCREENSHOT_TIMEOUT_MS)) == pdTRUE) {
        if (request->status == 0 && request->snapshot != NULL) {
            uint8_t *png = NULL;
            uint32_t png_size = 0U;
            lisa_log_backend_pause("adb_shell");
            if (snapshot_to_png(request->snapshot, &png, &png_size) == 0 && png_size <= (uint32_t)INT_MAX) {
                ret = adb_shell_write_binary(png, (int)png_size);
            }
            lisa_mem_free(png);
            lisa_log_backend_resume("adb_shell");
        }
        xSemaphoreGive(request->release);
    } else {
        xSemaphoreGive(request->release);
    }
    return ret;
}
#else
static int screencap_cmd(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    shellPrint(shellGetCurrent(), "screencap is unavailable\r\n");
    return -1;
}
#endif

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                     SHELL_CMD_DISABLE_RETURN,
                 screencap, screencap_cmd, capture current LVGL screen as PNG);
