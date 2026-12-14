/**
 * @brief File Track
 * @version 0.1
 * @date 2022-05-18
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#include "track/audio_track.h"

#ifndef __LISTENAI_FILE_TRACK_H__
#define __LISTENAI_FILE_TRACK_H__

typedef struct file_track_s {
	audio_track_t base;
	/** 文件句柄 */
	FILE *m_fp;
	/** 写文件大小 */
	uint32_t m_write_len;
} file_track_t;

void file_track_build(file_track_t *track);

#endif