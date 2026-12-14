#if defined(SV822D_PLATFORM)
#include <stdbool.h>
#include <alsa/asoundlib.h>
#include "platform_track.h"
#include "lisa_mem.h"
#include "lisa_mutex.h"
#include "lisa_thread.h"
#include "lisa_typedef.h"
#include "player_log.h"

#define TAG "sv822d-track"

// 将数据保存到文件
// #define SV822D_SAVE_PLAY_AUDIO_TO_FILE

#define SV822D_AUDIO_FILE_PREFIX "/cache/save_audio"

typedef struct sv822d_linux_track_ctx {
#ifdef SV822D_SAVE_PLAY_AUDIO_TO_FILE
	FILE *fp;
#endif
	snd_pcm_t *pcm_handle;
	snd_pcm_hw_params_t *hw_params;
	char cardname[256];

	unsigned int samplerate;
	// ring buffer length in us
	unsigned int buffer_time;
	// period time in us
	unsigned int period_time;
	uint8_t frame_size_base;

	// device open flag
	bool devopen;
	lisa_mutex_t *devlock;
} sv822d_linux_track_ctx;

#define SV822D_TRACK_SAMPLE_RATE (16000)
#define SV822D_TRACK_CHANNEL (1)
#define SV822D_TRACK_BITS (16)

int sv822d_track_init(struct audio_track_s *h, dev_config_t *out_cfg)
{
	LISA_PLY_LOGI(TAG, "sv822d track init [in]");
	platform_track_t *handle = (platform_track_t *)h;

	sv822d_linux_track_ctx *ctx =
			(sv822d_linux_track_ctx *)lisa_mem_calloc(1, sizeof(sv822d_linux_track_ctx));
	ctx->samplerate = SV822D_TRACK_SAMPLE_RATE;
	ctx->buffer_time = 0;
	ctx->period_time = 0;
	ctx->devopen = false;

	int ret;
	snd_pcm_t *pcm_handle;
	snd_pcm_hw_params_t *hw_params;

	snd_pcm_uframes_t size;

	char *card_name = "default";
	if (out_cfg->card_name[0] != '\0') {
		card_name = out_cfg->card_name;
	}

	strcpy(ctx->cardname, card_name);

#ifdef SV822D_SAVE_PLAY_AUDIO_TO_FILE
	char save_file_name[256];
	snprintf(save_file_name, sizeof(save_file_name), "%s_%s.pcm", SV822D_AUDIO_FILE_PREFIX, ctx->cardname);
	ctx->fp = fopen(save_file_name, "wb");
	if (!ctx->fp) {
		LISA_PLY_LOGE(TAG, "open file %s fail", save_file_name);
		return -1;
	}
#endif

	LISA_PLY_LOGI(TAG, "snd_pcm_open with %s", card_name);
	// 打开 PCM 设备
	ret = snd_pcm_open(&pcm_handle, card_name, SND_PCM_STREAM_PLAYBACK, 0);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_open : %d", ret);
		return -1;
	}

	// 在栈中分配 snd_pcm_hw_params_t 结构的空间
	ret = snd_pcm_hw_params_malloc(&hw_params);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_malloc : %d", ret);
		return -1;
	}

	// 用声卡的全配置空间参数初始化已经分配的 snd_pcm_hw_params_t 结构
	ret = snd_pcm_hw_params_any(pcm_handle, hw_params);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_any : %d", ret);
		return -1;
	}

	// 设置访问类型
	// 交错访问: SND_PCM_ACCESS_RW_INTERLEAVED
	// 非交错访问: SND_PCM_ACCESS_RW_NONINTERLEAVED
	ret = snd_pcm_hw_params_set_access(pcm_handle, hw_params, SND_PCM_ACCESS_RW_INTERLEAVED);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_set_access : %d", ret);
		return -1;
	}

	// 设置数据格式
	// 控制输入音频数据的类型、无符号还是有符号、是 little-endian 还是 bit-endian
	// SND_PCM_FORMAT_S16_LE: 有符号16 bit Little Endian
	ret = snd_pcm_hw_params_set_format(pcm_handle, hw_params, SND_PCM_FORMAT_S16_LE);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_set_format : %d", ret);
		return -1;
	}

	// 设置音频数据的最接近目标的采样率
	ret = snd_pcm_hw_params_set_rate_near(pcm_handle, hw_params, &(ctx->samplerate), 0);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_set_rate_near : %d", ret);
		return -1;
	}
	LISA_PLY_LOGI(TAG, "sample rate: %d", ctx->samplerate);

	// 设置音频设备的声道, 常见的就是单声道和立体声
	ret = snd_pcm_hw_params_set_channels(pcm_handle, hw_params, SV822D_TRACK_CHANNEL);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_set_channels : %d", ret);
		return -1;
	}

	// 获取最大缓冲时间
	ret = snd_pcm_hw_params_get_buffer_time_max(hw_params, &ctx->buffer_time, 0);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "get buffer max time fail: %s", snd_strerror(ret));
		return -1;
	}
	LISA_PLY_LOGI(TAG, "buffer time max %u", ctx->buffer_time);

	// must align to 16x
	if (ctx->buffer_time > 80000) ctx->buffer_time = 80000;
	ctx->period_time = ctx->buffer_time / 4;

	LISA_PLY_LOGI(TAG, "set period_time %d buffer_time %d", ctx->period_time, ctx->buffer_time);

	// 最大缓冲时间, 80000 = 80ms
	ret = snd_pcm_hw_params_set_buffer_time_near(pcm_handle, hw_params, &ctx->buffer_time, 0);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "set buffer time %u fail: %s", ctx->buffer_time, snd_strerror(ret));
		return -1;
	}

	ret = snd_pcm_hw_params_get_buffer_size(hw_params, &size);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "get buffer size fail: %s", snd_strerror(ret));
		return -1;
	}
	LISA_PLY_LOGI(TAG, "buffer size: %ld", size);

	// 每次采样周期, 80000 / 4 = 20000 = 20ms
	ret = snd_pcm_hw_params_set_period_time_near(pcm_handle, hw_params, &ctx->period_time, 0);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "set period time %u fail: %s", ctx->period_time, snd_strerror(ret));
		return -1;
	}

	// 每次采样周期点数, 44100 * 0.02 = 882
	// 每次采样周期点数, 48000 * 0.02 = 960
	ret = snd_pcm_hw_params_get_period_size(hw_params, &size, 0);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "get period size fail: %s", snd_strerror(ret));
		return -1;
	}
	LISA_PLY_LOGI(TAG, "period size: %ld", size);

	snd_pcm_uframes_t buffer_size_max;
	ret = snd_pcm_hw_params_get_buffer_size_max(hw_params, &buffer_size_max);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params_get_buffer_size_max Failed %s", snd_strerror(ret));
		return -1;
	}
	LISA_PLY_LOGI(TAG, "buffer_size_max: %ld", buffer_size_max);

	ret = snd_pcm_hw_params(pcm_handle, hw_params);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_hw_params : %d", ret);
		return -1;
	}

	/*使采集卡处于空闲状态*/
	// snd_pcm_hw_params_free(hw_params);

	ret = snd_pcm_prepare(pcm_handle);
	if (ret < 0) {
		LISA_PLY_LOGE(TAG, "snd_pcm_prepare : %d", ret);
		return -1;
	}

	ctx->devlock = lisa_mutex_create();

	LISA_PLY_LOGI(TAG, "sv822d track init end, will snd_pcm_close");
	snd_pcm_close(pcm_handle);
	ctx->pcm_handle = NULL;
	ctx->devopen = false;
	ctx->hw_params = hw_params;
	ctx->frame_size_base = (SV822D_TRACK_BITS * SV822D_TRACK_CHANNEL) / 8;

	out_cfg->sample_rate = SV822D_TRACK_SAMPLE_RATE;
	out_cfg->channel = SV822D_TRACK_CHANNEL;
	out_cfg->quality = 1;

	handle->usr_ctx = (void *)ctx;
	LISA_PLY_LOGI(TAG, "sv822d track init [out]");
	return 0;
}

int sv822d_track_uninit(struct audio_track_s *h)
{
	LISA_PLY_LOGI(TAG, "sv822d track uninit [in]");
	platform_track_t *handle = (platform_track_t *)h;
	if (handle && handle->usr_ctx) {
		sv822d_linux_track_ctx *ctx = (sv822d_linux_track_ctx *)(handle->usr_ctx);
#ifdef SV822D_SAVE_PLAY_AUDIO_TO_FILE
		if (ctx->fp) {
			fflush(ctx->fp);
			fclose(ctx->fp);
			ctx->fp = NULL;
		}
#endif
		if (NULL != ctx->pcm_handle) {
			snd_pcm_drop(ctx->pcm_handle);
		}
		if (NULL != ctx->hw_params) {
			snd_pcm_hw_params_free(ctx->hw_params);
		}
		if (NULL != ctx->pcm_handle) {
			int ret = snd_pcm_close(ctx->pcm_handle);
			if (ret < 0) return -1;
			ctx->pcm_handle = NULL;
		}
		if (ctx->devlock != NULL)
		{
			lisa_mutex_delete(ctx->devlock);
		}
		ctx->devlock = NULL;
		ctx->pcm_handle = NULL;
		ctx->hw_params = NULL;

		if (ctx) lisa_mem_free(ctx);
	}
	LISA_PLY_LOGI(TAG, "sv822d track uninit [out]");
	return 0;
}

int sv822d_track_write(struct audio_track_s *h, const uint8_t *pcm, int len)
{
	platform_track_t *handle = (platform_track_t *)h;
	if (handle) {
		sv822d_linux_track_ctx *ctx = (sv822d_linux_track_ctx *)(handle->usr_ctx);

#ifdef SV822D_SAVE_PLAY_AUDIO_TO_FILE
		if (ctx->fp) {
			if (pcm) {
				fwrite(pcm, sizeof(uint8_t), len, ctx->fp);
				fflush(ctx->fp);
			}
		}
#endif

		if (ctx->devlock) lisa_mutex_lock(ctx->devlock, LISA_OS_WAIT_FOREVER);

		if (!ctx->devopen)
		{
			LISA_PLY_LOGI(TAG, "snd_pcm_open when write");
			int ret = snd_pcm_open(&ctx->pcm_handle, ctx->cardname, SND_PCM_STREAM_PLAYBACK, 0);
			if (ret < 0) {
				LISA_PLY_LOGE(TAG, "snd_pcm_open error %d when write", ret);
				if (ctx->devlock) lisa_mutex_unlock(ctx->devlock);
				return -1;
			}

			ret = snd_pcm_hw_params(ctx->pcm_handle, ctx->hw_params);
			if (ret < 0) {
				LISA_PLY_LOGE(TAG, "snd_pcm_hw_params error: %d when write", ret);
				if (ctx->devlock) lisa_mutex_unlock(ctx->devlock);
				return -1;
			}

			ctx->devopen = true;
		}

		if (ctx->pcm_handle && pcm) {
			size_t frame_count = (len / (ctx->frame_size_base));
			int ret = snd_pcm_writei(ctx->pcm_handle, pcm, frame_count);
			if (ret >= 0) {
				// LISA_PLY_LOGI(TAG, "len %d, frame size %d, ret %d", len, frame_count, ret);
				if (ctx->devlock) lisa_mutex_unlock(ctx->devlock);
				return ret;
			} else {
				if (ret == -EPIPE) {
					LISA_PLY_LOGW(TAG, "write overrun: %s", snd_strerror(ret));
					snd_pcm_prepare(ctx->pcm_handle);
					snd_pcm_writei(ctx->pcm_handle, pcm, frame_count);
				} else {
					LISA_PLY_LOGE(TAG, "snd pcm write err %d, in len %d, srt %d, chl %d, h %p", ret,
							len, SV822D_TRACK_SAMPLE_RATE, SV822D_TRACK_CHANNEL, ctx->pcm_handle);
				}
			}
		} else {
			LISA_PLY_LOGD(TAG, "write complete!!!");
			if (ctx->pcm_handle)
			{
				snd_pcm_drain(ctx->pcm_handle);
				snd_pcm_prepare(ctx->pcm_handle);
			}
		}

		if (ctx->devlock) lisa_mutex_unlock(ctx->devlock);
	}
	return 0;
}

int sv822d_track_stop(struct audio_track_s *h)
{
	LISA_PLY_LOGD(TAG, "track stop !!!");
	platform_track_t *handle = (platform_track_t *)h;
	if (handle)
	{
		sv822d_linux_track_ctx *ctx = (sv822d_linux_track_ctx *)(handle->usr_ctx);
		if (ctx && ctx->pcm_handle)
		{
			if (ctx->devlock) lisa_mutex_lock(ctx->devlock, LISA_OS_WAIT_FOREVER);

			if (ctx->devopen)
			{
				LISA_PLY_LOGV(TAG, "snd_pcm_close start");
				snd_pcm_close(ctx->pcm_handle);
				LISA_PLY_LOGV(TAG, "snd_pcm_close end");
				ctx->pcm_handle = NULL;
				ctx->devopen = false;
			}

			if (ctx->devlock) lisa_mutex_unlock(ctx->devlock);
		}
	}
	return 0;
}

int sv822d_update_running_cfg(struct audio_track_s *h, dev_running_config_t *config)
{
	return 0;
}

void platform_track_build(platform_track_t *track)
{
	track->base.init = sv822d_track_init;
	track->base.uninit = sv822d_track_uninit;
	track->base.write = sv822d_track_write;
	track->base.start = NULL;
	track->base.stop = sv822d_track_stop;
	track->base.update_running_cfg = sv822d_update_running_cfg;
	track->usr_ctx = NULL;
}
#endif