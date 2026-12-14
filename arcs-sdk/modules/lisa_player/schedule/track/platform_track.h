/**
 * @brief 平台相关Audio Track
 * @version 0.1
 * @date 2022-05-18
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_PLATFORM_TRACK_H__
#define __LISTENAI_PLATFORM_TRACK_H__

#include "audio_track.h"
#include <stdint.h>

typedef struct platform_track_s {
	audio_track_t base;

	void *usr_ctx;
} platform_track_t;

void platform_track_build(platform_track_t *track);

#endif