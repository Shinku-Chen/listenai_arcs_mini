#include <lisa_mem.h>
#include "lisa_time.h"
#include "lisa_mutex.h"
#include <player_log.h>
#include <audio_play.h>
#include "ring_buffer.h"
#include "lisa_thread.h"
#include <lisa_typedef.h>
#include "lisa_semaphore.h"
#include "schedule/track/platform_track.h"

#define TAG "csk6-track"

// pcm play thread name
#define CSK6_TRACK_THREAD_NAME ("pcm_play")
// pcm play thread priority
#define CSK6_TRACK_THREAD_PRIO (11)
// pcm play thread stack size
#ifndef CSK6_TRACK_THREAD_STACK_SIZE
#define CSK6_TRACK_THREAD_STACK_SIZE (2048)
#endif
// Wait time of track stop
#define CSK6_TRACK_STOP_WAIT_TIME (400)
// Wait time of track stop
#define CSK6_TRACK_START_WAIT_TIME (100)

typedef struct track_play_config
{
	// one frame size
	uint16_t one_frame_size;
	// two frame size
	uint16_t two_frame_size;
	// three frame size
	uint16_t three_frame_size;
	// four frame size
	uint16_t four_frame_size;
	// five frame size
	uint16_t five_frame_size;
	// ringbuffer size
	uint32_t ringbuffer_size;
	// ring buffer play size 4K - one frame size
	uint32_t play_size;
} track_play_config_t;

typedef struct csk6_track_ctx {
	// 播放相关配置
	track_play_config_t play_cfg;
	// module start flag
	bool has_start;
	// Wait stop module flag
	bool wait_stop;
	// send buffer
	uint8_t *buffer;
	// ring buffer
	uint8_t *bufaddr;
	// ring buffer handle
	struct ring_buffer *ringbuf;
	// thread running flag
	bool running;
	// wait stop sem
	lisa_semaphore_t *wait_stop_sem;
	// stop lock
	lisa_mutex_t *stop_lock;
	// Max size when play
	uint32_t play_buf_max_size;
} csk6_track_ctx;

#define CSK6_DEFAULT_RB_LEFT_SHIFT_BIT 		(13)
#define CSK6_DEFAULT_ONE_FRAME_SIZE 		(882)
#define CSK6_TRACK_DEFAULT_SAMPLERATE 		(44100)
#define CSK6_TRACK_DEFAULT_SAMPLERATE_ENUM 	(samplerate_44100)
/**
 * 返回采样率
 */
__attribute__((weak)) int lisaplayer_track_samplerate_hook(unsigned char *samplerate_enum, uint16_t *one_frame_size, uint16_t *ringbuffer_shift_bit)
{
	LISA_PLY_LOGI(TAG, "Builtin samplerate: %d, index: %d, one frame size: %d",
					CSK6_TRACK_DEFAULT_SAMPLERATE, CSK6_TRACK_DEFAULT_SAMPLERATE_ENUM, CSK6_DEFAULT_ONE_FRAME_SIZE);
	*samplerate_enum = CSK6_TRACK_DEFAULT_SAMPLERATE_ENUM;
	*one_frame_size = CSK6_DEFAULT_ONE_FRAME_SIZE;
	*ringbuffer_shift_bit = CSK6_DEFAULT_RB_LEFT_SHIFT_BIT;
	return CSK6_TRACK_DEFAULT_SAMPLERATE;
}

/**
 * @brief 	start cp play module
 * @param  	ctx		CSK6 track handle
 */
static void __csk6_module_start(csk6_track_ctx *ctx)
{
	if (!ctx) return;

	if (!ctx->has_start) {
		LISA_PLY_LOGD(TAG, "CSK6 track ready start");
		int ret = play_module_start(CSK6_TRACK_START_WAIT_TIME);
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "CSK6 track start error %d", ret);
		} else {
			LISA_PLY_LOGD(TAG, "CSK6 track started");
		}
		ctx->has_start = true;
	}
}

/**
 * @brief 	stop cp play module
 * @param  	ctx		CSK6 track handle
 */
static void __csk6_module_stop(csk6_track_ctx *ctx)
{
	if (!ctx) return;

	if (ctx->has_start) {
		LISA_PLY_LOGD(TAG, "CSK6 track ready stop");
		ctx->has_start = false;
		int ret = play_module_stop(CSK6_TRACK_STOP_WAIT_TIME);
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "CSK6 track stop fail %d", ret);
		} else {
			LISA_PLY_LOGD(TAG, "CSK6 track stoped");
		}
	}
}

/**
 * @brief 	停止并重置
 * @param  	ctx		context
 */
static void __csk6_logic_stop(csk6_track_ctx *ctx)
{
	// Stop Module
	__csk6_module_stop(ctx);
	// Reset flag
	ctx->wait_stop = false;
	// Clear RingBuffer
	ring_buffer_clear(ctx->ringbuf);
	// Give wait sem
	lisa_semaphore_give(ctx->wait_stop_sem);
}

/**
 * @brief 	play thread func
 * @param  	arg		csk6_track_ctx
 */
static void __csk6_pcm_play_td(void *arg)
{
	LISA_PLY_LOGI(TAG, "enter pcm play...");
	csk6_track_ctx *ctx = (csk6_track_ctx *)arg;
	track_play_config_t *play_cfg = &(ctx->play_cfg);

	int remain_len = 0;
	int rlen = 0;
	int w_ret = 0;
	while (ctx->running) {
		remain_len = ring_buffer_len(ctx->ringbuf);

		if (remain_len > ctx->play_buf_max_size) {
			// Start Module
			__csk6_module_start(ctx);
		}

		// not start, then need stop
		// clear buffer and continue
		if (!ctx->has_start && ctx->wait_stop) {
			LISA_PLY_LOGW(TAG, "track not start, need stop");
			__csk6_logic_stop(ctx);
			lisa_thread_mdelay(10);
			continue;
		}

		if (ctx->has_start) {
			if (remain_len >= play_cfg->one_frame_size) {
				rlen = ring_buffer_get(ctx->ringbuf, ctx->buffer, play_cfg->one_frame_size);
				if (rlen < play_cfg->one_frame_size) {
					memset(ctx->buffer + rlen, 0, play_cfg->one_frame_size - rlen);
					if (ctx->has_start) {
						LISA_PLY_LOGV(TAG, "pcm underrun with full exception ...");
					}

					// maybe need stop when less than one frame data
					if (ctx->wait_stop) {  // need stop
						__csk6_logic_stop(ctx);
						continue;
					}
				}
			} else if (remain_len > 0) {
				rlen = ring_buffer_get(ctx->ringbuf, ctx->buffer, play_cfg->one_frame_size);
				if (rlen < play_cfg->one_frame_size) {
					memset(ctx->buffer + rlen, 0, play_cfg->one_frame_size - rlen);
					if (ctx->has_start) {
						LISA_PLY_LOGV(TAG, "pcm underrun with not enough %d ...", play_cfg->one_frame_size - rlen);
					}
				}
			} else if (remain_len == 0) {
				if (ctx->wait_stop) {  // need stop
					__csk6_logic_stop(ctx);
					continue;
				} else {
					if (ctx->has_start) {
						LISA_PLY_LOGV(TAG, "pcm underrun ...");
					}
					memset(ctx->buffer, 0, play_cfg->one_frame_size);
				}
			} else {
				LISA_PLY_LOGE(TAG, "unknow error!!!");
			}

			// Send PCM Data to CP
			// LISA_PLY_LOGV(TAG, "send pcm s");
			w_ret = send_pcmdata_to_play_noringbuff(ctx->buffer, play_cfg->one_frame_size);
			if (w_ret != play_cfg->one_frame_size) {
				LISA_PLY_LOGV(TAG, "send pcm error %d !!!", w_ret);
				lisa_thread_mdelay(10);
			} else {
				// LISA_PLY_LOGV(TAG, "send pcm e");
			}
		} else {
			lisa_thread_mdelay(10);
		}
	}

	LISA_PLY_LOGI(TAG, "exit pcm play...");
}

int csk6_track_init(struct audio_track_s *h, dev_config_t *out_cfg)
{
	LISA_PLY_LOGD(TAG, "csk6 track init [in]");
	platform_track_t *handle = (platform_track_t *)h;

	unsigned char samplerate_index = CSK6_TRACK_DEFAULT_SAMPLERATE_ENUM;
	uint16_t one_frame_size = CSK6_DEFAULT_ONE_FRAME_SIZE;
	uint16_t left_shift_bit = CSK6_DEFAULT_RB_LEFT_SHIFT_BIT;
	int samplerate = lisaplayer_track_samplerate_hook(&samplerate_index, &one_frame_size, &left_shift_bit);

	csk6_track_ctx *ctx = NULL;
	ctx = (csk6_track_ctx *)lisa_mem_sram_calloc(1, sizeof(csk6_track_ctx));
	if (!ctx) {
		goto ERR_INIT;
	}
	ctx->has_start = false;

	ctx->play_cfg.one_frame_size = one_frame_size;
	ctx->play_cfg.two_frame_size = one_frame_size << 1;
	ctx->play_cfg.three_frame_size = one_frame_size << 2;
	ctx->play_cfg.four_frame_size = one_frame_size << 3;
	ctx->play_cfg.five_frame_size = one_frame_size << 4;
	ctx->play_cfg.ringbuffer_size = (1 << left_shift_bit);
	ctx->play_cfg.play_size = ctx->play_cfg.ringbuffer_size - one_frame_size;

	LISA_PLY_LOGD(TAG, "csk6 track param, track buf: %d, play buf: %d, track td stack: %d",
						ctx->play_cfg.ringbuffer_size, ctx->play_cfg.play_size, CSK6_TRACK_THREAD_STACK_SIZE);
	
	ctx->buffer = lisa_mem_sram_alloc(ctx->play_cfg.one_frame_size);
	if (!(ctx->buffer)) {
		goto ERR_INIT;
	}

	// malloc ring buffer momory
	ctx->bufaddr = (uint8_t *)lisa_mem_sram_alloc(ctx->play_cfg.ringbuffer_size);
	if (!ctx->bufaddr) {
		goto ERR_INIT;
	}
	// create ring buffer object
	ctx->ringbuf = ring_buffer_init(ctx->bufaddr, ctx->play_cfg.ringbuffer_size);
	if (!ctx->ringbuf) {
		goto ERR_INIT;
	}

	// cp play module init
	play_init();
	// cp play module config
	if (play_module_config(samplerate_index, pcm_mono, pcm_16bits, LISA_OS_WAIT_FOREVER) != 0) {
		LISA_PLY_LOGE(TAG, "play module config fail");
		goto ERR_INIT;
	}

	ctx->wait_stop_sem = lisa_semaphore_create(1);
	if(!ctx->wait_stop_sem) {
		goto ERR_INIT;
	}

	ctx->stop_lock = lisa_mutex_create();
	if(!ctx->stop_lock) {
		goto ERR_INIT;
	}

	// create pcm play thread
	ctx->running = true;
	lisa_thread_attr_t attr = {
			.name = CSK6_TRACK_THREAD_NAME,
			.priority = CSK6_TRACK_THREAD_PRIO,
			.stack_size = CSK6_TRACK_THREAD_STACK_SIZE,
	};
	lisa_thread_create(&attr, __csk6_pcm_play_td, ctx);

	ctx->play_buf_max_size = ctx->play_cfg.play_size;

	// assign out param
	out_cfg->sample_rate = samplerate;
	out_cfg->channel = 1;
	out_cfg->quality = 0;
	handle->usr_ctx = (void *)ctx;

	LISA_PLY_LOGD(TAG, "csk6 track init [out]");
	return 0;

ERR_INIT:
	if (ctx) {
		if (ctx->buffer) lisa_mem_sram_free(ctx->buffer);
		if (ctx->ringbuf) ring_buffer_free(ctx->ringbuf);
		if (ctx->bufaddr) lisa_mem_sram_free(ctx->bufaddr);
		if (ctx->wait_stop_sem) lisa_semaphore_delete(ctx->wait_stop_sem);
		if (ctx->stop_lock) lisa_mutex_delete(ctx->stop_lock);
		lisa_mem_sram_free(ctx);
	}
	LISA_PLY_LOGE(TAG, "csk6_track_init failed");
	return -1;
}

int csk6_track_uninit(struct audio_track_s *h)
{
	LISA_PLY_LOGD(TAG, "csk6 track uninit [in]");
	platform_track_t *handle = (platform_track_t *)h;
	if (!handle || !(handle->usr_ctx)) return -1;

	csk6_track_ctx *ctx = (csk6_track_ctx *)(handle->usr_ctx);
	if (!ctx) return -1;

	// Quit Thread
	ctx->running = false;
	// Wait Thread Quit
	lisa_thread_mdelay(100);
	// Stop Moduele
	__csk6_module_stop(ctx);
	play_uninit();
	if (ctx->buffer) lisa_mem_sram_free(ctx->buffer);
	if (ctx->ringbuf) ring_buffer_free(ctx->ringbuf);
	if (ctx->bufaddr) lisa_mem_sram_free(ctx->bufaddr);
	if (ctx->wait_stop_sem) lisa_semaphore_delete(ctx->wait_stop_sem);
	if (ctx->stop_lock) lisa_mutex_delete(ctx->stop_lock);
	lisa_mem_sram_free(ctx);
	return 0;
}

int csk6_track_write(struct audio_track_s *h, const uint8_t *pcm, int len)
{
	platform_track_t *handle = (platform_track_t *)h;
	if (!handle || !handle->usr_ctx) return -1;

	// filter invalid data
	if (len <= 0) return 0;

	csk6_track_ctx *ctx = (csk6_track_ctx *)(handle->usr_ctx);
	track_play_config_t *play_cfg = &(ctx->play_cfg);

	if (ctx->wait_stop) {
		LISA_PLY_LOGD(TAG, "track wait stop, ignore write audio");
		return 0;
	}

	if (ctx && ctx->ringbuf) {
		if(!ctx->has_start) {
			LISA_PLY_LOGV(TAG, "play module not start");
		}

#if 1
		// 剩余空间
		int remain_len = ctx->play_cfg.ringbuffer_size - ring_buffer_len(ctx->ringbuf);
		if (len <= remain_len) {
			ring_buffer_put(ctx->ringbuf, pcm, len);
		} else {
			int left = len;
			int index = 0;
			while (left > 0) {
				if (ctx->wait_stop) {
					LISA_PLY_LOGW(TAG, "play wait stop, break write data");
					break;
				}
				if (left <= remain_len) {
					ring_buffer_put(ctx->ringbuf, pcm + index, left);
					break;
				} else {
					if (remain_len >= play_cfg->five_frame_size) {
						ring_buffer_put(ctx->ringbuf, pcm + index, play_cfg->five_frame_size);
						left -= play_cfg->five_frame_size;
						index += play_cfg->five_frame_size;
					} else if (remain_len >= play_cfg->four_frame_size) {
						ring_buffer_put(ctx->ringbuf, pcm + index, play_cfg->four_frame_size);
						left -= play_cfg->four_frame_size;
						index += play_cfg->four_frame_size;
					} else if (remain_len >= play_cfg->three_frame_size) {
						ring_buffer_put(ctx->ringbuf, pcm + index, play_cfg->three_frame_size);
						left -= play_cfg->three_frame_size;
						index += play_cfg->three_frame_size;
					} else if (remain_len >= play_cfg->two_frame_size) {
						ring_buffer_put(ctx->ringbuf, pcm + index, play_cfg->two_frame_size);
						left -= play_cfg->two_frame_size;
						index += play_cfg->two_frame_size;
					} else if (remain_len >= play_cfg->one_frame_size) {
						ring_buffer_put(ctx->ringbuf, pcm + index, play_cfg->one_frame_size);
						left -= play_cfg->one_frame_size;
						index += play_cfg->one_frame_size;
					} else {
						lisa_thread_mdelay(10);
					}
				}
				remain_len = ctx->play_cfg.ringbuffer_size - ring_buffer_len(ctx->ringbuf);
			}
		}
#else
		int remain_len = ring_buffer_len(ctx->ringbuf);
		while ((remain_len + len) > ctx->play_cfg.ringbuffer_size) {
			lisa_thread_mdelay(10);
			remain_len = ring_buffer_len(ctx->ringbuf);
		}

		ring_buffer_put(ctx->ringbuf, pcm, len);
#endif
	}

	return 0;
}

#define CSK6_TRACK_START_10MS_COUNT (300)
int csk6_track_start(struct audio_track_s *h)
{
	if (h) {
		platform_track_t *handle = (platform_track_t *)h;
		csk6_track_ctx *ctx = (csk6_track_ctx *)(handle->usr_ctx);
		if (ctx) {
			int wait_count = 0;
			// 前一个等待停止
			while (ctx->wait_stop && wait_count < CSK6_TRACK_START_10MS_COUNT) {
				LISA_PLY_LOGV(TAG, "wait pre track stop...");
				lisa_thread_mdelay(10);
				wait_count++;
			}
		}
	}
	return 0;
}

int csk6_track_stop(struct audio_track_s *h)
{
	if (h) {
		platform_track_t *handle = (platform_track_t *)h;
		csk6_track_ctx *ctx = (csk6_track_ctx *)(handle->usr_ctx);
		lisa_mutex_lock(ctx->stop_lock, LISA_OS_WAIT_FOREVER);

		if (ctx) {
			if (ctx->wait_stop) {
				LISA_PLY_LOGW(TAG, "track is waiting stop");
			} else {
				// set stop flag
				LISA_PLY_LOGD(TAG, "set wait stop flag...");
				ctx->wait_stop = true;
				if(lisa_semaphore_take(ctx->wait_stop_sem, LISA_OS_WAIT_FOREVER) != LISA_OK) {
					LISA_PLY_LOGE(TAG, "wait stop sem timeout");
				} else {
					LISA_PLY_LOGD(TAG, "track stoped");
				}
			}
		}

		ctx->play_buf_max_size = ctx->play_cfg.play_size;
		lisa_mutex_unlock(ctx->stop_lock);
	}
	return 0;
}

int csk6_track_update_running_config(struct audio_track_s *h, dev_running_config_t *config)
{
	if (h) {
		platform_track_t *handle = (platform_track_t *)h;
		csk6_track_ctx *ctx = (csk6_track_ctx *)(handle->usr_ctx);
		ctx->play_buf_max_size = config->ready_play_max_size;
	}
	return 0;
}

void csk6_platform_track_build(platform_track_t *track)
{
	track->base.init = csk6_track_init;
	track->base.uninit = csk6_track_uninit;
	track->base.write = csk6_track_write;
	track->base.start = csk6_track_start;
	track->base.stop = csk6_track_stop;
	track->base.update_running_cfg = csk6_track_update_running_config;
	track->usr_ctx = NULL;
}
