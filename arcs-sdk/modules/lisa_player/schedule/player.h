/**
 * @brief 播放器内部定义
 * @version 0.1
 * @date 2022-05-10
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_PLAYER_H__
#define __LISTENAI_PLAYER_H__

#include <stdbool.h>
#include "lisa_player.h"
#include "flow_base.h"
#include "memorypool.h"
#include "lisa_track.h"
#include <lisa_typedef.h>

#define PLYSTR(M)			#M
#define PLY2STR(M)			PLYSTR(M)

#define LISA_PLAYER_VER_MAJOR 		1
#define LISA_PLAYER_VER_MINOR		2
#define LISA_PLAYER_VER_RESVE		1
#define LISA_PLAYER_VER_BUILD		1058
#define LISA_PLAYER_GIT_REVISION	GIT_REVISION

// 播放器消息队列大小
#define LISA_PLAYER_MSG_QUE_COUNT (10)
// 播放器消息队列名称
#define LISA_PLAYER_MSG_QUE_NAME ("player_msg")
// 播放器消息线程名称
#define LISA_PLAYER_TD_NAME ("player_td")
// 播放器消息线程栈大小
#ifndef LISA_PLAYER_TD_STACK_SIZE
#define LISA_PLAYER_TD_STACK_SIZE (5 * 1024)
#endif
// 播放器消息线程优先级
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
#define LISA_PLAYER_TD_PRIORITY (LISA_OS_PRIORITY_NORMAL)
#else
#define LISA_PLAYER_TD_PRIORITY (LISA_OS_PRIORITY_HIGH)
#endif
// 播放器探测格式读取数据大小
#define LISA_PLAYER_PROBE_BUF_SIZE (4 * 1024)
// 优先用 2KB 完成格式探测，未命中时再补读至 LISA_PLAYER_PROBE_BUF_SIZE
#define LISA_PLAYER_PROBE_MIN_BUF_SIZE (2 * 1024)

#ifndef LISA_PLAYER_PROGRESS_INTERVAL_MS
#define LISA_PLAYER_PROGRESS_INTERVAL_MS (0U)
#endif

/**
 * @brief 播放器消息
 */
typedef enum player_msg_type {
	PLAYER_MSG_NONE,
	PLAYER_MSG_PREPARE,  // 底层初始化, 即Prepare
	PLAYER_MSG_PLAY,  // 开始播放
	PLAYER_MSG_PAUSE,  // 暂停播放
	PLAYER_MSG_REUSME,  // 恢复播放
	PLAYER_MSG_STOP,  // 停止播放
	PLAYER_MSG_SEEK,  // Seek
	PLAYER_MSG_RESET,  // 重置消息
	PLAYER_MSG_FLOW_EVT,  // 各模块消息
	PLAYER_MSG_PROGRESS,  // 可合并的播放进度消息
	// ......
	PLAYER_MSG_EXIT,  // 退出消息
} player_msg_type;

/**
 * @brief 播放器重置类型
 */
typedef enum {
	PLAYER_RESET_BY_DESTORY,  // 播放器释放重置
	PLAYER_RESET_BY_USR,  // 接口主动重置
	PLAYER_RESET_BY_STOP,  // 播放器停止重置
	PLAYER_RESET_BY_REPLAY,  // 播放器重新播放
	PLAYER_RESET_BY_PLAY_ERROR,  // 播放器出错重置
	PLAYER_RESET_BY_PLAY_COMPLETE,  // 播放器播放完成重置
} player_reset_type;

/**
 * @brief APP Hook Type
 */
typedef enum {
	PLAYER_HOOK_NONE = 0,  // No Hook
	PLAYER_HOOK_DEMUX,  // Hook Demux Data
	PLAYER_HOOK_DECODE,  // Hook Decode Data
} player_data_hook_type;

/**
 * @brief 播放器消息
 */
typedef struct player_msg_s {
	player_msg_type type;
	int arg1;
	void *arg2;
	player_before_seek_callback before_seek;
	uint32_t seek_request_id;
} player_msg_t;

/**
 * @brief 播放器消息
 */
typedef struct player_flow_msg_s {
	flow_type type;
	flow_evt evt;
	int arg1;
	void *arg;
} player_flow_msg_t;

/**
 * @brief 播放器
 */
typedef struct lisa_player_s {
	char *m_name;  // 播放器名称
	bool m_run;  // 播放器线程运行标志
	bool m_init;  // 播放器模块初始化标志
	int m_id;	// 播放器id
	int m_throw_time;	//需要丢掉的数据时间，毫秒
	uint32_t m_decode_prepared_count; // 多少帧解码数据算Prepared
	uint32_t m_readstream_buf_size; // Readstream缓存大小，0表示关闭缓存
	uint32_t m_http_read_retry_count; // HTTP底层read超时重试次数
	bool m_http_prefetch_disabled; // 按实例禁用预取，默认遵循 Kconfig
	bool m_http_prefetch_start_size_override; // 是否覆盖默认起播水位
	uint32_t m_http_prefetch_start_size; // 按实例 HTTP 预取起播水位（字节）
	bool m_release_on_stop; // STOP 完成前释放播放流水线
	void *m_demux_task_mem;	// Demux线程栈内存
	void *m_decode_task_mem; // Decode线程栈内存
	void *m_play_task_mem; // Play线程栈内存
	void *m_demux_quebuf_mem; // Demux QueueBuffer内存
	uint32_t m_demux_quebuf_size; // Demux QueueBuffer大小
	void *m_decode_quebuf_mem; // Decode QueueBuffer内存
	void *m_decode_getbuf_mem; // Decode取数缓存，可选，随Player生命周期复用
	uint32_t m_decode_getbuf_size; // Decode取数缓存大小
	ls_track_t *m_track;  // Track实例
	struct lisa_thread_t *m_td;  // 消息线程
	struct lisa_queue_t *m_que;  // 消息队列
	struct lisa_semaphore_t *m_sem;  // 播放器退出标志
	struct lisa_semaphore_t *m_reset_sem;  // 播放器重置信号量
	struct lisa_semaphore_t *m_stop_sem;  // 播放器停止信号量
	struct lisa_semaphore_t *m_resume_sem;  // 播放器恢复播放信号量

	struct URLContext *m_url_ctx;  // 数据编解码上下文
	int m_prob_fmt;  // 侦测数据格式
	player_callback m_cb;  // 播放器事件回调

	PlayerState m_player_state;  // 播放器播放状态
	struct lisa_demux_t *m_demux;  // Demux句柄
	struct lisa_decode_t *m_decode;  // Decode句柄
	struct lisa_play_t *m_play;  // Play句柄

	bool m_seeking;  // 标记是否在Seek中
	uint32_t m_active_seek_request_id;
	struct lisa_mutex_t *m_lock;  // 操作锁

	bool m_stream_opened;  // 流数据是否打开
	bool m_stream_prot_created;  // 流数据协议是否创建好
	struct lisa_semaphore_t *m_stream_prot_sem;  // 流数据协议信号量, 告知流协议创建好

	flow_data_hook m_app_data_hook; // APP Hook Func
	player_data_hook_type m_app_hook_type; // Hook Type
	uint32_t m_progress_interval_ms; // 播放进度回调间隔
	struct lisa_mutex_t *m_progress_msg_lock; // 保护待分发进度消息状态
	uint32_t m_progress_position_ms; // 待分发的最新播放位置
	bool m_progress_msg_pending; // 播放器消息队列中是否已有进度消息
	bool m_progress_allow_paused; // 待分发进度是否允许在暂停状态回调
} lisa_player_t;

/**
 * @brief  Hook Decode Data
 * @param  h 		handle
 * @param  hook		Func
 * @param  type		hook type, 1: demux module, 2: decode module
 */
PlayerErr lisa_player_hook_data(PLAYER_HANDLE h, flow_data_hook hook, int type);

// 打印重置消息
#define PRINT_RESET_T(by)                                               \
	(((by) == PLAYER_RESET_BY_DESTORY)                ? "destory"       \
			: ((by) == PLAYER_RESET_BY_USR)           ? "user"          \
			: ((by) == PLAYER_RESET_BY_STOP)          ? "stop"          \
			: ((by) == PLAYER_RESET_BY_REPLAY)        ? "replay"        \
			: ((by) == PLAYER_RESET_BY_PLAY_ERROR)    ? "play error"    \
			: ((by) == PLAYER_RESET_BY_PLAY_COMPLETE) ? "play complete" \
													  : "other")

// Push Message With Type And Two Param
#define PLAYER_PUSH_MSG_WITH_T_A2(h, t, a1, a2)                                                    \
	({                                                                                             \
		player_msg_t msg = {                                                                       \
				.type = (t),                                                                       \
				.arg1 = (a1),                                                                      \
				.arg2 = (a2),                                                                      \
		};                                                                                         \
		lisa_queue_push(                                                                           \
				(lisa_queue_t *)((h)->m_que), &(msg), sizeof(player_msg_t), LISA_OS_WAIT_FOREVER); \
	})
// Push Message With Type And One Param
#define PLAYER_PUSH_MSG_WITH_T_A1(h, t, a1) PLAYER_PUSH_MSG_WITH_T_A2(h, t, a1, NULL)
// Push Message With Type
#define PLAYER_PUSH_MSG_WITH_T(h, t) PLAYER_PUSH_MSG_WITH_T_A2(h, t, 0, NULL)

// 校验句柄
#define PLAYER_CODE_HANDLE_CHECK(hld, op)                \
	if (!(hld)) {                                        \
		LISA_PLY_LOGE(TAG, "%s fail, handle is null", (op)); \
		return PLAYER_INVALID_HANDLE;                    \
	}

// 校验参数
#define PLAYER_CODE_ARG_CHECK(p, p_name, ret)   \
	if (!(p)) {                                 \
		LISA_PLY_LOGE(TAG, "%s is null", (p_name)); \
		return (ret);                           \
	}

// 校验参数并释放锁
#define PLAYER_CODE_ARG_CHECK_UNLOCK(p, p_name, ret, lock) \
	if (!(p)) {                                            \
		LISA_PLY_LOGE(TAG, "%s is null", (p_name));            \
		lisa_mutex_unlock(((lisa_mutex_t *)(lock)));       \
		return (ret);                                      \
	}

// 通知播放器事件
#define PLAYER_NOTIFY_EVT(h, evt, arg1, arg2)                                      \
	do {                                                                              \
		if (h) {                                                                       \
			player_callback cb = __atomic_load_n(&((h)->m_cb), __ATOMIC_ACQUIRE);       \
			if (cb) cb((evt), (arg1), (arg2), ((h)->m_id));                             \
		}                                                                               \
	} while (0)

#endif
