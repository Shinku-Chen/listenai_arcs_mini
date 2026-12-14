#include "flow_base.h"
#include "lisa_player.h"
#include "lisa_demux.h"
#include "lisa_decode.h"
#include "lisa_track.h"
#include "track/audio_track.h"
#include "mempool_util.h"
#include "player_common.h"
#include <string.h>
#include <lisa_mem.h>
#include <lisa_semaphore.h>
#include <player_log.h>
#include <lisa_typedef.h>
#include "utils/pcm_mixer.h"
#include "utils/pcm_resample.h"
#include "avformat/avformat.h"
#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
#include "lisa_time.h"
#endif

#define TAG "decode"
#define DECODE_SEEK_RESET_TIMEOUT_MS (3000)

#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
#define AUDIO_CACHE_LOG_INTERVAL_SEC (1U)
#endif

extern const ResampleContext resample_context_templet;

flow_ret decode_proc_data(void *h);
flow_ret decode_proc_data_seek(void *h, uint32_t seek_ms);
flow_ret decode_proc_hook(void *h, flow_ctl_state state);

#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
static void decode_log_audio_cache(lisa_decode_t *handle, queue_buffer_t *demux_fifo)
{
	static uint32_t s_next_log_sec = 0U;
	uint32_t now_sec = lisa_os_get_time();

	if (now_sec < s_next_log_sec) {
		return;
	}
	s_next_log_sec = now_sec + AUDIO_CACHE_LOG_INTERVAL_SEC;

	queue_buffer_t *decode_fifo = NULL;
	if (handle && handle->base.ctx) {
		decode_fifo = handle->base.ctx->fifo;
	}

	int demux_bytes = demux_fifo ? queue_buf_data_size(demux_fifo) : 0;
	int decode_bytes = decode_fifo ? queue_buf_data_size(decode_fifo) : 0;
	uint32_t demux_size = demux_fifo ? demux_fifo->m_buf_size : 0U;
	uint32_t decode_size = decode_fifo ? decode_fifo->m_buf_size : 0U;
	uint32_t demux_percent = demux_size ? ((uint32_t)demux_bytes * 100U) / demux_size : 0U;
	uint32_t decode_percent = decode_size ? ((uint32_t)decode_bytes * 100U) / decode_size : 0U;

	LISA_PLY_LOGW(TAG,
			"audio cache: demux=%d/%u bytes(%u%%) count=%u/%u/%u wait=%u/%u, "
			"decode=%d/%u bytes(%u%%) count=%u/%u/%u wait=%u/%u",
			demux_bytes,
			(unsigned int)demux_size,
			(unsigned int)demux_percent,
			demux_fifo ? (unsigned int)demux_fifo->m_count : 0U,
			demux_fifo ? (unsigned int)demux_fifo->m_capacity : 0U,
			demux_fifo ? (unsigned int)demux_fifo->m_max_capacity : 0U,
			demux_fifo ? (unsigned int)demux_fifo->m_put_sem_wait : 0U,
			demux_fifo ? (unsigned int)demux_fifo->m_put_buf_sem_wait : 0U,
			decode_bytes,
			(unsigned int)decode_size,
			(unsigned int)decode_percent,
			decode_fifo ? (unsigned int)decode_fifo->m_count : 0U,
			decode_fifo ? (unsigned int)decode_fifo->m_capacity : 0U,
			decode_fifo ? (unsigned int)decode_fifo->m_max_capacity : 0U,
			decode_fifo ? (unsigned int)decode_fifo->m_put_sem_wait : 0U,
			decode_fifo ? (unsigned int)decode_fifo->m_put_buf_sem_wait : 0U);
}
#endif

lisa_decode_t *lisa_decode_create(struct URLContext *url_ctx, struct lisa_demux_t *demux,
		int format, int throw_time_ms, uint32_t prepared_count, ls_track_t *track,
		flow_evt_callback cb, void *quebuf_mem, void *task_mem,
		void **shared_getbuf, uint32_t *shared_getbuf_size, void *arg)
{
	LISA_PLY_LOGI(TAG, "lisa decode create [in]");

	lisa_decode_t *handle = lisa_mem_calloc(1, sizeof(lisa_decode_t));
	if (!handle) return NULL;

	handle->m_track = track;
	handle->m_decode_ctx = getDecodeContext(format);
	if (!handle->m_decode_ctx) {
		LISA_PLY_LOGE(TAG, "get decode context fail by format %d", format);
		goto LISA_DECODE_ERR;
	}
	handle->format = format;
	handle->m_throw_time_ms = throw_time_ms;
	if (throw_time_ms > 0) {
		handle->m_is_need_throw = true;
	} else {
		handle->m_is_need_throw = false;
	}
	handle->m_need_throw_len = 0;
	handle->m_thrown_len = 0;
	handle->m_format_ready = false;
	handle->sample_rate = 0;
	handle->channel = 0;
	handle->bits = 0;
	handle->m_complete = false;

	handle->m_resample_ctx =
			(struct ResampleContext *)lisa_mem_alloc(sizeof(struct ResampleContext));
	if (!(handle->m_resample_ctx)) {
		LISA_PLY_LOGE(TAG, "create resample ctx fail");
		goto LISA_DECODE_ERR_RESAMPLE_CREATE;
	}
	memcpy(handle->m_resample_ctx, &resample_context_templet, sizeof(ResampleContext));

	handle->m_url_ctx = url_ctx;
	handle->m_lisa_demux = demux;
	handle->m_cb = cb;
	handle->m_arg = arg;
	handle->m_dec_count = 0;
	handle->m_prepared_count = prepared_count ? prepared_count : DECODE_PREPARED_COUNT;

	handle->m_shared_getbuf = shared_getbuf;
	handle->m_shared_getbuf_size = shared_getbuf_size;
	if (shared_getbuf && shared_getbuf_size && *shared_getbuf && *shared_getbuf_size > 0) {
		handle->m_get_param.user_buf = *shared_getbuf;
		handle->m_get_param.user_buf_size = *shared_getbuf_size;
	} else {
		handle->m_get_param.user_buf_size = 4096;
		handle->m_get_param.user_buf = lisa_mem_alloc(handle->m_get_param.user_buf_size);
	}
	handle->m_get_param.user_realloc = lisa_mem_realloc;
	if (!(handle->m_get_param.user_buf)) {
		LISA_PLY_LOGE(TAG, "malloc get param buf %d fail", handle->m_get_param.user_buf_size);
		goto LISA_DECODE_ERR_GET_PARAM;
	}

	handle->m_decode_h = NULL;
	handle->m_dec_len = 0;
	handle->m_resample_init = false;
	handle->m_resample_multi = 0;
	handle->m_will_exit = false;
	handle->m_seek_reset_sem =
			(struct lisa_semaphore_t *)lisa_semaphore_create(1);
	if (handle->m_seek_reset_sem == NULL) {
		LISA_PLY_LOGE(TAG, "create seek reset semaphore fail");
		goto LISA_DECODE_ERR_SEEK_SEM;
	}
	handle->m_seek_resume_sem =
			(struct lisa_semaphore_t *)lisa_semaphore_create(1);
	if (handle->m_seek_resume_sem == NULL) {
		LISA_PLY_LOGE(TAG, "create seek resume semaphore fail");
		goto LISA_DECODE_ERR_SEEK_RESUME_SEM;
	}

	LISA_PLY_LOGI(TAG, "Decode Param [ %u %d %d %d %d %u ]",
						handle->m_prepared_count,
						DECODE_DATA_QUE_COUNT,
						DECODE_DATA_QUE_SIZE,
						DECODE_DATA_TD_PRIORITY,
						DECODE_DATA_TD_STACK_SIZE,
						DECODE_DATA_YIELD_MAX);

	flow_func_t func = {0};
	func.proc_func.proc_data = decode_proc_data;
	func.proc_func.proc_data_seek = decode_proc_data_seek;
	func.proc_func.proc_hook = decode_proc_hook;
	flow_attr_t attr = {
			.name = "decode",
			.yield_max = DECODE_DATA_YIELD_MAX,
			.que_addr = quebuf_mem,
			.que_buf_size = DECODE_DATA_QUE_SIZE,
			.que_cap = DECODE_DATA_QUE_COUNT,
			.td_priority = DECODE_DATA_TD_PRIORITY,
			.td_stack = task_mem,
			.td_stack_size = DECODE_DATA_TD_STACK_SIZE,
			.arg = (void *)handle,
	};
	int ret = flow_base_init(&handle->base, &func, &attr);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "flow base init fail");
		goto LISA_DECODE_ERR_FLOW;
	}

	LISA_PLY_LOGI(TAG, "lisa decode create [out]");
	return handle;

LISA_DECODE_ERR_FLOW:
	lisa_semaphore_delete((lisa_semaphore_t *)handle->m_seek_resume_sem);
LISA_DECODE_ERR_SEEK_RESUME_SEM:
	lisa_semaphore_delete((lisa_semaphore_t *)handle->m_seek_reset_sem);
LISA_DECODE_ERR_SEEK_SEM:
	if (!handle->m_shared_getbuf) lisa_mem_free(handle->m_get_param.user_buf);
LISA_DECODE_ERR_GET_PARAM:
	lisa_mem_free(handle->m_resample_ctx);
LISA_DECODE_ERR_RESAMPLE_CREATE:
LISA_DECODE_ERR:
	lisa_mem_free(handle);
	LISA_PLY_LOGI(TAG, "lisa decode create [err]");
	return NULL;
}

void lisa_decode_destory(lisa_decode_t *h)
{
	LISA_PLY_LOGI(TAG, "lisa decode destory [in]");
	if (!h) return;

	/* A Seek transaction may have reset the codec and parked this thread at
	 * the resume gate.  Release it before flow_base_uninit waits for td_fini. */
	if (h->m_seek_resume_sem) {
		lisa_semaphore_give((lisa_semaphore_t *)h->m_seek_resume_sem);
	}
	flow_base_uninit(&h->base);
	if (h->m_seek_reset_sem) {
		lisa_semaphore_delete((lisa_semaphore_t *)h->m_seek_reset_sem);
	}
	if (h->m_seek_resume_sem) {
		lisa_semaphore_delete((lisa_semaphore_t *)h->m_seek_resume_sem);
	}
	if (h->m_decode_ctx && h->m_decode_h) {
		LISA_PLY_LOGD(TAG, "uninit decode instance");
		h->m_decode_ctx->decode_uninit(h->m_decode_h);
	}

	if (h->m_resample_ctx) {
		if (h->m_resample_init) {
			h->m_resample_ctx->uninit(h->m_resample_ctx);
		}
		lisa_mem_free(h->m_resample_ctx);
	}
	if (h->m_get_param.user_buf && !h->m_shared_getbuf) {
		lisa_mem_free(h->m_get_param.user_buf);
	}

	lisa_mem_free(h);
	LISA_PLY_LOGI(TAG, "lisa decode destory [out]");
}

/**
 * @brief Decode Handle初始化
 * @param 0 初始化成功
 * @param -1 初始化失败
 */
int _decode_handle_init(lisa_decode_t *handle)
{
	LISA_PLY_LOGI(TAG, "init decode handle");
	if (!handle || !(handle->m_url_ctx) || !(handle->m_url_ctx->format)) {
		LISA_PLY_LOGI(TAG, "format is null, cat init decode");
		return -1;
	}
	// Decode Init失败如何处理
	handle->m_decode_h = handle->m_decode_ctx->decode_init(handle->m_url_ctx->format);
	if (handle->m_decode_h == NULL) {
		LISA_PLY_LOGE(TAG, "decode handle init fail");
		if (handle->m_cb) {
			// 回调外部: Decode模块解码初始化失败
			handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR, PLAYER_DECODE_INIT_ERR, handle->m_arg);
		}
		return -1;
	}
	LISA_PLY_LOGI(TAG, "decode handle init success");
	return 0;
}

#define PRINT_AUDIO_FORMAT(fmt)                \
	((fmt == AVCodec_PCM)              ? "PCM" \
			: (fmt == AVCodec_WAV)     ? "WAV" \
			: (fmt == AVCodec_AAC)     ? "AAC" \
			: (fmt == AVCodec_MP3)     ? "MP3" \
			: (fmt == AVCodec_M4A_AAC) ? "M4A" \
			: (fmt == AVCodec_HLS)     ? "HLS" \
			: (fmt == AVCodec_TS)      ? "TS"  \
			: (fmt == AVCodec_PCM)     ? "PCM" \
				: (fmt == AVCodec_OGG)     ? "OGG" \
				: (fmt == AVCodec_AMR_NB)  ? "AMR-NB" \
										   : "UNKNOW")

/**
 * @brief 解析Format参数
 * @param h Decode Handle
 * @return 0 解析成功
 * @return -1 解析失败
 */
int _parser_data_format(lisa_decode_t *h)
{
	URLContext *ctx = (URLContext *)(h->m_url_ctx);
	if (!ctx->format) {
		LISA_PLY_LOGE(TAG, "format is null");
		return -1;
	}
	switch (h->format) {
		case AVCodec_PCM: {
			PCMFormat *fmt = (PCMFormat *)(ctx->format);
			h->sample_rate = fmt->sample_rate;
			h->channel = fmt->channel;
			h->bits = fmt->bits;
		} break;
		case AVCodec_AAC: {
			AACFormat *fmt = (AACFormat *)(ctx->format);
			h->sample_rate = fmt->audioFormatContext.fmt_dest.samplerate;
			h->channel = fmt->audioFormatContext.fmt_dest.channel;
			h->bits = fmt->audioFormatContext.fmt_dest.bits;
		} break;
		case AVCodec_MP3: {
			MP3Format *fmt = (MP3Format *)(ctx->format);
			h->sample_rate = fmt->audioFormatContext.fmt_dest.samplerate;
			h->channel = fmt->audioFormatContext.fmt_dest.channel;
			h->bits = fmt->audioFormatContext.fmt_dest.bits;
		} break;
		case AVCodec_M4A_AAC: {
			M4AFormat *fmt = (M4AFormat *)(ctx->format);
			h->sample_rate = fmt->audioFormatContext.fmt_dest.samplerate;
			h->channel = fmt->audioFormatContext.fmt_dest.channel;
			h->bits = fmt->audioFormatContext.fmt_dest.bits;
		} break;
		case AVCodec_HLS: {
			HLSFormat *fmt = (HLSFormat *)(ctx->format);
			h->sample_rate = fmt->audioFormatContext.fmt_dest.samplerate;
			h->channel = fmt->audioFormatContext.fmt_dest.channel;
			h->bits = fmt->audioFormatContext.fmt_dest.bits;
		} break;
		case AVCodec_WAV: {
			WavFormat *fmt = (WavFormat *)(ctx->format);
			h->sample_rate = fmt->sample_rate;
			h->channel = fmt->channel;
			h->bits = fmt->bits;
		} break;
		case AVCodec_TS: {
			TSFormat *fmt = (TSFormat *)(ctx->format);
			h->sample_rate = fmt->audioFormatContext.fmt_dest.samplerate;
			h->channel = fmt->audioFormatContext.fmt_dest.channel;
			h->bits = fmt->audioFormatContext.fmt_dest.bits;
		} break;
		case AVCodec_OGG: {
			OGGFormat *fmt = (OGGFormat *)(ctx->format);
			h->sample_rate = fmt->audioFormatContext.fmt_dest.samplerate;
			h->channel = fmt->audioFormatContext.fmt_dest.channel;
			h->bits = fmt->audioFormatContext.fmt_dest.bits;
		} break;
		case AVCodec_AMR_NB: {
			AudioFormatContext *fmt = (AudioFormatContext *)(ctx->format);
			h->sample_rate = fmt->fmt_dest.samplerate;
			h->channel = fmt->fmt_dest.channel;
			h->bits = fmt->fmt_dest.bits;
		} break;
	}

	h->m_format_ready = true;
	LISA_PLY_LOGI(TAG, "audio format: %s, sample rate %d, channel %d, bits %d",
			PRINT_AUDIO_FORMAT(h->format), h->sample_rate, h->channel, h->bits);
	return 0;
}

/**
 * @brief Resample Context初始化
 * @param in_rate 待转采样率
 * @return 0 初始化成功
 * @return -1 初始化失败
 */
int _resample_ctx_init(lisa_decode_t *handle, uint32_t in_rate)
{
	if (!handle) {
		LISA_PLY_LOGE(TAG, "handle is null, cant init resample ctx");
		return -1;
	}

	LISA_PLY_LOGI(TAG, "init resample context");
	struct ResampleContext *resample_ctx = handle->m_resample_ctx;
	struct dev_config_s *dev_cfg = lisa_track_get_dev_cfg(handle->m_track);

	int ret = resample_ctx->init(
			resample_ctx, dev_cfg->channel, in_rate, dev_cfg->sample_rate, dev_cfg->quality);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "resample ctx init fail");
		if (handle->m_cb) {
			// 回调外部: Decode模块重采样初始化失败
			handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR, PLAYER_DECODE_INIT_RESAMPLE_ERR,
					handle->m_arg);
		}
		return -1;
	}

	handle->m_resample_init = true;
	if (in_rate < dev_cfg->sample_rate) {
		handle->m_resample_multi = (dev_cfg->sample_rate / in_rate) + 2;
	} else {
		handle->m_resample_multi = 1;
	}
	LISA_PLY_LOGI(TAG, "init resample ctx by rate [%d -> %d], quality %d, multi %d", in_rate,
			dev_cfg->sample_rate, dev_cfg->quality, handle->m_resample_multi);
	return 0;
}

flow_ret decode_proc_hook(void *h, flow_ctl_state state)
{
	// LISA_PLY_LOGI(TAG, "decode hook, flow state %d", state);
	return FLOW_RET_OK;
}

flow_ret decode_proc_data_seek(void *h, uint32_t seek_ms)
{
	lisa_decode_t *handle = (lisa_decode_t *)h;
	flow_ret result = FLOW_RET_OK;

	(void)seek_ms;
	if (handle == NULL || handle->m_decode_ctx == NULL) {
		return FLOW_RET_ERR;
	}

	/* Run on the decode thread so a codec cannot be destroyed while decode()
	 * is using it.  Recreating the handle also clears buffered compressed data
	 * inside the format decoder and the remote MP3 decoder's bit reservoir. */
	if (handle->m_decode_h != NULL) {
		if (handle->m_decode_ctx->decode_uninit(handle->m_decode_h) != 0) {
			LISA_PLY_LOGE(TAG, "seek reset decode handle fail");
			result = FLOW_RET_ERR;
			goto RESET_DONE;
		}
		handle->m_decode_h = NULL;
	}

	if (handle->m_resample_ctx != NULL && handle->m_resample_init) {
		handle->m_resample_ctx->uninit(handle->m_resample_ctx);
		handle->m_resample_init = false;
	}
	handle->m_resample_multi = 0;
	handle->m_format_ready = false;
	handle->sample_rate = 0;
	handle->channel = 0;
	handle->bits = 0;

	LISA_PLY_LOGI(TAG, "decode state reset for seek");

RESET_DONE:
	handle->m_seek_reset_result = result;
	lisa_semaphore_give((lisa_semaphore_t *)handle->m_seek_reset_sem);
	if (result == FLOW_RET_OK &&
		lisa_semaphore_take((lisa_semaphore_t *)handle->m_seek_resume_sem,
				LISA_OS_WAIT_FOREVER) != LISA_OK) {
		LISA_PLY_LOGE(TAG, "wait seek resume fail");
		return FLOW_RET_ERR;
	}
	return result;
}

int lisa_decode_reset_for_seek(lisa_decode_t *h, uint32_t seek_ms)
{
	if (h == NULL || h->base.ctx == NULL || !h->base.ctx->running ||
		h->base.ctx->td_fini || h->base.vt.ctrl_func.seek == NULL ||
		h->base.vt.ctrl_func.continuee == NULL || h->m_seek_reset_sem == NULL) {
		return -1;
	}

	h->m_seek_reset_result = FLOW_RET_ERR;
	if (h->base.vt.ctrl_func.seek(&h->base, seek_ms) != 0) {
		return -1;
	}
	/* A completed stream may have its flow thread blocked in PAUSE. */
	if (h->base.vt.ctrl_func.continuee(&h->base) != 0) {
		return -1;
	}
	if (lisa_semaphore_take((lisa_semaphore_t *)h->m_seek_reset_sem,
			DECODE_SEEK_RESET_TIMEOUT_MS) != LISA_OK) {
		LISA_PLY_LOGE(TAG, "wait seek reset timeout");
		lisa_semaphore_give((lisa_semaphore_t *)h->m_seek_resume_sem);
		return -1;
	}
	return h->m_seek_reset_result == FLOW_RET_OK ? 0 : -1;
}

int lisa_decode_resume_after_seek(lisa_decode_t *h)
{
	if (h == NULL || h->m_seek_resume_sem == NULL) {
		return -1;
	}
	return lisa_semaphore_give((lisa_semaphore_t *)h->m_seek_resume_sem) ==
			LISA_OK ? 0 : -1;
}

int lisa_decode_stop_decode(lisa_decode_t *h)
{
	if (h) {
		h->m_will_exit = true;
		return 0;
	}
	return -1;
}

int lisa_decode_reset_complete(lisa_decode_t *h)
{
	if (h) {
		h->m_complete = false;
		return 0;
	}
	return -1;
}

int lisa_decode_exit_data_link(lisa_decode_t *h)
{
	if (h) {
		LISA_PLY_LOGD(TAG, "put exit decode data start");
		if (h->base.vt.data_func.input_data(&(h->base), NULL, FLOW_EXIT_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push exit data to que fail");
			return -1;
		}
		LISA_PLY_LOGD(TAG, "put exit decode data end");
		return 0;
	}
	return -1;
}

flow_ret decode_proc_data(void *h)
{
	// LISA_PLY_LOGV(TAG, "decode proc data [S]");
	lisa_decode_t *handle = (lisa_decode_t *)h;

	if (handle->m_complete) {
		// 已经完成再调用接口
		return FLOW_RET_PAUSE;
	}

	if (handle->m_decode_h == NULL) {
		int ret = lisa_demux_wait_parse_fmt(handle->m_lisa_demux);
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "wait parse fmt err");
			return FLOW_RET_ERR;
		}
		ret = _decode_handle_init(handle);
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "decode handle init err");
			return FLOW_RET_ERR;
		}
	}

	int16_t len = 0;
	memset(handle->m_get_param.user_buf, 0, handle->m_get_param.user_buf_size);

#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
	if (handle->m_lisa_demux && handle->m_lisa_demux->base.ctx) {
		decode_log_audio_cache(handle, handle->m_lisa_demux->base.ctx->fifo);
	}
#endif
	// 从Demux获取数据
	if (handle && handle->m_lisa_demux) {
		int pick_ret = handle->m_lisa_demux->base.vt.data_func.pick_data(
				&(handle->m_lisa_demux->base), &len, &handle->m_get_param);
		if (handle->m_shared_getbuf) {
			*handle->m_shared_getbuf = handle->m_get_param.user_buf;
			*handle->m_shared_getbuf_size = handle->m_get_param.user_buf_size;
		}
		if (pick_ret != 0) {
			// LISA_PLY_LOGE(TAG, "pop data fail from demux");
			// Pop失败时, 返回0, 忽略此次操作
			return FLOW_RET_OK;
		}
	}
	if (len == FLOW_PAUSE_DATA_LEN) {
		LISA_PLY_LOGI(TAG, "decode complete, all len %d, count %d", handle->m_dec_len, handle->m_dec_count);
		handle->m_complete = true;

		// 没有达到Prepared数量就解码结束
		if (handle->m_dec_count < handle->m_prepared_count) {
			LISA_PLY_LOGW(TAG, "decode count %d not enough", handle->m_dec_count);
			if (handle->m_cb) {
				handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_START, 0, handle->m_arg);
			}
		}

		// Demux没有数据需要解码了
		if (handle->m_cb) {
			handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_END, handle->m_dec_len, handle->m_arg);
		}
		// 添加Null长度为0的数据到队列, 告诉后续模块到此处结束
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_PAUSE_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push decode complete data to que fail");
		}
		// 暂停Decode
		return FLOW_RET_PAUSE;
	} else if (len == FLOW_EXIT_DATA_LEN) {
		LISA_PLY_LOGI(TAG, "decode exit, all len %d", handle->m_dec_len);
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_EXIT_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push exit data to que fail");
		}
		return FLOW_RET_EXIT;
	} else if (len == FLOW_DEMUX_ERROR_DATA_LEN) {
		LISA_PLY_LOGD(TAG, "receive decode error");
		// 添加Null长度为-3000的数据到队列, 告诉后续模块到此处结束
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_DECODE_ERROR_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push decode exit data to que fail");
		}
		return FLOW_RET_ERR;
	} else if (len == FLOW_CONTINUE_DATA_LEN) {
		LISA_PLY_LOGD(TAG, "decode continue");
		// 继续后续模块
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_CONTINUE_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push decode continue data to que fail");
		}
		return FLOW_RET_OK;
	} else if (len > 0) {
		// if (data != NULL) {
			// LISA_PLY_LOGI(TAG, "decode data %p, len %d", data, len);

			if (handle->m_will_exit) {
				LISA_PLY_LOGD(TAG, "ignore data when will exit");
				return FLOW_RET_OK;
			}

			// 调用解码接口
			uint8_t *dec_out = NULL;
			uint32_t dec_out_len = 0;
			int dec_ret = handle->m_decode_ctx->decode(
					handle->m_decode_h, handle->m_get_param.user_buf, len, &dec_out, &dec_out_len);
			// 释放解码前数据
			// mempool_free(data);
			// data = NULL;

			if (dec_ret != 0) {
				LISA_PLY_LOGE(TAG, "decode error %d", dec_ret);
				// 添加Null长度为FFFF的数据到队列, 告诉后续模块到此处结束
				if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_DECODE_ERROR_DATA_LEN) != 0) {
					LISA_PLY_LOGE(TAG, "push decode exit data to que fail");
				}
				// 回调外部: Decode失败
				if (handle->m_cb) {
					handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR, PLAYER_DECODE_ERR, handle->m_arg);
				}
				// 退出Decode线程
				return FLOW_RET_ERR;
			} else {
				// 解码一次后才能Format, 相关操作放到此处
				if (handle && handle->m_url_ctx && !handle->m_format_ready) {
					int parser_ret = _parser_data_format(handle);
					if (parser_ret != 0) {
						LISA_PLY_LOGE(TAG, "parser data format err");
						if (handle->m_cb) {
							handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR, PLAYER_DECODE_FORMAT_ERR,
									handle->m_arg);
						}
						return FLOW_RET_ERR;
					}
				}

				// throw data
				if (handle->m_is_need_throw) {
					if (handle->m_need_throw_len == 0) {
						handle->m_need_throw_len = 
							(handle->sample_rate * handle->channel * handle->bits * handle->m_throw_time_ms) / (8 * 1000);
						LISA_PLY_LOGD(TAG, "need throw data, len:%d time:%dms", handle->m_need_throw_len, handle->m_throw_time_ms);
					}
					handle->m_thrown_len += dec_out_len;
					LISA_PLY_LOGD(TAG, "throw data, len:%d total:%d", dec_out_len, handle->m_thrown_len);
					if (handle->m_thrown_len <= handle->m_need_throw_len) {
						if (handle->m_thrown_len == handle->m_need_throw_len) {
							// 下次不需要丢数据了
							handle->m_is_need_throw = false;
						}
						return FLOW_RET_OK;
					} else {
						int data_offset = handle->m_need_throw_len - (handle->m_thrown_len - dec_out_len);
						// 新的数据长度
						dec_out_len -= data_offset;
						LISA_PLY_LOGD(TAG, "new dec out data, len:%d", dec_out_len);
						uint8_t *dec_out_new = (uint8_t *)mempool_malloc(dec_out_len);
						memcpy(dec_out_new, dec_out + data_offset, dec_out_len);
						dec_out = dec_out_new;
						// 数据丢完以后重置标记位
						handle->m_is_need_throw = false;
					}
				}
				// 记录Decode次数
				handle->m_dec_count++;

				if (!(handle->m_resample_init)) {
					int ret = _resample_ctx_init(handle, handle->sample_rate);
					if (ret != 0) {
						LISA_PLY_LOGE(TAG, "resample context init err");
						return FLOW_RET_ERR;
					}
				}

				if (dec_out_len > 0) {
					struct dev_config_s *dev_cfg = lisa_track_get_dev_cfg(handle->m_track);
					uint32_t sample_count = (dec_out_len >> 1);

					int8_t *mixer_in_data = (int8_t *)dec_out;  // 混音或者复制前数据
					int8_t *mixer_out_data = mixer_in_data;  // 混音或者复制后数据
					uint32_t mixer_len = dec_out_len;  // 混音或者复制后数据长度
					bool has_mixer_or_copy = false;  // 标记是否混音

					// Mixer/Copy
					if (handle->channel == 2) {  // 双声道
						if (dev_cfg->channel == 2) {
							// 数据为双声道, 设备支持双声道, 不作混音/复制处理
						} else if (dev_cfg->channel == 1) {
							// 数据为双声道, 设备支持单声道, 混音处理
							has_mixer_or_copy = true;
							// 混音后的数据长度
							mixer_len = mixer_len >> 1;
							#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
							mixer_out_data = (int8_t *)lisa_mem_sram_alloc(mixer_len);
							#else
							mixer_out_data = (int8_t *)mempool_malloc(mixer_len);
							#endif
							// 转换数据是否正确
							pcm_mixer_stereo((int16_t *)mixer_in_data, (int16_t *)mixer_out_data,
									sample_count);
						} else {  // not support channel
							LISA_PLY_LOGE(TAG, "invalid channel, data chl: %d, dev chl: %d",
									handle->channel, dev_cfg->channel);
							// 回调外部: 不支持的通道配置
							if (handle->m_cb) {
								handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR,
										PLAYER_DECODE_UNSUPPORT_CHL_ERR, handle->m_arg);
							}
							// 退出Decode线程
							return FLOW_RET_ERR;
						}
					} else if (handle->channel == 1) {  // 单声道
						if (dev_cfg->channel == 1) {
							// 数据为单声道, 设备支持单声道, 不作混音/复制处理
						} else if (dev_cfg->channel == 2) {
							// 数据为单声道, 设备支持双声道, 复制处理
							has_mixer_or_copy = true;
							mixer_len = mixer_len << 1;
							#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
							mixer_out_data = (int8_t *)lisa_mem_sram_alloc(mixer_len);
							#else
							mixer_out_data = (int8_t *)mempool_malloc(mixer_len);
							#endif
							pcm_mixer_mono_to_stereo((int16_t *)mixer_in_data,
									(int16_t *)mixer_out_data, sample_count);
						} else {  // not support channel
							LISA_PLY_LOGE(TAG, "invalid channel, data chl: %d, dev chl: %d",
									handle->channel, dev_cfg->channel);
							// 回调外部: 不支持的通道配置
							if (handle->m_cb) {
								handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR,
										PLAYER_DECODE_UNSUPPORT_CHL_ERR, handle->m_arg);
							}
							// 退出Decode线程
							return FLOW_RET_ERR;
						}
					} else {
						LISA_PLY_LOGE(TAG, "not support channel %d for data", handle->channel);
						// 回调外部: 不支持的通道配置
						if (handle->m_cb) {
							handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_ERR,
									PLAYER_DECODE_UNSUPPORT_CHL_ERR, handle->m_arg);
						}
						// 退出Decode线程
						return FLOW_RET_ERR;
					}

					int8_t *resample_in_data = mixer_out_data;  // 重采样前数据
					int8_t *resample_out_data = resample_in_data;  // 重采样后数据
					uint32_t resample_len = mixer_len;  // 重采样后数据长度
					bool has_resample = false;  // 标记是否采样

					// Need resample
					if (handle->sample_rate != dev_cfg->sample_rate) {
						struct ResampleContext *resample_ctx = handle->m_resample_ctx;

						// Malloc memory for resample
						has_resample = true;
						resample_len = mixer_len * handle->m_resample_multi;
						#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
						resample_out_data = (int8_t *)lisa_mem_sram_alloc(resample_len);
						#else
						resample_out_data = (int8_t *)mempool_malloc(resample_len);
						#endif
						if (!resample_out_data) {
							LISA_PLY_LOGE(TAG, "resample output alloc failed, size %u", resample_len);
							if (has_mixer_or_copy && mixer_out_data) {
								#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
								lisa_mem_sram_free(mixer_out_data);
								#else
								mempool_free(mixer_out_data);
								#endif
							}
							return FLOW_RET_ERR;
						}

						// Resample process
						int resample_ret = resample_ctx->process2(resample_ctx,
								(int16_t *)resample_in_data, mixer_len,
								(int16_t *)resample_out_data, &resample_len);
						if (resample_ret != 0) {
							LISA_PLY_LOGE(TAG, "resample process failed %d", resample_ret);
							#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
							lisa_mem_sram_free(resample_out_data);
							if (has_mixer_or_copy && mixer_out_data) lisa_mem_sram_free(mixer_out_data);
							#else
							mempool_free(resample_out_data);
							if (has_mixer_or_copy && mixer_out_data) mempool_free(mixer_out_data);
							#endif
							return FLOW_RET_ERR;
						}
					}

					// 后处理得到的数据存储Decode Queue
					if (handle->base.vt.data_func.input_data(&(handle->base),
								(const uint8_t *)resample_out_data, resample_len) != 0) {
						LISA_PLY_LOGE(TAG, "push decode data to queue fail");
					} else {
						// LISA_PLY_LOGI(TAG, "push decode data to queue success");
					}

					// Release memory
					#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
					if (has_resample && resample_out_data) lisa_mem_sram_free(resample_out_data);
					if (has_mixer_or_copy && mixer_out_data) lisa_mem_sram_free(mixer_out_data);
					// int queue_len = handle->base.vt.data_func.data_length(&(handle->base));
					// if (queue_len > DECODE_PREPARED_COUNT) {
					// 	lisa_thread_set_priority(handle->base.ctx->td, DECODE_DATA_TD_PRIORITY - 1);
					// }
					#else
					if (has_resample && resample_out_data) mempool_free(resample_out_data);
					if (has_mixer_or_copy && mixer_out_data) mempool_free(mixer_out_data);
					#endif

				} else {
					LISA_PLY_LOGI(TAG, "decode success, but data len %d is invalid", dec_out_len);
				}
			}
			// 记录解码数据长度
			handle->m_dec_len += dec_out_len;
		// }
	}

	if (handle->m_dec_count < handle->m_prepared_count) {
		return FLOW_RET_OK;
	} else if (handle->m_dec_count == handle->m_prepared_count) {
		LISA_PLY_LOGI(TAG, "decode has ready");
		// 通知外部已Prepared
		if (handle->m_cb) {
			handle->m_cb(FLOW_DECODE, FLOW_EVT_AUDIO_START, 0, handle->m_arg);
		}
		// 暂停Decode线程
		return FLOW_RET_PAUSE;
	}
	// LISA_PLY_LOGV(TAG, "decode proc data [E]");
	return FLOW_RET_OK;
}
