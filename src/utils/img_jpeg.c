#define TJE_IMPLEMENTATION
#define TJE_RGB565_INPUT
#include "tiny_jpeg.h"
#include "img_jpeg.h"
#include "sysheap.h"
#include "esp_heap_caps.h"
#include "lisa_log.h"
#include <string.h>
#include <stdbool.h>
#include <errno.h>
#ifdef CONFIG_LISA_JPEG
#include "lisa_jpeg.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

static SemaphoreHandle_t codec_mutex;

int image_jpeg_lock(void)
{
    taskENTER_CRITICAL();
    SemaphoreHandle_t mutex = codec_mutex;
    taskEXIT_CRITICAL();
    if (!mutex) {
        SemaphoreHandle_t candidate = xSemaphoreCreateMutex();
        if (!candidate) {
            return -1;
        }
        taskENTER_CRITICAL();
        if (!codec_mutex) {
            codec_mutex = candidate;
            candidate = NULL;
        }
        mutex = codec_mutex;
        taskEXIT_CRITICAL();
        if (candidate) {
            vSemaphoreDelete(candidate);
        }
    }
    return xSemaphoreTake(mutex, pdMS_TO_TICKS(2000)) == pdTRUE ? 0 : -1;
}

void image_jpeg_unlock(void)
{
    xSemaphoreGive(codec_mutex);
}

#endif

#define TAG "img_jpeg"

#ifndef CONFIG_LISA_JPEG
struct jpeg_write_context {
	uint8_t *buf;
	uint32_t total_size;
	uint32_t wrote;
    bool overflow;
};

static void jpeg_write(void *context, void *data, int size)
{
	struct jpeg_write_context *ctx = (struct jpeg_write_context *)context;
	if (!ctx || !data || size <= 0) {
		return;
	}

	uint32_t can_write = ctx->total_size - ctx->wrote;
    if ((uint32_t)size > can_write) {
        ctx->overflow = true;
        return;
    }
	can_write = can_write >= (uint32_t)size ? size : can_write;

	if (can_write > 0) {
		memcpy(ctx->buf + ctx->wrote, data, can_write);
		ctx->wrote += can_write;
	}
}

#endif

static void rgb565_to_rgb888(const uint16_t *rgb565, uint8_t *rgb888, uint32_t pixel_count)
{
	for (uint32_t i = 0; i < pixel_count; i++) {
		uint16_t pixel = rgb565[i];
		uint8_t r5 = (pixel >> 11) & 0x1F;
		uint8_t g6 = (pixel >> 5) & 0x3F;
		uint8_t b5 = pixel & 0x1F;

		rgb888[i * 3 + 0] = (r5 * 255 + 15) / 31;
		rgb888[i * 3 + 1] = (g6 * 255 + 31) / 63;
		rgb888[i * 3 + 2] = (b5 * 255 + 15) / 31;
	}
}

#ifdef CONFIG_LISA_JPEG
uint32_t image_jpeg_workspace_size(int width, int height)
{
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
        return 0;
    }

    /* Include the JPEG header and alignment for in-place DMA output. */
    uint32_t aligned_pixels = ((uint32_t)(width + 15) & ~15U) * ((uint32_t)(height + 15) & ~15U);
    return aligned_pixels * 12U + 1088U;
}

/* The MCU extraction stage consumes the RGB888 input before the hardware
 * writes the compressed stream, so one block holds the converted input and
 * then the encoded stream. */
static int jpeg_encode_hw_workspace(const uint8_t *rgb565, uint32_t pixel_count,
                                    int width, int height, uint8_t *workspace,
                                    uint32_t capacity, uint8_t **jpeg_data,
                                    uint32_t *jpeg_len)
{
    uint32_t size = 0;

    rgb565_to_rgb888((const uint16_t *)rgb565, workspace, pixel_count);

    if (image_jpeg_lock() != 0) {
        return -1;
    }
    lisa_jpeg_encoder_cfg_t cfg = {
        .width = width,
        .height = height,
        .input_format = LISA_JPEG_PIXEL_FORMAT_RGB888,
    };
    uint32_t ret = lisa_jpeg_encoder_bounded(workspace, workspace, capacity, &size, cfg);
    image_jpeg_unlock();
    if (ret != 0 || size == 0 || size > capacity) {
        LISA_LOGE(TAG, "Hardware JPEG encoding failed: %u", ret);
        return (int32_t)ret == -ENOMEM ? -ENOMEM : -1;
    }

    /* Keep only the compressed bytes alive while the network upload runs. */
    uint8_t *compact = heap_caps_aligned_alloc_try(4, size, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!compact) {
        LISA_LOGE(TAG, "Failed to allocate compact JPEG buffer");
        return -ENOMEM;
    }
    memcpy(compact, workspace, size);
    *jpeg_data = compact;
    *jpeg_len = size;
    return 0;
}
#else
uint32_t image_jpeg_workspace_size(int width, int height)
{
    /* The software encoder allocates its own buffers. */
    (void)width;
    (void)height;
    return 0;
}
#endif

/* The software writer bounds every write; unlike peripheral-flow DMA it
 * needs no worst-case contiguous output reservation. */
struct jpeg_soft_output {
    uint8_t *data;
    uint32_t size, capacity, limit;
    int error;
};

static void jpeg_soft_write(void *context, void *data, int size)
{
    struct jpeg_soft_output *out = context;
    if (out->error || size <= 0) return;
    if ((uint32_t)size > out->limit - out->size) {
        out->error = -ENOSPC;
        return;
    }
    uint32_t need = out->size + (uint32_t)size;
    if (need > out->capacity) {
        uint32_t capacity = out->capacity ? out->capacity * 2U : 16384U;
        if (capacity < need) capacity = need;
        if (capacity > out->limit) capacity = out->limit;
        uint8_t *next = heap_caps_aligned_alloc_try(4, capacity,
                                MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
        if (!next) { out->error = -ENOMEM; return; }
        if (out->size) memcpy(next, out->data, out->size);
        if (out->data) psram_free(out->data);
        out->data = next;
        out->capacity = capacity;
    }
    memcpy(out->data + out->size, data, (uint32_t)size);
    out->size = need;
}

int image_rgb565_to_jpeg_low_memory(const uint8_t *rgb565, uint32_t len,
                                   int width, int height, uint8_t **jpeg_data,
                                   uint32_t *jpeg_len)
{
    if (!rgb565 || !jpeg_data || !jpeg_len || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || len != (uint32_t)width * height * 2U)
        return -1;
    *jpeg_data = NULL;
    *jpeg_len = 0;
    uint32_t pixel_count = len / 2U;
    uint8_t *rgb888 = heap_caps_aligned_alloc_try(
        4, pixel_count * 3U, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!rgb888) {
        return -ENOMEM;
    }

    /* tiny_jpeg accepts RGB888/RGBA input only. Keep the pre-3.2 software
     * path semantics by converting the camera's RGB565 frame first. */
    rgb565_to_rgb888((const uint16_t *)rgb565, rgb888, pixel_count);
    struct jpeg_soft_output out = { .limit = (uint32_t)width * height * 12U + 1024U };
    int ok = tje_encode_with_func(jpeg_soft_write, &out, 1, width, height, 3, rgb888);
    psram_free(rgb888);
    if (!ok || out.error) {
        if (out.data) psram_free(out.data);
        return out.error ? out.error : -1;
    }
    *jpeg_data = out.data;
    *jpeg_len = out.size;
    return 0;
}

int image_rgb565_to_jpeg_with_workspace(const uint8_t *rgb565, uint32_t len, int width, int height,
                                        uint8_t *workspace, uint32_t workspace_size,
                                        uint8_t **jpeg_data, uint32_t *jpeg_len)
{
    if (!rgb565 || !jpeg_data || !jpeg_len || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || len != (uint32_t)width * (uint32_t)height * 2U) {
        LISA_LOGE(TAG, "Invalid parameters");
        return -1;
    }

    *jpeg_data = NULL;
    *jpeg_len = 0;

#ifdef CONFIG_LISA_JPEG
    uint32_t capacity = image_jpeg_workspace_size(width, height);
    if (!workspace || workspace_size < capacity) {
        LISA_LOGE(TAG, "JPEG workspace too small: %u < %u",
                  (unsigned)workspace_size, (unsigned)capacity);
        return -1;
    }
    return jpeg_encode_hw_workspace(rgb565, len / 2U, width, height, workspace, capacity,
                                    jpeg_data, jpeg_len);
#else
    (void)workspace;
    (void)workspace_size;
    return image_rgb565_to_jpeg(rgb565, len, width, height, jpeg_data, jpeg_len);
#endif
}

int image_rgb565_to_jpeg(const uint8_t *rgb565, uint32_t len, int width, int height,
                         uint8_t **jpeg_data, uint32_t *jpeg_len)
{
    if (!rgb565 || !jpeg_data || !jpeg_len || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || len != (uint32_t)width * (uint32_t)height * 2U) {
        LISA_LOGE(TAG, "Invalid parameters");
        return -1;
    }

    *jpeg_data = NULL;
    *jpeg_len = 0;
#ifdef CONFIG_LISA_JPEG
    uint32_t capacity = image_jpeg_workspace_size(width, height);
    uint8_t *workspace = heap_caps_aligned_alloc_try(4, capacity, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!workspace) {
        LISA_LOGE(TAG, "Failed to allocate JPEG buffer");
        return -ENOMEM;
    }
    int rc = image_rgb565_to_jpeg_with_workspace(rgb565, len, width, height, workspace,
                                                 capacity, jpeg_data, jpeg_len);
    psram_free(workspace);
    return rc;
#else
    uint32_t pixel_count = len / 2U;
	uint32_t jpeg_buf_size = width * height * 3 / 5;
	if (jpeg_buf_size < 1024) {
		jpeg_buf_size = 1024;
	}

	uint8_t *jpeg_buf = psram_malloc(jpeg_buf_size);
	if (!jpeg_buf) {
		LISA_LOGE(TAG, "Failed to allocate JPEG buffer");
		return -1;
	}

	struct jpeg_write_context ctx = {
		.buf = jpeg_buf,
		.total_size = jpeg_buf_size,
		.wrote = 0,
	};

	uint8_t *rgb888 = psram_malloc(pixel_count * 3);
	if (!rgb888) {
		psram_free(jpeg_buf);
		LISA_LOGE(TAG, "Failed to allocate RGB888 buffer");
		return -1;
	}
	rgb565_to_rgb888((const uint16_t *)rgb565, rgb888, pixel_count);
	int result = tje_encode_with_func(jpeg_write, &ctx, 1, width, height, 3, rgb888);
	psram_free(rgb888);

	if (result == 0 || ctx.overflow) {
		LISA_LOGE(TAG, "JPEG encoding failed");
		psram_free(jpeg_buf);
		return -1;
	}

	*jpeg_data = jpeg_buf;
	*jpeg_len = ctx.wrote;

	return 0;
#endif
}

void image_jpeg_free(void *jpeg)
{
	if (jpeg) {
		psram_free(jpeg);
	}
}
