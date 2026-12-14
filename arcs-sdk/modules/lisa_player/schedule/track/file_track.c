
#include "file_track.h"
#include <player_log.h>
#include <lisa_thread.h>

#define TAG "file"

#define PLAY_TEST_FILE_NAME "play_audio.pcm"

int file_track_init(struct audio_track_s *h, dev_config_t *out_cfg)
{
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
	return 0;
#else
	file_track_t *handle = (file_track_t *)h;

	handle->m_fp = fopen(PLAY_TEST_FILE_NAME, "wb+");
	if (handle->m_fp == NULL) {
		LISA_PLY_LOGE(TAG, "open file fail");
	} else {
		LISA_PLY_LOGI(TAG, "open file success");
	}

	return (handle->m_fp == NULL) ? -1 : 0;
#endif
}

int file_track_uninit(struct audio_track_s *h)
{
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
	return 0;
#else
	file_track_t *handle = (file_track_t *)h;
	if (handle && handle->m_fp) {
		LISA_PLY_LOGI(TAG, "file wirte end, all len %d", handle->m_write_len);
		fflush(handle->m_fp);
		fclose(handle->m_fp);
		handle->m_fp = NULL;
		return 0;
	}
	return -1;
#endif
}

int file_track_write(struct audio_track_s *h, const uint8_t *pcm, int len)
{
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
	return 0;
#else
	file_track_t *handle = (file_track_t *)h;
	if (handle && handle->m_fp) {
		handle->m_write_len += len;
		if (pcm) {
			fwrite(pcm, sizeof(uint8_t), len, handle->m_fp);
			fflush(handle->m_fp);
			lisa_thread_yield();
		}
		return 0;
	}
	return -1;
#endif
}

void file_track_build(file_track_t *track)
{
	track->base.init = file_track_init;
	track->base.uninit = file_track_uninit;
	track->base.write = file_track_write;

	track->m_fp = NULL;
	track->m_write_len = 0;
}