#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "flow_base.h"
#include "mempool_util.h"
#include <lisa_mem.h>
#include <player_log.h>

#define TAG "flow"

int flow_input_data(void *base, const uint8_t *data, int len);
int flow_pick_data(void *base, int16_t *len, que_buf_get_param_t *param);
int flow_data_length(void *base);
int flow_clear_data(void *base);
int flow_start(void *base);
int flow_pause(void *base);
int flow_resume(void *base);
int flow_stop(void *base);
int flow_seek(void *base, uint32_t ms);
int flow_continuee(void *base);
int flow_reset_flag(void *base);
int flow_data_full(void *base);
int flow_set_app_data_hook(void *base, flow_data_hook app_data_hook);

void _flow_thread_func(void *arg);

#define FLOW_INPUT_DATA_RETRY_TIME (10)  // 单位ms
#define FLOW_INPUT_DATA_RETRY_COUNT (100)  // 次数

int flow_base_init(flow_base_t *h, flow_func_t *vt, flow_attr_t *attr)
{
	if (!h) return -1;
	flow_base_t *handle = h;

	char usr_name[32] = {0};
	lisa_thread_attr_t td_attr;

	// 赋值函数
	handle->vt.data_func.input_data = flow_input_data;
	handle->vt.data_func.pick_data = flow_pick_data;
	handle->vt.data_func.clear_data = flow_clear_data;
	handle->vt.data_func.data_length = flow_data_length;
	handle->vt.data_func.reset_flag = flow_reset_flag;
	handle->vt.data_func.data_full = flow_data_full;
	handle->vt.data_func.set_app_data_hook = flow_set_app_data_hook;
	handle->vt.proc_func.pre_proc_data =
			(vt && vt->proc_func.pre_proc_data) ? vt->proc_func.pre_proc_data : NULL;
	handle->vt.proc_func.proc_data =
			(vt && vt->proc_func.proc_data) ? vt->proc_func.proc_data : NULL;
	handle->vt.proc_func.proc_data_seek =
			(vt && vt->proc_func.proc_data_seek) ? vt->proc_func.proc_data_seek : NULL;
	handle->vt.proc_func.proc_hook =
			(vt && vt->proc_func.proc_hook) ? vt->proc_func.proc_hook : NULL;
	handle->vt.proc_func.proc_data_hook =
			(vt && vt->proc_func.proc_data_hook) ? vt->proc_func.proc_data_hook : NULL;
	handle->vt.ctrl_func.start = (vt && vt->ctrl_func.start) ? vt->ctrl_func.start : flow_start;
	handle->vt.ctrl_func.pause = (vt && vt->ctrl_func.pause) ? vt->ctrl_func.pause : flow_pause;
	handle->vt.ctrl_func.resume = (vt && vt->ctrl_func.resume) ? vt->ctrl_func.resume : flow_resume;
	handle->vt.ctrl_func.stop = (vt && vt->ctrl_func.stop) ? vt->ctrl_func.stop : flow_stop;
	handle->vt.ctrl_func.seek = (vt && vt->ctrl_func.seek) ? vt->ctrl_func.seek : flow_seek;
	handle->vt.ctrl_func.continuee = (vt && vt->ctrl_func.continuee) ? vt->ctrl_func.continuee : flow_continuee;

	// 赋值名称
	const int attr_name_len = strlen(attr->name);
	handle->name = (char *)lisa_mem_alloc(attr_name_len + 1);
	if (!handle->name) {
		LISA_PLY_LOGE(TAG, "%s flow: malloc name fail", attr->name);
		goto FLOW_BASE_ERR;
	}
	memcpy(handle->name, attr->name, attr_name_len + 1);
	handle->yield_max = attr->yield_max;

	// 创建上下文
	flow_ctx_t *ctx = (flow_ctx_t *)lisa_mem_calloc(1, sizeof(flow_ctx_t));
	if (!ctx) {
		LISA_PLY_LOGE(TAG, "%s flow: malloc ctx fail", handle->name);
		goto FLOW_BASE_ERR_CTX;
	}
	handle->ctx = ctx;
	ctx->arg = attr->arg;
	ctx->state = FLOW_CTL_PLAY;
	ctx->need_seek = false;
	ctx->need_pause = false;
	ctx->need_start = false;
	ctx->yield_count = 0;
	ctx->app_data_hook = NULL;

	// 创建互斥锁
	ctx->lock = lisa_semaphore_create(1);
	if (!ctx->lock) {
		LISA_PLY_LOGE(TAG, "%s flow: create lock fail", attr->name);
		goto FLOW_BASE_ERR_LOCK;
	}

	// 创建消息队列
	if (attr->que_addr != NULL) {
		sprintf(usr_name, "%s_que", attr->name);
		que_buf_func func = {
			.m_malloc = mempool_malloc,
			.m_free = mempool_free,
		};
		ctx->fifo = queue_buf_create(usr_name, attr->que_addr, attr->que_buf_size, attr->que_cap, func);
		if (!ctx->fifo) {
			LISA_PLY_LOGE(TAG, "%s flow: create queue buffer fail", attr->name);
			goto FLOW_BASE_ERR_QUE;
		}
	} else {
		ctx->fifo = NULL;
	}

	sprintf(usr_name, "%s_td", attr->name);
	td_attr.name = (uint8_t *)usr_name;
	td_attr.priority = attr->td_priority;
	td_attr.stack_size = attr->td_stack_size;

	// 创建线程
	ctx->running = true;
	ctx->td_fini = false;
#ifdef PLAYER_PLATFORM_FREERTOS
	ctx->td = lisa_thread_create_bymem(&td_attr, attr->td_stack, _flow_thread_func, handle);
#else
	ctx->td = lisa_thread_create(&td_attr, _flow_thread_func, handle);
#endif
	if (!handle->ctx->td) {
		LISA_PLY_LOGE(TAG, "%s flow: create thread fail", attr->name);
		goto FLOW_BASE_ERR_TD;
	}
	LISA_PLY_LOGD(TAG, "%s flow: thread %p", attr->name, ctx->td);

	return 0;

FLOW_BASE_ERR_TD:
	if (ctx->fifo) queue_buf_destory(ctx->fifo);
FLOW_BASE_ERR_QUE:
	if (ctx->lock) lisa_semaphore_delete(ctx->lock);
FLOW_BASE_ERR_LOCK:
	if (handle->ctx) lisa_mem_free(handle->ctx);
FLOW_BASE_ERR_CTX:
	if (handle->name) lisa_mem_free(handle->name);
FLOW_BASE_ERR:
	return -1;
}

#define FLOW_THREAD_EXIT_POLL_MS (10)
/* 每等待 1s 告警一次 */
#define FLOW_THREAD_EXIT_WARN_COUNT (1000 / FLOW_THREAD_EXIT_POLL_MS)
void flow_base_uninit(flow_base_t *h)
{
	if (!h) return;

	LISA_PLY_LOGD(TAG, "%s flow: uninit [in]", h->name);
	if (h->ctx) {
		flow_ctx_t *ctx = h->ctx;
		// 清除队列
		if (ctx->fifo) queue_buf_clear(ctx->fifo);
		// 标记退出状态
		// flow_ctl_state pre_state = h->ctx->state;
		// 置为退出状态
		h->ctx->state = FLOW_CTL_EXIT;
		LISA_PLY_LOGD(TAG, "%s flow: set need pause to false", h->name);
		h->ctx->need_pause = false;
		LISA_PLY_LOGD(TAG, "%s flow: set need start to false", h->name);
		h->ctx->need_start = false;
		// 释放锁
		LISA_PLY_LOGD(TAG, "%s flow: unlock", h->name);
		lisa_semaphore_give(ctx->lock);

		/* 必须等线程真正退出后才能释放资源：ctx、flow 句柄、线程栈、队列缓存
		 * 和 URL 上下文都会随后被释放或被下一次播放复用，超时放手即 use-after-free。
		 * 线程内的阻塞点须自行响应中断；这里只周期性告警，便于定位未响应的阻塞点。 */
		uint32_t check_count = 0;
		int full = 0;
		while (!__atomic_load_n(&ctx->td_fini, __ATOMIC_ACQUIRE)) {
			LISA_PLY_LOGV(TAG, "%s flow wait exit", h->name);
			check_count++;
			if (ctx->fifo) {
				full = queue_buf_is_full(ctx->fifo);
				if (full == 1) {
					LISA_PLY_LOGW(TAG, "%s flow queue is full", h->name);
				}
				queue_buf_clear(ctx->fifo);
			}
			lisa_thread_mdelay(FLOW_THREAD_EXIT_POLL_MS);

			h->ctx->state = FLOW_CTL_EXIT;
			lisa_semaphore_give(ctx->lock);

			if (check_count % FLOW_THREAD_EXIT_WARN_COUNT == 0) {
				LISA_PLY_LOGW(TAG, "%s flow thread still running after %u ms", h->name,
						(unsigned)(check_count * FLOW_THREAD_EXIT_POLL_MS));
			}
		}
		if (check_count >= FLOW_THREAD_EXIT_WARN_COUNT) {
			LISA_PLY_LOGW(TAG, "%s flow thread exit after %u ms", h->name,
					(unsigned)(check_count * FLOW_THREAD_EXIT_POLL_MS));
		} else {
			LISA_PLY_LOGD(TAG, "%s flow thread exit success", h->name);
		}

#if !defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)
		lisa_thread_delete(ctx->td);
#endif

		// 销毁锁
		if (ctx->lock) {
			lisa_semaphore_delete(ctx->lock);
		}
		// 释放Queue Buffer
		if (ctx->fifo) {
			queue_buf_destory(ctx->fifo);
		}
		// 销毁上下文
		lisa_mem_free(ctx);
	}
	LISA_PLY_LOGD(TAG, "%s flow: uninit [out]", h->name);
	// 销毁名称
	if (h->name) lisa_mem_free(h->name);
}

static void _flow_loop_yield(flow_base_t *handle)
{
	handle->ctx->yield_count++;
	// LISA_PLY_LOGV(TAG, "%s flow: proc normal", handle->name);
	lisa_semaphore_give(handle->ctx->lock);
	if(handle->ctx->yield_count >= handle->yield_max) {
		handle->ctx->yield_count = 0;
		// Note: 释放时间片
		lisa_thread_yield();
	}
}

void _flow_thread_func(void *arg)
{
	flow_base_t *handle = (flow_base_t *)arg;

	LISA_PLY_LOGD(TAG, "%s flow: thread in", handle->name);
	int proc_ret = FLOW_RET_ERR;

	// 预处理
	if (handle->vt.proc_func.pre_proc_data) {
		int pre_proc_ret = handle->vt.proc_func.pre_proc_data(handle->ctx->arg);
		if (pre_proc_ret != FLOW_RET_OK) {
			LISA_PLY_LOGE(TAG, "%s flow: pre proc fail", handle->name);
			lisa_semaphore_give(handle->ctx->lock);
			__atomic_store_n(&handle->ctx->td_fini, true, __ATOMIC_RELEASE);
			return;
		}
	}

	bool is_first = true;
	while (handle->ctx->running) {
		proc_ret = FLOW_RET_ERR;

		if (!is_first) {
			if (handle->vt.proc_func.proc_data_hook) {
				handle->vt.proc_func.proc_data_hook(handle->ctx->arg);
			}
			lisa_semaphore_take(handle->ctx->lock, LISA_OS_WAIT_FOREVER);
		} else {
			is_first = false;
		}

		// 生产数据前退出判断
		if (handle->ctx->state == FLOW_CTL_EXIT) {
			LISA_PLY_LOGD(TAG, "%s flow: ready exit by self", handle->name);
			if(handle->ctx->lock != NULL) {
				lisa_semaphore_give(handle->ctx->lock);
			}
			handle->ctx->running = false;
			break;
		}

		/* STOP is a parked state.  flow_stop() has already run the stop hook
		 * (which releases shared resources), so do not call proc_data again while
		 * waiting for the next explicit start. */
		if (handle->ctx->state == FLOW_CTL_STOP) {
			continue;
		}

		// Seek 判断
		if (handle->ctx->need_seek && handle->vt.proc_func.proc_data_seek) {
			handle->ctx->need_seek = false;
			LISA_PLY_LOGD(TAG, "%s flow: ready seek to %d", handle->name, handle->ctx->seek_ms);
			int seek_ret =
					handle->vt.proc_func.proc_data_seek(handle->ctx->arg, handle->ctx->seek_ms);
			if (seek_ret != FLOW_RET_OK) {
				// Seek失败
				LISA_PLY_LOGE(TAG, "%s flow: seek error", handle->name);
				continue;
			}
		}

		// 生产数据
		if (handle->vt.proc_func.proc_data) {
			proc_ret = handle->vt.proc_func.proc_data(handle->ctx->arg);
		}

		// 生产数据后退出判断
		if (handle->ctx->state == FLOW_CTL_EXIT) {
			LISA_PLY_LOGD(TAG, "%s flow: ready exit by uninit", handle->name);
			if(handle->ctx->lock != NULL) {
				lisa_semaphore_give(handle->ctx->lock);
			}
			handle->ctx->running = false;
			break;
		}

		/* A stop may race with proc_data().  Do not enter the pause/error
		 * handling below or schedule another iteration after the stop hook has
		 * handed the track to another owner. */
		if (handle->ctx->state == FLOW_CTL_STOP) {
			continue;
		}

		// 暂停判断
		if (handle->ctx->need_pause) {
			LISA_PLY_LOGD(TAG, "%s execute paused", handle->name);
			handle->ctx->need_pause = false;
			handle->ctx->state = FLOW_CTL_PAUSE;
			if (handle->vt.proc_func.proc_hook) {
				handle->vt.proc_func.proc_hook(handle->ctx->arg, FLOW_CTL_PAUSE);
			}
			// 继续后续模块
			flow_input_data(handle, NULL, FLOW_CONTINUE_DATA_LEN);
			continue;
		}

		// 数据处理结果
		if (proc_ret == FLOW_RET_PAUSE) {
			if (handle->ctx->need_start)
			{
				handle->ctx->need_start = false;
				LISA_PLY_LOGD(TAG, "%s flow: user need start", handle->name);
				_flow_loop_yield(handle);
			}
			else
			{
				handle->ctx->state = FLOW_CTL_PAUSE;
				LISA_PLY_LOGD(TAG, "%s flow: has paused by self", handle->name);
			}
		} else if (proc_ret == FLOW_RET_EXIT) {
			LISA_PLY_LOGD(TAG, "%s flow: exit...", handle->name);
			handle->ctx->state = FLOW_CTL_EXIT;
			handle->vt.proc_func.proc_hook(handle->ctx->arg, FLOW_CTL_EXIT);
			if(handle->ctx->lock != NULL) {
				lisa_semaphore_give(handle->ctx->lock);
			}
			handle->ctx->running = false;
			break;
		} else if (proc_ret == FLOW_RET_ERR) {
			LISA_PLY_LOGD(TAG, "%s flow: exit...", handle->name);
			handle->ctx->state = FLOW_CTL_EXIT;
			handle->vt.proc_func.proc_hook(handle->ctx->arg, FLOW_CTL_EXIT);
			if(handle->ctx->lock != NULL) {
				lisa_semaphore_give(handle->ctx->lock);
			}
			handle->ctx->running = false;
			break;
		} else {
			_flow_loop_yield(handle);
		}
	}

	LISA_PLY_LOGD(TAG, "%s flow: thread out", handle->name);
	/* 发布退出后 uninit 会立即释放 ctx/handle，此后不得再访问二者。 */
	__atomic_store_n(&handle->ctx->td_fini, true, __ATOMIC_RELEASE);
}

int flow_input_data(void *base, const uint8_t *data, int len)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle || !handle->ctx || !handle->ctx->fifo) return -1;

	int push_ret = queue_buf_put(handle->ctx->fifo, (uint8_t *)data, len);
	if (push_ret != 0) {
		LISA_PLY_LOGE(TAG, "push %s data to que fail", handle->name);
	}

	if (handle->ctx->app_data_hook != NULL && data != NULL && len > 0) {
		handle->ctx->app_data_hook((const char *)data, len);
	}
	return 0;
}

int flow_pick_data(void *base, int16_t *len, que_buf_get_param_t *param)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle || !handle->ctx || !handle->ctx->fifo) {
		return -1;
	}

	int pop_ret = queue_buf_get(handle->ctx->fifo, len, param);
	if (pop_ret != 0) {
		// LISA_PLY_LOGE(TAG, "pop %s data from que fail", handle->name);
		return -1;
	}
	return 0;
}

int flow_data_length(void *base)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle || !handle->ctx) return -1;
	return queue_buf_size(handle->ctx->fifo);
}

int flow_clear_data(void *base)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle || !handle->ctx) return -1;

	if (handle->ctx->fifo) {
		LISA_PLY_LOGD(TAG, "%s flow: clear data [in]", handle->name);
		// 有队列时清空数据
		queue_buf_clear(handle->ctx->fifo);
		LISA_PLY_LOGD(TAG, "%s flow: clear data [out]", handle->name);
	} else {
		// 没有FIFO的模块不用清除
	}
	return 0;
}

int flow_start(void *base)
{
	if (!base) return -1;

	flow_base_t *handle = (flow_base_t *)base;
	if (!handle->ctx) return -1;

	if (handle->ctx->state == FLOW_CTL_PAUSE || handle->ctx->state == FLOW_CTL_STOP) {
		handle->ctx->state = FLOW_CTL_PLAY;

		if (handle->vt.proc_func.proc_hook) {
			handle->vt.proc_func.proc_hook(handle->ctx->arg, FLOW_CTL_PLAY);
		}
		lisa_semaphore_give(handle->ctx->lock);
		LISA_PLY_LOGD(TAG, "%s flow: has started", handle->name);
		return 0;
	} else {
		if (handle->ctx->state == FLOW_CTL_PLAY)
		{
			LISA_PLY_LOGD(TAG, "%s flow: has start, mark need start", handle->name);
			handle->ctx->need_start = true;
			return 0;
		}
		else
		{
			LISA_PLY_LOGW(TAG, "%s flow: has start, invalid operation", handle->name);
		}
	}
	return -1;
}

int flow_pause(void *base)
{
	if (!base) return -1;

	flow_base_t *handle = (flow_base_t *)base;
	if (!handle->ctx) return -1;

	if (handle->ctx->state == FLOW_CTL_PLAY) {
		LISA_PLY_LOGD(TAG, "%s ready pause", handle->name);
		handle->ctx->need_pause = true;
		handle->ctx->need_start = false;
		return 0;
	} else if (handle->ctx->state == FLOW_CTL_PAUSE) {
		LISA_PLY_LOGW(TAG, "%s already pause", handle->name);
		return 0;
	} else {
		LISA_PLY_LOGW(TAG, "%s state isnt play %d, invalid pause",
							handle->name, handle->ctx->state);
	}
	return -1;
}

int flow_resume(void *base)
{
	if (!base) return -1;

	flow_base_t *handle = (flow_base_t *)base;
	if (!handle->ctx) return -1;

	if (handle->ctx->need_pause) {
		handle->ctx->need_pause = false;
	} else {
		handle->vt.ctrl_func.start(base);
	}

	return 0;
}

int flow_stop(void *base)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle) return -1;

	if (!handle->ctx) {
		LISA_PLY_LOGE(TAG, "%s flow: ctx is null", handle->name);
		return -1;
	}

	// 先清空现有队列数据
	// if (handle->ctx->fifo) {
	// 	queue_buf_clear(handle->ctx->fifo);
	// }

	if (handle->ctx->state == FLOW_CTL_PLAY) {
		// 先暂停
		if (handle->vt.ctrl_func.pause) {
			handle->vt.ctrl_func.pause(base);
		}
	}
	/* The stop hook below is the authoritative teardown.  Do not leave the
	 * deferred control requests armed for a later flow_start(). */
	handle->ctx->need_pause = false;
	handle->ctx->need_start = false;
	handle->ctx->need_seek = false;
	// 清空现有队列数据
	if (handle->ctx->fifo) {
		queue_buf_clear(handle->ctx->fifo);
	}
	// 需要Seek, 则调用
	// if (handle->vt.ctrl_func.seek) {
	// 	handle->vt.ctrl_func.seek(base, 0);
	// }
	// 标记为停止状态
	handle->ctx->state = FLOW_CTL_STOP;

	if (handle->vt.proc_func.proc_hook) {
		handle->vt.proc_func.proc_hook(handle->ctx->arg, FLOW_CTL_STOP);
	}
	return 0;
}

int flow_seek(void *base, uint32_t ms)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (handle) {
		// 清空数据
		handle->vt.data_func.clear_data(base);
		// 标记需要Seek
		handle->ctx->need_seek = true;
		// Seek时间
		handle->ctx->seek_ms = ms;
	}
	return 0;
}

int flow_continuee(void *base)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (handle && handle->ctx && handle->ctx->lock) {
		LISA_PLY_LOGD(TAG, "%s flow: continue", handle->name);
		lisa_semaphore_give(handle->ctx->lock);
	}
	return 0;
}

int flow_reset_flag(void *base)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (handle && handle->ctx) {
		LISA_PLY_LOGD(TAG, "%s flow: reset flag", handle->name);
		handle->ctx->need_pause = false;
		handle->ctx->need_start = false;
	}
	return 0;
}

int flow_data_full(void *base)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle || !handle->ctx) return -1;

	if (handle->ctx->fifo) {
		return queue_buf_is_full(handle->ctx->fifo);
	}

	return 0;
}

int flow_set_app_data_hook(void *base, flow_data_hook app_data_hook)
{
	flow_base_t *handle = (flow_base_t *)base;
	if (!handle || !handle->ctx) return -1;

	handle->ctx->app_data_hook = app_data_hook;
	return 0;
}
