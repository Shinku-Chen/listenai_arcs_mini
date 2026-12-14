/**
 * @brief Demux模块
 * @version 0.1
 * @date 2022-05-11
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_PLAYER_DEMUX_H__
#define __LISTENAI_PLAYER_DEMUX_H__

#include <stdint.h>
#include <stdbool.h>
#include "flow_base.h"

#ifndef DEMUX_DATA_QUE_COUNT
#define DEMUX_DATA_QUE_COUNT (20)
#endif

#ifndef DEMUX_DATA_QUE_SIZE
#define DEMUX_DATA_QUE_SIZE (16 * 1024)
#endif

#ifndef DEMUX_DATA_TD_PRIORITY
#define DEMUX_DATA_TD_PRIORITY (LISA_OS_PRIORITY_HIGH)
#endif

#ifndef DEMUX_DATA_TD_STACK_SIZE
#define DEMUX_DATA_TD_STACK_SIZE (4 * 1024)
#endif

#ifndef DEMUX_DATA_YIELD_MAX
#define DEMUX_DATA_YIELD_MAX (1)
#endif

typedef struct lisa_demux_t {
	flow_base_t base;
	struct URLContext *m_url_ctx;
	// demux句柄
	const struct DemuxContext *m_demux_ctx;
	// 记录已经Seek的位置
	uint32_t m_seek;
	uint32_t m_seek_request_id;
	// 模块事件回调
	flow_evt_callback m_cb;
	// 用户参数
	void *m_arg;
	/** 解析格式完成信号量 */
	struct lisa_semaphore_t *m_parse_fmt_sem;
	/** Demux长度*/
	uint32_t m_demux_len;
	/** Demux Complete Flag */
	bool m_complete;
	// will stop demux
	bool m_will_stop;
	// Will exit demux
	bool m_will_exit;
	// Seek 期间拒绝旧位置的在途数据回调
	volatile bool m_drop_data;
} lisa_demux_t;

/**
 * @brief Lisa Demux实例创建
 * @param url_ctx Context
 * @param format 探测格式
 * @param cb 事件回调函数
 * @param quebuf_mem Demux数据队列缓存
 * @param quebuf_size Demux数据队列缓存大小
 * @param task_mem Demux任务栈缓存
 * @param arg 用户参数
 * @return Lias Demux句柄
 */
lisa_demux_t *lisa_demux_create(
			struct URLContext *url_ctx, int format, flow_evt_callback cb, void *quebuf_mem,
			uint32_t quebuf_size, void *task_mem, void *arg);

/**
 * @brief Lisa Demux销毁
 * @param h Lisa Demux句柄
 */
void lisa_demux_destory(lisa_demux_t *h);

void lisa_demux_set_seek_request_id(lisa_demux_t *h, uint32_t request_id);

/**
 * @brief 等待Pase Format结束, 否则阻塞
 * @param h	Lisa Demux句柄
 * @return 0 解析Format成功
 * @return -1 解析Format失败
 */
int lisa_demux_wait_parse_fmt(lisa_demux_t *h);

/**
 * @brief 获取播放总长度
 * @param h Lisa Demux句柄
 * @return 音频总长度(ms)
 */
uint32_t lisa_demux_get_duration(lisa_demux_t *h);

/**
 * @brief 获取Seek位置
 * @param h Lisa Demux句柄
 * @return Seek值
 */
uint32_t lisa_demux_get_seek(lisa_demux_t *h);

/**
 * @brief 标记Demux Stop
 * @return 0 标记成功
 * @return -1 标记失败
 */
int lisa_demux_mark_stop(lisa_demux_t *h, bool will_stop);

/**
 * @brief 中断数据解析
 * @param  h Lisa Demux句柄
 * @param  will_exit 是否停止Demux数据回调
 * @return 0 中断成功
 * @return -1 中断失败
 */
int lisa_demux_data_interrupt(lisa_demux_t *h, bool will_exit);

/** Seek 清队列前开启，demux 线程执行目标 seek 时自动关闭。 */
int lisa_demux_drop_data_for_seek(lisa_demux_t *h);

/**
 * @brief 退出数据链路
 * @param h Lisa Demux句柄
 */
int lisa_demux_exit_data_link(lisa_demux_t *h);

/**
 * @brief 数据流转
 * @param h Lisa Demux句柄
 */
int lisa_demux_continue(lisa_demux_t *h);

#endif
