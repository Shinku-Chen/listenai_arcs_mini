/**
 * @brief MICRO 播放器内部定义
 * @version 0.1
 * @date 2023-04-18
 *
 * Copyright (C) 2023 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_MICRO_PLAYER_H__
#define __LISTENAI_MICRO_PLAYER_H__

#include <stdbool.h>
#include <stdint.h>
#include "lisa_player.h"
#include "lisa_track.h"
#include "lisa_thread.h"
#include <lisa_typedef.h>
#include "queue_buffer.h"

// Micro 播放器消息线程名称
#define MICRO_PLAYER_TD_NAME ("micro_td")
// Micro 播放器消息线程栈大小
#define MICRO_PLAYER_TD_STACK_SIZE (5 * 1024)
// Micro 播放器消息线程优先级
#ifndef MICRO_PLAYER_TD_PRIORITY
#define MICRO_PLAYER_TD_PRIORITY (LISA_OS_PRIORITY_NORMAL)
#endif

// Micro 播放器消息队列大小
#define MICRO_PLAYER_MSG_QUE_COUNT (10)
// Micro 播放器消息队列名称
#define MICRO_PLAYER_MSG_QUE_NAME ("micro_msg")

// Micro URL 最大长度
#define MICRO_PLAYER_URL_MAX_LEN (256)

typedef enum micro_player_state {
	MICRO_PLAYER_ST_NONE,
	MICRO_PLAYER_ST_PLAYING,
	MICRO_PLAYER_ST_STOPED,

	MICRO_PLAYER_ST_ERROR,
} micro_player_state;

typedef enum micro_player_msg_type {
	MICRO_PLAYER_MSG_NONE,
	MICRO_PLAYER_MSG_PLAY,
} micro_player_msg_type;

typedef struct micro_player_msg_s {
	micro_player_msg_type type;
} micro_player_msg_t;

/**
 * @brief Micro 播放器
 */
typedef struct micro_player_s {
	uint32_t m_track_buf_size;
	micro_player_state m_state;
	bool m_want_stop;
	ls_track_t *m_track;
	uint32_t m_trackid;
	bool m_run;
	lisa_thread_t *m_td;
	lisa_queue_t *m_msg_que;
	char m_url[MICRO_PLAYER_URL_MAX_LEN];
} micro_player_t;

#endif