#include <string.h>
#include "lisa_play.h"
#include "lisa_player.h"
#include "flow_base.h"
#include "stream/url.h"
#include "lisa_track.h"
#include "lisa_decode.h"
#include "utils/player_utils.h"
#include "lisa_mem.h"
#include "player_log.h"
#include "lisa_typedef.h"
#include "lisa_semaphore.h"
#include "lisa_mutex.h"
#include "lisa_time.h"
#include "mempool_util.h"

#define TAG "play"

/* 暂停淡出时长：丢弃 Track 环后，下游 tunner/DAC 仍有约 250ms 已排队的 PCM。 */
#define PLAY_PAUSE_FADE_OUT_MS (100U)

/* 由 app_player adapter 提供（同 arcs_track 对 audio_play_reset_for_seek 的用法）。 */
extern int audio_play_flush_for_stop(uint32_t fade_out_ms);

flow_ret play_proc_data_hook(void *h);
flow_ret play_proc_data(void *h);
flow_ret play_proc_hook(void *h, flow_ctl_state state);
int play_clear_data(void *h);

static uint32_t play_calc_play_ms(lisa_play_t *h)
{
	struct dev_config_s *dev_cfg = lisa_track_get_dev_cfg(h->m_track);
	const uint32_t sample_rate = dev_cfg->sample_rate;
	const uint8_t channel = dev_cfg->channel;
	const uint8_t bits = 16;

	if (sample_rate == 0 || channel == 0) return 0;

	uint64_t len_ms = h->proc_len * 1000U;
	uint64_t play_ms = (len_ms * 8U) /
			((uint64_t)sample_rate * (uint64_t)channel * (uint64_t)bits);
	return play_ms > INT32_MAX ? INT32_MAX : (uint32_t)play_ms;
}

static void play_update_progress(lisa_play_t *h, uint32_t processed_len, bool force,
		bool completed, bool allow_paused)
{
	if (!h || !h->m_progress_lock) return;

	uint32_t position_ms;
	uint32_t interval_ms;
	bool should_report = false;

	lisa_mutex_lock((lisa_mutex_t *)h->m_progress_lock, LISA_OS_WAIT_FOREVER);
	h->proc_len += processed_len;
	interval_ms = h->m_progress_interval_ms;
	if (interval_ms == 0 || (!force && !h->m_progress_active)) {
		if (completed) {
			h->m_progress_active = false;
		}
		lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);
		return;
	}

	position_ms = h->m_progress_base_ms + play_calc_play_ms(h);
	if (position_ms < h->m_progress_base_ms || position_ms > INT32_MAX) {
		position_ms = INT32_MAX;
	}
	if (completed && h->m_progress_duration_ms > 0) {
		position_ms = h->m_progress_duration_ms;
	} else if (h->m_progress_duration_ms > 0 && position_ms > h->m_progress_duration_ms) {
		position_ms = h->m_progress_duration_ms;
	}
	if (position_ms > INT32_MAX) position_ms = INT32_MAX;

	bool interval_reached = !h->m_progress_reported ||
			position_ms < h->m_last_progress_ms ||
			position_ms - h->m_last_progress_ms >= interval_ms;
	if (interval_ms > 0 && (force || (h->m_progress_active && interval_reached))) {
		h->m_last_progress_ms = position_ms;
		h->m_progress_reported = true;
		should_report = true;
	}
	if (completed) {
		h->m_progress_active = false;
	}
	lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);

	if (should_report && h->m_cb) {
		h->m_cb(FLOW_PLAY,
				completed ? FLOW_EVT_AUDIO_PROGRESS_COMPLETE :
				allow_paused ? FLOW_EVT_AUDIO_PROGRESS_SEEK : FLOW_EVT_AUDIO_PROGRESS,
				(int)position_ms, h->m_arg);
	}
}

lisa_play_t *lisa_play_create(
		struct lisa_decode_t *decode, int format, ls_track_t *track, flow_evt_callback cb, void *task_mem, void *arg)
{
	LISA_PLY_LOGI(TAG, "lisa play create [in]");

	lisa_play_t *handle = lisa_mem_calloc(1, sizeof(lisa_play_t));
	if (!handle) return NULL;

	handle->m_track = track;
	handle->m_track_id = lisa_track_gen_id(handle->m_track);
	if (handle->m_track_id == 0) {
		LISA_PLY_LOGE(TAG, "generate audio track id fail");
		goto LISA_PLAY_ERR_ID;
	}

	handle->m_thread_start_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(1);
	if (!handle->m_thread_start_sem) {
		LISA_PLY_LOGE(TAG, "create thread start semaphore fail");
		goto LISA_PLAY_ERR_SEM;
	}

	handle->m_progress_lock = (struct lisa_mutex_t *)lisa_mutex_create();
	if (!handle->m_progress_lock) {
		LISA_PLY_LOGE(TAG, "create progress mutex fail");
		goto LISA_PLAY_ERR_PROGRESS_LOCK;
	}

	handle->m_lisa_decode = decode;
	handle->m_cb = cb;
	handle->m_arg = arg;
	handle->proc_len = 0;
	handle->m_first_pause = true;
	handle->m_first_data_hook = true;
	handle->m_complete = false;
	handle->m_progress_interval_ms = 0;

	LISA_PLY_LOGI(TAG, "Play Param [ %d %d %u ]",
						PLAY_DATA_TD_PRIORITY,
						PLAY_DATA_TD_STACK_SIZE,
						PLAY_DATA_YIELD_MAX);
	
	handle->m_get_param.user_buf_size = 2048;
	handle->m_get_param.user_buf = lisa_mem_alloc(handle->m_get_param.user_buf_size);
	handle->m_get_param.user_realloc = lisa_mem_realloc;
	if (!(handle->m_get_param.user_buf)) {
		LISA_PLY_LOGE(TAG, "malloc get param buf %d fail", handle->m_get_param.user_buf_size);
		goto LISA_PLAY_ERR_GET_PARAM;
	}

	flow_func_t func = {0};
	func.proc_func.proc_data_hook = play_proc_data_hook;
	func.proc_func.proc_data = play_proc_data;
	func.proc_func.proc_hook = play_proc_hook;
	func.data_func.clear_data = play_clear_data;
	flow_attr_t attr = {
			.name = "play",
			.yield_max = PLAY_DATA_YIELD_MAX,
			.que_addr = NULL,  // 不需要Queue
			.que_buf_size = 0,
			.que_cap = 0,
			.td_priority = PLAY_DATA_TD_PRIORITY,
			.td_stack = task_mem,
			.td_stack_size = PLAY_DATA_TD_STACK_SIZE,
			.arg = (void *)handle,
	};
	int ret = flow_base_init(&handle->base, &func, &attr);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "flow base init fail");
		goto LISA_PLAY_ERR_FLOW;
	}

	LISA_PLY_LOGI(TAG, "lisa play create [out]");
	return handle;

LISA_PLAY_ERR_FLOW:
	lisa_mem_free(handle->m_get_param.user_buf);
LISA_PLAY_ERR_GET_PARAM:
	if (handle->m_progress_lock) lisa_mutex_delete((lisa_mutex_t *)handle->m_progress_lock);
LISA_PLAY_ERR_PROGRESS_LOCK:
	lisa_semaphore_delete((lisa_semaphore_t *)(handle->m_thread_start_sem));
LISA_PLAY_ERR_SEM:
	handle->m_track_id = 0;
LISA_PLAY_ERR_ID:
	if (handle) lisa_mem_free(handle);
	LISA_PLY_LOGI(TAG, "lisa play create [err]");
	return NULL;
}

static void play_discard_pending_pcm(lisa_play_t *h, const char *phase)
{
	uint32_t started_ms = (uint32_t)lisa_os_get_tick_ms();
	int ret = lisa_track_flush(h->m_track, h->m_track_id);
	uint32_t elapsed_ms = (uint32_t)lisa_os_get_tick_ms() - started_ms;

	if (ret != 0) {
		LISA_PLY_LOGW(TAG,
				"reset discard phase=%s id=%u ret=%d cost_ms=%u; keep waiting for shutdown",
				phase, (unsigned)h->m_track_id, ret, (unsigned)elapsed_ms);
	} else {
		LISA_PLY_LOGI(TAG,
				"reset discard phase=%s id=%u ret=0 cost_ms=%u",
				phase, (unsigned)h->m_track_id, (unsigned)elapsed_ms);
	}
}

void lisa_play_destory(lisa_play_t *h)
{
	lisa_play_destory_ex(h, false);
}

void lisa_play_destory_ex(lisa_play_t *h, bool discard)
{
	uint32_t started_ms = 0U;

	LISA_PLY_LOGI(TAG, "lisa play destory [in]");
	if (!h) return;

	if (discard && h->base.ctx) {
		flow_ctx_t *ctx = h->base.ctx;

		/* 沿用 flow_base_uninit 的退出请求方式；此处只发请求，不释放 ctx。 */
		ctx->need_pause = false;
		ctx->need_start = false;
		ctx->state = FLOW_CTL_EXIT;
		lisa_semaphore_give(ctx->lock);
	}

	/* 先唤醒；线程退出前保留该信号量，proc_data_hook 仍可能访问它。 */
	if (h->m_thread_start_sem) {
		lisa_semaphore_give((lisa_semaphore_t *)h->m_thread_start_sem);
	}

	/* 先取消等待写入的旧 PCM，避免 join 本身被满 Track 阻塞。 */
	if (discard) {
		play_discard_pending_pcm(h, "pre_join");
		started_ms = (uint32_t)lisa_os_get_tick_ms();
	}

	flow_base_uninit(&h->base);

	if (discard) {
		LISA_PLY_LOGI(TAG, "reset discard phase=join id=%u cost_ms=%u",
				(unsigned)h->m_track_id,
				(unsigned)((uint32_t)lisa_os_get_tick_ms() - started_ms));
		/* play 已退出，清掉它在首次 flush 周围可能补入的最后一段 PCM。 */
		play_discard_pending_pcm(h, "post_join");
		started_ms = (uint32_t)lisa_os_get_tick_ms();
	}

	/* 即使 flush 超时，也必须等实际 stop 完成后才能归还 ID 和销毁对象。 */
	lisa_track_give_owner(h->m_track, h->m_track_id);

	if (discard) {
		LISA_PLY_LOGI(TAG, "reset discard phase=release id=%u cost_ms=%u",
				(unsigned)h->m_track_id,
				(unsigned)((uint32_t)lisa_os_get_tick_ms() - started_ms));
	}

	if (h->m_thread_start_sem) {
		lisa_semaphore_delete((lisa_semaphore_t *)h->m_thread_start_sem);
		h->m_thread_start_sem = NULL;
	}
	if (h->m_progress_lock) {
		lisa_mutex_delete((lisa_mutex_t *)h->m_progress_lock);
		h->m_progress_lock = NULL;
	}

	if (h->m_get_param.user_buf) {
		lisa_mem_free(h->m_get_param.user_buf);
	}

	// 归还ID
	lisa_track_free_id(h->m_track, h->m_track_id);
	lisa_mem_free(h);
	LISA_PLY_LOGI(TAG, "lisa play destory [out]");
}

uint32_t lisa_play_get_play_ms(lisa_play_t *h)
{
	if (!h || !h->m_progress_lock) return 0;

	lisa_mutex_lock((lisa_mutex_t *)h->m_progress_lock, LISA_OS_WAIT_FOREVER);
	uint32_t play_ms = play_calc_play_ms(h);
	lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);
	return play_ms;
}

void lisa_play_set_progress_interval(lisa_play_t *h, uint32_t interval_ms)
{
	if (!h || !h->m_progress_lock) return;

	lisa_mutex_lock((lisa_mutex_t *)h->m_progress_lock, LISA_OS_WAIT_FOREVER);
	h->m_progress_interval_ms = interval_ms;
	h->m_progress_reported = false;
	lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);
}

void lisa_play_set_progress_context(lisa_play_t *h, uint32_t base_ms, uint32_t duration_ms)
{
	if (!h || !h->m_progress_lock) return;

	lisa_mutex_lock((lisa_mutex_t *)h->m_progress_lock, LISA_OS_WAIT_FOREVER);
	h->m_progress_base_ms = base_ms;
	h->m_progress_duration_ms = duration_ms;
	h->m_last_progress_ms = base_ms;
	h->m_progress_reported = false;
	lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);
}

void lisa_play_set_progress_active(lisa_play_t *h, bool active)
{
	if (!h || !h->m_progress_lock) return;

	lisa_mutex_lock((lisa_mutex_t *)h->m_progress_lock, LISA_OS_WAIT_FOREVER);
	h->m_progress_active = active;
	lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);
}

void lisa_play_report_progress(lisa_play_t *h, bool completed)
{
	play_update_progress(h, 0, true, completed, false);
}

void lisa_play_report_seek_progress(lisa_play_t *h)
{
	play_update_progress(h, 0, true, false, true);
}

uint32_t lisa_play_get_progress_duration(lisa_play_t *h)
{
	if (!h || !h->m_progress_lock) return 0;

	lisa_mutex_lock((lisa_mutex_t *)h->m_progress_lock, LISA_OS_WAIT_FOREVER);
	uint32_t duration_ms = h->m_progress_duration_ms;
	lisa_mutex_unlock((lisa_mutex_t *)h->m_progress_lock);
	return duration_ms;
}

int lisa_play_wait_thread_start(lisa_play_t *h)
{
	if (h && h->m_thread_start_sem) {
		if (h->m_first_data_hook) {
			LISA_PLY_LOGI(TAG, "wait play td start...");
			lisa_semaphore_take((lisa_semaphore_t *)(h->m_thread_start_sem), LISA_OS_WAIT_FOREVER);
			LISA_PLY_LOGI(TAG, "wait play td start success");
		}
	} else {
		LISA_PLY_LOGE(TAG, "play handle is null");
		return -1;
	}
	return 0;
}

uint32_t lisa_play_clear_data(lisa_play_t *h)
{
	return play_clear_data(h);
}

flow_ret play_proc_data_hook(void *h)
{
	lisa_play_t *handle = (lisa_play_t *)h;
	if (handle->m_first_data_hook) {
		lisa_semaphore_give((lisa_semaphore_t *)(handle->m_thread_start_sem));
		handle->m_first_data_hook = false;
	}
	return FLOW_RET_OK;
}

flow_ret play_proc_data(void *h)
{
	// LISA_PLY_LOGV(TAG, "play proc data [S]");

	lisa_play_t *handle = (lisa_play_t *)h;
	uint32_t track_generation = lisa_track_get_generation(handle->m_track);

	// Play模块第一次不需要播放, 先暂停
	if (handle->m_first_pause) {
		handle->m_first_pause = false;
		return FLOW_RET_PAUSE;
	}

	// 从Decode获取数据
	int16_t len = 0;
	memset(handle->m_get_param.user_buf, 0, handle->m_get_param.user_buf_size);

	if (handle && handle->m_lisa_decode) {
		int pick_ret = handle->m_lisa_decode->base.vt.data_func.pick_data(
				&(handle->m_lisa_decode->base), &len, &handle->m_get_param);
		if (pick_ret != 0) {
			// LISA_PLY_LOGE(TAG, "pop data fail from decode");
			// Pop失败时, 返回0, 忽略此次操作
			return FLOW_RET_OK;
		}
	}
	#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
	// int queue_len = handle->base.vt.data_func.data_length(&(handle->m_lisa_decode->base));
	// if (queue_len <= PLAY_DATA_PRIORITY_MIN_SIZE) {
	// 	lisa_thread_set_priority(handle->m_lisa_decode->base.ctx->td, DECODE_DATA_TD_PRIORITY);
	// }
	#endif

	if (len == FLOW_PAUSE_DATA_LEN) {
		// Decode没有数据需要播放了
		LISA_PLY_LOGI(TAG, "play complete, all len %llu", (unsigned long long)handle->proc_len);
		handle->m_complete = true;

		lisa_track_write(handle->m_track, handle->m_track_id, NULL, 0);
		lisa_play_report_progress(handle, true);

		if (handle->m_cb) {
			handle->m_cb(FLOW_PLAY, FLOW_EVT_AUDIO_END,
					handle->proc_len > INT32_MAX ? INT32_MAX : (int)handle->proc_len,
					handle->m_arg);
		}
		// 没有数据了, 暂停Play
		return FLOW_RET_PAUSE;
	} else if (len == FLOW_EXIT_DATA_LEN) {
		LISA_PLY_LOGI(TAG, "play exit, all len %llu", (unsigned long long)handle->proc_len);
		return FLOW_RET_EXIT;
	} else if (len == FLOW_DECODE_ERROR_DATA_LEN) {
		LISA_PLY_LOGE(TAG, "play receive decode error");
		return FLOW_RET_ERR;
	} else if (len == FLOW_CONTINUE_DATA_LEN) {
		LISA_PLY_LOGD(TAG, "play continue");
		return FLOW_RET_OK;
	} else if (len > 0) {
		// 此处将获取的数据直接交给硬件播放
		int w_ret = lisa_track_write_generation(handle->m_track,
				handle->m_track_id, handle->m_get_param.user_buf, len,
				track_generation);
		if (w_ret < 0) {
			LISA_PLY_LOGE(TAG, "track write fail %d", w_ret);
			if (handle->m_cb) {
				handle->m_cb(FLOW_PLAY, FLOW_EVT_AUDIO_ERR, PLAYER_PLAY_WRITE_ERR, handle->m_arg);
			}
			return FLOW_RET_ERR;
		}

		play_update_progress(handle, (uint32_t)len, false, false, false);
	}

	// LISA_PLY_LOGV(TAG, "play proc data [E]");
	return FLOW_RET_OK;
}

flow_ret play_proc_hook(void *h, flow_ctl_state state)
{
	LISA_PLY_LOGI(TAG, "play hook, flow state %d", state);
	lisa_play_t *handle = (lisa_play_t *)h;
	if (handle) {
		switch (state) {
			case FLOW_CTL_PLAY: {
				// 获取播放权限
				lisa_track_take_owner(handle->m_track, handle->m_track_id);
			} break;
			case FLOW_CTL_PAUSE: {
				/* 同 STOP：track_stop 会先把整环（约 680ms）播完才停，暂停后
				 * 还会继续出声，焦点抢占方也要等这段放完才拿到 Track。
				 * 这段 PCM 播完后本就被清空、恢复时不会重放，丢弃不增加跳变；
				 * 恢复时 track_start 会重新挂淡入。 */
				play_discard_pending_pcm(handle, "pause");
				/* 必须在丢弃之后：此时 Track 不再送旧 PCM，淡出后不会被残帧
				 * 触发的"首笔写入淡入"重新拉起音量。下游已排队的那段随增益
				 * 一起淡掉，下一次输出（恢复或其它播放器）从静音淡入。 */
				(void)audio_play_flush_for_stop(PLAY_PAUSE_FADE_OUT_MS);
				// 归还播放权限
				lisa_track_give_owner(handle->m_track, handle->m_track_id);
			} break;
			case FLOW_CTL_STOP: {
				/* STOP 是打断语义：趁仍持有 Track 先丢弃环里未播放的旧 PCM，
				 * 否则 track_stop 会以原音量把整环（约 680ms）播完，切歌时
				 * 残留上一首的尾音。自然播完不走 STOP，歌尾仍完整排空。 */
				play_discard_pending_pcm(handle, "stop");
				// 归还播放权限
				lisa_track_give_owner(handle->m_track, handle->m_track_id);
			} break;
			case FLOW_CTL_EXIT: {
				// 归还播放权限
				lisa_track_give_owner(handle->m_track, handle->m_track_id);
			} break;
			default:
				break;
		}
	}

	return FLOW_RET_OK;
}

int play_clear_data(void *h)
{
	// 重置播放长度数据
	lisa_play_t *handle = (lisa_play_t *)h;
	lisa_mutex_lock((lisa_mutex_t *)handle->m_progress_lock, LISA_OS_WAIT_FOREVER);
	handle->proc_len = 0;
	handle->m_progress_reported = false;
	handle->m_progress_active = false;
	lisa_mutex_unlock((lisa_mutex_t *)handle->m_progress_lock);
	return 0;
}
