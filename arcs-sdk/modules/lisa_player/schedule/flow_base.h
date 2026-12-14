/**
 * @brief 数据流接口
 * @version 0.1
 * @date 2022-05-11
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_PLAYER_FLOW_BASE_H__
#define __LISTENAI_PLAYER_FLOW_BASE_H__

#include <stdint.h>
#include <lisa_thread.h>
#include <lisa_semaphore.h>
#include <lisa_typedef.h>
#include "queue_buffer.h"

/** 暂停消息数据长度 */
#define FLOW_PAUSE_DATA_LEN (0x00)
/** 数据流流转 */
#define FLOW_CONTINUE_DATA_LEN (-1000)
/** 退出消息数据长度 */
#define FLOW_EXIT_DATA_LEN (-1001)
/** decode error消息数据长度 */
#define FLOW_DECODE_ERROR_DATA_LEN (-3000)
/** demux error消息数据长度 */
#define FLOW_DEMUX_ERROR_DATA_LEN (-3001)
/** 释放时间片计数最大值 */
#define FLOW_YIELD_MAX_COUNT (0xFFFFFFFF)

typedef enum flow_type {
	FLOW_DEMUX,
	FLOW_DECODE,
	FLOW_PLAY,
} flow_type;

typedef enum flow_evt {
	FLOW_EVT_AUDIO_START,
	FLOW_EVT_AUDIO_END,
	FLOW_EVT_AUDIO_ERR,
	FLOW_EVT_AUDIO_SEEK_COMPLETE,
	FLOW_EVT_PLAY_ERROR,
	FLOW_EVT_AUDIO_PROGRESS,
	FLOW_EVT_AUDIO_PROGRESS_SEEK,
	FLOW_EVT_AUDIO_PROGRESS_COMPLETE,
} flow_evt;

typedef int (*flow_evt_callback)(flow_type t, flow_evt evt, int arg1, void *arg);

typedef enum flow_ctl_state {
	FLOW_CTL_PLAY,
	FLOW_CTL_PAUSE,
	FLOW_CTL_STOP,
	FLOW_CTL_EXIT,
} flow_ctl_state;

typedef struct flow_data_t {
	uint8_t *data;
	int len;
} flow_data_t;

typedef void (*flow_data_hook)(const char *const data, uint32_t size);

typedef struct flow_ctx_t {
	/** 线程运行标记 */
	bool running;
	/** 数据流 */
	queue_buffer_t *fifo;
	/** 处理线程 */
	lisa_thread_t *td;
	/** 线程体结束标记 */
	bool td_fini;
	/** 运行锁 */
	lisa_semaphore_t *lock;
	/** 状态标记 */
	flow_ctl_state state;
	/** 需要在线程中Seek */
	bool need_seek;
	/** 需要在线程中pause */
	bool need_pause;
	/** 外部需要 Start */
	bool need_start;
	/** Seek时间 */
	uint32_t seek_ms;
	/** 释放时间片计数 */
	uint32_t yield_count;
	/** 数据Hook */
	flow_data_hook app_data_hook;
	/** 用户参数 */
	void *arg;
} flow_ctx_t;

typedef struct flow_attr_t {
	char *name;
	uint32_t yield_max;
	uint8_t *que_addr;
	uint32_t que_buf_size;
	uint32_t que_cap;
	void *td_stack;
	int td_stack_size;
	int td_priority;
	void *arg;
} flow_attr_t;

typedef enum flow_ret {
	FLOW_RET_ERR = -1,
	FLOW_RET_OK = 0,  // 处理成功
	FLOW_RET_PAUSE,  // 处理暂停
	FLOW_RET_EXIT,  // 退出
} flow_ret;

typedef struct flow_data_func_s {
	/**
	 * @brief 数据输入
	 * @param base flow句柄
	 * @param data 输入数据
	 * @param len 输入数据长度
	 * @return 0 输入成功
	 */
	int (*input_data)(void *base, const uint8_t *data, int len);
	/**
	 * @brief 数据输出
	 * @param base flow句柄
	 * @param len 输出数据长度
	 * @param param	输出数据参数
	 * @return 0 输出成功
	 */
	int (*pick_data)(void *base, int16_t *len, que_buf_get_param_t *param);

	/**
	 * @brief 清空数据, 由子类调用, 父类实现逻辑
	 * @param base flow句柄
	 */
	int (*clear_data)(void *base);

	/**
	 * @brief 数据长度, 由子类调用, 父类实现逻辑
	 * @param base flow句柄
	 */
	int (*data_length)(void *base);

	/**
	 * @brief 重置一些Flag
	 * @param base flow句柄
	 */
	int (*reset_flag)(void *base);

	/**
	 * @brief 检查数据 Buffer 是否满了
	 * @return 0 未满或者无数据 Buffer
	 * @return 1 数据 Buffer 满了
	 */
	int (*data_full)(void *base);

	/**
	 * @brief 设置外部Hook数据函数
	 */
	int (*set_app_data_hook)(void *base, flow_data_hook app_data_hook);
} flow_data_func_t;

typedef struct flow_proc_func_s {
	/**
	 * @brief 进入线程循环处理前的预处理
	 * @param sub 用户自定义参数
	 * @return 0 预处理成功
	 */
	flow_ret (*pre_proc_data)(void *sub);
	/**
	 * @brief 线程循环处理函数
	 * @param sub 用户自定义参数
	 * @return 0 处理成功
	 */
	flow_ret (*proc_data)(void *sub);
	/**
	 * @brief 线程循环中Seek处理
	 * @param sub 用户自定义参数
	 * @return 0 处理成功
	 */
	flow_ret (*proc_data_seek)(void *sub, uint32_t seek_ms);
	/**
	 * @brief Flow状态Hook函数
	 * @param sub 用户自定义参数
	 * @param state Flow状态
	 * @return 0 处理成功
	 */
	flow_ret (*proc_hook)(void *sub, flow_ctl_state state);
	/**
	 * @brief 线程循环处理Hook函数
	 * @param sub 用户自定义参数
	 * @return 0 处理成功
	 */
	flow_ret (*proc_data_hook)(void *sub);
} flow_proc_func_t;

typedef struct flow_ctrl_func_s {
	int (*start)(void *base);
	int (*pause)(void *base);
	int (*resume)(void *base);
	int (*stop)(void *base);
	int (*seek)(void *base, uint32_t ms);
	int (*continuee)(void *base);
} flow_ctrl_func_t;

typedef struct flow_func_t {
	flow_data_func_t data_func;
	flow_proc_func_t proc_func;
	flow_ctrl_func_t ctrl_func;
} flow_func_t;

typedef struct flow_base_t {
	/** 名称 */
	char *name;
	/** 释放时间片最大计数 */
	uint32_t yield_max;
	/** 模块类型 */
	flow_type type;
	/** 统一接口 */
	flow_func_t vt;
	/** 上下文 */
	struct flow_ctx_t *ctx;
} flow_base_t;

/**
 * @brief 初始化赋值
 * @param h 待初始化句柄
 * @param vt 赋值结构体
 * @param attr 相关参数
 * @return 0 初始化成功
 */
int flow_base_init(flow_base_t *h, flow_func_t *vt, flow_attr_t *attr);

/**
 * @brief 逆初始化
 * @param h 句柄
 */
void flow_base_uninit(flow_base_t *h);

#endif
