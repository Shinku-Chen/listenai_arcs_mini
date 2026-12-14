#ifndef LISA_DEMUX_HOST_FREERTOS_H
#define LISA_DEMUX_HOST_FREERTOS_H

#include <stddef.h>
#include <stdint.h>

typedef uint32_t StackType_t;

typedef struct {
	max_align_t alignment;
	unsigned char storage[256];
} StaticTask_t;

#endif
