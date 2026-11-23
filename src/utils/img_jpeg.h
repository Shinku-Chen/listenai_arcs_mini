#ifndef IMG_JPEG_H
#define IMG_JPEG_H

#include <stdint.h>

int image_rgb565_to_jpeg(const uint8_t *rgb565, uint32_t len, int width, int height,
			 uint8_t **jpeg_data, uint32_t *jpeg_len);
/* Bytes of contiguous scratch space the hardware encoder needs for a frame of
 * this size. Zero when the build does not use the hardware encoder. */
uint32_t image_jpeg_workspace_size(int width, int height);
/* Returns -ENOMEM on hardware encoder allocation failure, -1 on other errors.
 * Same as image_rgb565_to_jpeg() but with caller-provided scratch space, so the
 * large contiguous block can be claimed before smaller buffers split the heap. */
int image_rgb565_to_jpeg_with_workspace(const uint8_t *rgb565, uint32_t len, int width, int height,
					uint8_t *workspace, uint32_t workspace_size,
					uint8_t **jpeg_data, uint32_t *jpeg_len);
/* CPU fallback: same resolution, software quality 1; no hardware workspace.
 * May take longer than the hardware path. Output uses image_jpeg_free(). */
int image_rgb565_to_jpeg_low_memory(const uint8_t *rgb565, uint32_t len,
                                   int width, int height, uint8_t **jpeg_data,
                                   uint32_t *jpeg_len);
void image_jpeg_free(void *jpeg);
#ifdef CONFIG_LISA_JPEG
/* Shared hardware codec lock for photo encoding and UI decoding.
 * Photo callers can explicitly release idle decoder scratch caches before
 * reserving a large contiguous encoding workspace. */
int image_jpeg_lock(void);
void image_jpeg_unlock(void);
#endif

#endif
