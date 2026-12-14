#include "lisa_player.h"
#include "lisa_demux.h"
#include "avformat/avformat.h"
#include <string.h>
#include <lisa_mem.h>
#include <player_log.h>
#include <lisa_semaphore.h>
#include <lisa_typedef.h>

#define TAG "demux"

flow_ret demux_proc_data(void *h);
flow_ret demux_pre_proc_data(void *h);
flow_ret demux_proc_data_seek(void *h, uint32_t ms);
flow_ret demux_proc_hook(void *h, flow_ctl_state state);

static uint32_t lisa_demux_calc_que_count(uint32_t quebuf_size)
{
	uint32_t que_count = queue_buf_calc_capacity(quebuf_size);
	if (que_count == 0) {
		return DEMUX_DATA_QUE_COUNT;
	}

	return que_count;
}

lisa_demux_t *lisa_demux_create(
			struct URLContext *url_ctx, int format, flow_evt_callback cb, void *quebuf_mem,
			uint32_t quebuf_size, void *task_mem, void *arg)
{
	LISA_PLY_LOGI(TAG, "lisa demux create [in]");

	lisa_demux_t *handle = lisa_mem_calloc(1, sizeof(lisa_demux_t));
	if (!handle) return NULL;

	handle->m_demux_ctx = getDemuxContext(format);
	if (!handle->m_demux_ctx) {
		LISA_PLY_LOGE(TAG, "cant support format %d for demux", format);
		goto LISA_DEMUX_ERR;
	}

	handle->m_parse_fmt_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(1);
	if (!handle->m_parse_fmt_sem) {
		LISA_PLY_LOGE(TAG, "create parse format semaphore fail");
		goto LISA_DEMUX_ERR;
	}
	if (quebuf_size == 0) {
		LISA_PLY_LOGE(TAG, "invalid demux quebuf size");
		goto LISA_DEMUX_ERR_SEM;
	}

	handle->m_url_ctx = url_ctx;
	handle->m_cb = cb;
	handle->m_seek = 0;
	handle->m_arg = arg;
	handle->m_demux_len = 0;
	handle->m_complete = false;
	handle->m_will_exit = false;
	handle->m_drop_data = false;

	uint32_t que_count = lisa_demux_calc_que_count(quebuf_size);
	LISA_PLY_LOGI(TAG, "Demux Param [ %u %u max %u %d %d %u ]",
							(unsigned int)que_count,
							(unsigned int)quebuf_size,
							(unsigned int)queue_buf_calc_capacity(quebuf_size),
							DEMUX_DATA_TD_PRIORITY,
							DEMUX_DATA_TD_STACK_SIZE,
							(unsigned int)DEMUX_DATA_YIELD_MAX);

	flow_func_t func = {0};
	func.proc_func.pre_proc_data = demux_pre_proc_data;
	func.proc_func.proc_data = demux_proc_data;
	func.proc_func.proc_data_seek = demux_proc_data_seek;
	func.proc_func.proc_hook = demux_proc_hook;
	flow_attr_t attr = {
			.name = "demux",
			.yield_max = DEMUX_DATA_YIELD_MAX,
			.que_addr = quebuf_mem,
			.que_buf_size = quebuf_size,
			.que_cap = que_count,
			.td_priority = DEMUX_DATA_TD_PRIORITY,
			.td_stack = task_mem,
			.td_stack_size = DEMUX_DATA_TD_STACK_SIZE,
			.arg = (void *)handle,
	};
	int ret = flow_base_init(&handle->base, &func, &attr);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "flow base init fail");
		goto LISA_DEMUX_ERR_FLOW;
	}

	LISA_PLY_LOGI(TAG, "lisa demux create [out]");
	return handle;

LISA_DEMUX_ERR_FLOW:
LISA_DEMUX_ERR_SEM:
	lisa_semaphore_delete((lisa_semaphore_t *)(handle->m_parse_fmt_sem));
LISA_DEMUX_ERR:
	lisa_mem_free(handle);
	LISA_PLY_LOGI(TAG, "lisa demux create [err]");
	return NULL;
}

void lisa_demux_set_seek_request_id(lisa_demux_t *h, uint32_t request_id)
{
	if (h) {
		h->m_seek_request_id = request_id;
	}
}

void lisa_demux_destory(lisa_demux_t *h)
{
	LISA_PLY_LOGI(TAG, "lisa demux destory [in]");
	if (!h) return;

	if (h->m_parse_fmt_sem) {
		lisa_semaphore_give((lisa_semaphore_t *)(h->m_parse_fmt_sem));
		lisa_semaphore_delete((lisa_semaphore_t *)(h->m_parse_fmt_sem));
		h->m_parse_fmt_sem = NULL;
	}
	// 先打断数据
	lisa_demux_data_interrupt(h, true);
	// 逆初始化Demux基类模块
	flow_base_uninit(&(h->base));
	if (h->m_demux_ctx && h->m_url_ctx) {
		h->m_demux_ctx->demux_end(h->m_url_ctx);
	}
	lisa_mem_free(h);
	LISA_PLY_LOGI(TAG, "lisa demux destory [out]");
}

int lisa_demux_wait_parse_fmt(lisa_demux_t *h)
{
	LISA_PLY_LOGI(TAG, "wait parse format start...");
	if (h->m_parse_fmt_sem) {
		lisa_semaphore_take((lisa_semaphore_t *)(h->m_parse_fmt_sem), LISA_OS_WAIT_FOREVER);
		LISA_PLY_LOGI(TAG, "wait parse format end...");
		lisa_semaphore_give((lisa_semaphore_t *)h->m_parse_fmt_sem);
		if (h && h->m_url_ctx) {
			if (!(h->m_url_ctx->format)) {
				return -1;
			}
		}
	} else {
		LISA_PLY_LOGE(TAG, "wait parse format err...");
		return -1;
	}
	return 0;
}

uint32_t lisa_demux_get_duration(lisa_demux_t *h)
{
	if (!h) return 0;
	return h->m_demux_ctx->demux_get_duration(h->m_url_ctx);
}

uint32_t lisa_demux_get_seek(lisa_demux_t *h)
{
	/* A queued flow event may arrive after reset has cleared the demux. */
	if (!h) {
		return 0;
	}
	return h->m_seek;
}

int lisa_demux_mark_stop(lisa_demux_t *h, bool will_stop)
{
	if (h) {
		h->m_will_stop = will_stop;
		return 0;
	}
	return -1;
}

int lisa_demux_data_interrupt(lisa_demux_t *h, bool will_exit)
{
	if (h && h->m_demux_ctx) {
		h->m_will_exit = will_exit;
		int ret = h->m_demux_ctx->demux_data_interrupt(h->m_url_ctx);
		if (ret == 0) {
			return 0;
		} else {
			LISA_PLY_LOGE(TAG, "interrupt data fail %d", ret);
		}
	}
	return -1;
}

int lisa_demux_drop_data_for_seek(lisa_demux_t *h)
{
	if (h == NULL) {
		return -1;
	}
	__atomic_store_n(&h->m_drop_data, true, __ATOMIC_RELEASE);
	return 0;
}

int lisa_demux_exit_data_link(lisa_demux_t *h)
{
	if (h) {
		// mark will exit
		h->m_will_exit = true;

		// clear demux queue data
		h->base.vt.data_func.clear_data(&(h->base));

		LISA_PLY_LOGD(TAG, "put exit demux data start");
		if (h->base.vt.data_func.input_data(&(h->base), NULL, FLOW_EXIT_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push exit data to que fail");
			return -1;
		}
		LISA_PLY_LOGD(TAG, "put exit demux data end");
		return 0;
	}
	return -1;
}

int lisa_demux_continue(lisa_demux_t *h)
{
	if (h) {
		LISA_PLY_LOGD(TAG, "demux continue start");
		if (h->base.vt.data_func.input_data(&(h->base), NULL, FLOW_CONTINUE_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push continue data to que fail");
			return -1;
		}
		LISA_PLY_LOGD(TAG, "demux continue end");
		return 0;
	}
	return -1;
}

/**
 * @brief 数据解析回调
 * @param data 数据
 * @param size 数据大小
 * @param arg  回调参数
 */
int32_t _demux_data_callback(const uint8_t *data, uint16_t size, void *arg)
{
	// LISA_PLY_LOGV(TAG, "demux data cb, data size %d", size);
	// 将解析的数据放入Queue中
	lisa_demux_t *handle = (lisa_demux_t *)arg;
	if (handle) {
		if (handle->m_will_exit ||
			__atomic_load_n(&handle->m_drop_data, __ATOMIC_ACQUIRE)) {
			return 0;
		}
		if (handle->base.vt.data_func.input_data(&(handle->base), data, size) != 0) {
			// 此处错误不做处理
			// LISA_PLY_LOGE(TAG, "push demux data to que fail");
		} else {
			// LISA_PLY_LOGV(TAG, "push demux data to que success");
			handle->m_demux_len += size;
		}
		return 0;
	}
	return -1;
}

flow_ret demux_pre_proc_data(void *h)
{
	LISA_PLY_LOGI(TAG, "demux pre proc data");

	lisa_demux_t *handle = (lisa_demux_t *)h;
	// Demux开始
	if (handle->m_cb) {
		handle->m_cb(FLOW_DEMUX, FLOW_EVT_AUDIO_START, 0, handle->m_arg);
	}
	// 调用demux开始解析
	int ret = handle->m_demux_ctx->parse_format(handle->m_url_ctx, _demux_data_callback, h);
	lisa_semaphore_give((lisa_semaphore_t *)handle->m_parse_fmt_sem);
	if (ret != 0) {
		// 添加Null长度为-3001的数据到队列, 告诉后续模块到此处结束
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_DEMUX_ERROR_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push demux exit data to que fail");
		}
		// 解析错误, 返回ERR
		LISA_PLY_LOGE(TAG, "parse format fail %d", ret);
		handle->m_cb(FLOW_DEMUX, FLOW_EVT_AUDIO_ERR, PLAYER_INVALID_FMT, handle->m_arg);
		return FLOW_RET_ERR;
	}

	return FLOW_RET_OK;
}

flow_ret demux_proc_hook(void *h, flow_ctl_state state)
{
	// LISA_PLY_LOGI(TAG, "demux hook, flow state %d", state);
	return FLOW_RET_OK;
}

flow_ret demux_proc_data(void *h)
{
	// LISA_PLY_LOGV(TAG, "demux proc data [S]");
	lisa_demux_t *handle = (lisa_demux_t *)h;

	if (handle->m_complete) {
		// 已经完成再调用接口
		return FLOW_RET_PAUSE;
	}

	int err = handle->m_demux_ctx->demux_data(handle->m_url_ctx, _demux_data_callback, h);
	if (err == 0) {
		// 调用解析成功
		// LISA_PLY_LOGV(TAG, "demux proc data, %d", handle->m_demux_len);
		return FLOW_RET_OK;
	} else if (err == 1) {
		LISA_PLY_LOGI(TAG, "demux complete, all len %d", handle->m_demux_len);
		handle->m_complete = true;
		// if (handle->m_cb) {
		// 	// 回调外部: Demux模块已经没有数据
		// 	handle->m_cb(FLOW_DEMUX, FLOW_EVT_AUDIO_END, 0, handle->m_arg);
		// }
		// 添加Null长度为0的数据到队列, 告诉后续模块到此处结束
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_PAUSE_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push demux complete data to que fail");
		}
		// 没有数据了, 暂停线程运行
		return FLOW_RET_PAUSE;
	} else if (err < 0) {  // 解析错误
		if (__atomic_load_n(&handle->m_drop_data, __ATOMIC_ACQUIRE)) {
			LISA_PLY_LOGD(TAG, "ignore stale demux err %d during seek", err);
			return FLOW_RET_OK;
		}
		LISA_PLY_LOGE(TAG, "demux proc data fail %d", err);

		// 添加Null长度为-3001的数据到队列, 告诉后续模块到此处结束
		if (handle->base.vt.data_func.input_data(&(handle->base), NULL, FLOW_DEMUX_ERROR_DATA_LEN) != 0) {
			LISA_PLY_LOGE(TAG, "push demux exit data to que fail");
		}

		if (handle->m_will_stop) {
			// 外部需要停止, 不回调error状态
			// 发生场景:
			// 	1. 当demux在read数据但是无法接收到时(即读数据但读取不到数据, 处于等待读超时状态)
			//  2. 此时外部需要停止播放
			//  3. 待第1步的超时发生后, 仍然读取不到数据返回失败的情况
			//  4. 第3步返回失败, 此步就认为是正常退出, 不再上报Error状态
			LISA_PLY_LOGD(TAG, "ignore demux proc err %d status", err);
		} else {
			if (handle->m_cb) {
				// 回调外部: Demux模块解析失败
				handle->m_cb(FLOW_DEMUX, FLOW_EVT_AUDIO_ERR, err, handle->m_arg);
			}
		}
		return FLOW_RET_ERR;
	} else {
		LISA_PLY_LOGE(TAG, "demux proc data other err %d", err);
		return FLOW_RET_OK;
	}
}

flow_ret demux_proc_data_seek(void *h, uint32_t ms)
{
	LISA_PLY_LOGI(TAG, "demux flow: seek to %d [in]", ms);
	lisa_demux_t *handle = (lisa_demux_t *)h;

	/* stop/exit 已经在路上就不要再起一次 seek。打断标记由各 demux 在自己入口
	 * 清零(HLS 的 demux_hls_data / demux_hls_seek 都是如此)，所以这一轮里新建的
	 * 连接没人能取消: _player_stop() 先 interrupt、之后才让 flow 进 STOP，
	 * 空窗期进来的 seek 会带着一次阻塞下载，让 flow_stop 干等到超时。
	 *
	 * 只能看 m_will_exit, 不能看 m_will_stop: 后者在 lisa_player_stop() 里于
	 * 状态校验之前置位且全局没有复位路径, 一次失败的 stop(例如 PREPARED 态下
	 * 调用, 返回 PLAYER_INVALID_STATE)就会让它永久为真, 之后每次 seek 都被
	 * 静默跳过——不回 SEEK_COMPLETE, seeking 标记也就永不清除, 进度条冻住。
	 * m_will_exit 则由本次 seek 自己的 lisa_demux_data_interrupt(h, false)
	 * 刷新过, 语义正好是"本次 seek 下发之后才到来的 stop/exit"。 */
	if (handle->m_will_exit) {
		LISA_PLY_LOGI(TAG, "demux flow: skip seek, stop/exit pending");
		return FLOW_RET_PAUSE;
	}

	// 清除完成标记: 数据可能已经读到文件尾, Seek后需要从新位置继续读取
	handle->m_complete = false;
	/* 从这里开始的 callback 均属于目标位置，重新允许入队。 */
	__atomic_store_n(&handle->m_drop_data, false, __ATOMIC_RELEASE);

	// Seek到指定位置
	int seek_ret =
			handle->m_demux_ctx->demux_seek(handle->m_url_ctx, ms, _demux_data_callback, handle);
	bool segment_landing = seek_ret > 0 && handle->m_demux_ctx->name != NULL &&
			strcmp(handle->m_demux_ctx->name, "hls") == 0;
	if (seek_ret != 0 && !segment_landing) {
		LISA_PLY_LOGI(TAG, "demux flow: seek fail [out]");
		if (handle->m_cb) {
			// 回调外部: Demux模块Seek失败
			handle->m_cb(FLOW_DEMUX, FLOW_EVT_AUDIO_ERR, PLAYER_DEMUX_ERR_SEEK, handle->m_arg);
		}
		return FLOW_RET_PAUSE;
	} else {
		/* HLS resumes at the containing segment's start. Publish that actual
		 * position before SEEK_COMPLETE; consumers must not add decoded time
		 * to the requested point inside the segment. Other formats keep ms. */
		handle->m_seek = segment_landing ? (uint32_t)seek_ret - 1U : ms;
		if (handle->m_cb) {
			// 回调外部: Demux Seek完成
			handle->m_cb(FLOW_DEMUX, FLOW_EVT_AUDIO_SEEK_COMPLETE,
				(int)handle->m_seek_request_id, handle->m_arg);
		}
	}

	LISA_PLY_LOGI(TAG, "demux flow: seek to %d [out]", ms);
	return FLOW_RET_OK;
}
