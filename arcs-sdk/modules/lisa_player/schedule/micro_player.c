// Sys include
#include <stdio.h>
#include <fcntl.h>
#include <string.h>
// lisa porting
#include <player_log.h>
#include <lisa_mem.h>
#include <lisa_queue.h>
#include <lisa_thread.h>
#include <lisa_mutex.h>
#include <lisa_semaphore.h>

#include "lisa_auth.h"
#include "lisa_track.h"
#include "stream/url.h"
#include "micro_player.h"

#define TAG "micro-player"

extern const char __lisa_player_ver__[];

extern const URLProtocol ff_file_protocol;
extern const URLProtocol ff_mem_protocol;

#define MICRO_PLAYER_READ_BUF_SIZE (1024)
#define MICRO_PLAYER_TRACK_MIN_SIZE (320)

static void _micro_player_td_func(void *arg)
{
	micro_player_t *handle = (micro_player_t *)arg;

	micro_player_msg_t msg;
	unsigned char buf[MICRO_PLAYER_READ_BUF_SIZE];
	int rlen = 0;

	while (handle->m_run) {
		lisa_queue_pop(handle->m_msg_que, &msg, sizeof(micro_player_msg_t), LISA_OS_WAIT_FOREVER);
		if (msg.type == MICRO_PLAYER_MSG_NONE) {
			continue;
		}

		if (msg.type == MICRO_PLAYER_MSG_PLAY) {
			LISA_PLY_LOGD(TAG, "will play %s", handle->m_url);
			URLContext *url_ctx = buildURLContext(handle->m_url, NULL, 0);
			if (url_ctx == NULL) {
				continue;
			}

			if (url_ctx->prot != &ff_mem_protocol && url_ctx->prot != &ff_file_protocol) {
				LISA_PLY_LOGE(TAG, "not support other protocol for %s", handle->m_url);
				destoryURLContext(url_ctx);
				handle->m_state = MICRO_PLAYER_ST_ERROR;
				continue;
			}

			// Start Play
			if (url_ctx->prot->url_open(url_ctx, handle->m_url, O_RDONLY) != 0) {
				LISA_PLY_LOGE(TAG, "open %s fail", handle->m_url);
				destoryURLContext(url_ctx);
				handle->m_state = MICRO_PLAYER_ST_ERROR;
				continue;
			}

			// get track owner
			lisa_track_take_owner(handle->m_track, handle->m_trackid);
			// set play max size
			lisa_track_set_track_play_buf_size(handle->m_track, handle->m_track_buf_size);
			// set playing state
			handle->m_state = MICRO_PLAYER_ST_PLAYING;
			// loop read data
			while ((rlen = url_ctx->prot->url_read(url_ctx, buf, MICRO_PLAYER_READ_BUF_SIZE)) != 0) {
				if (!handle->m_want_stop) {
					lisa_track_write(handle->m_track, handle->m_trackid, buf, rlen);
				} else {
					LISA_PLY_LOGD(TAG, "actual stop micro player");
					break;
				}
			}
			// reset stop flag
			handle->m_want_stop = false;
			// reset state
			handle->m_state = MICRO_PLAYER_ST_STOPED;
			// close url
			url_ctx->prot->url_close(url_ctx);
			// release url context
			destoryURLContext(url_ctx);
			// give track owner
			lisa_track_give_owner(handle->m_track, handle->m_trackid);
		}
	}

	lisa_thread_delete(NULL);
}

PLAYER_HANDLE lisa_player_micro_create(uint32_t track_buf_size)
{
	LISA_PLY_LOGI(TAG, "micro player create [in]");
	micro_player_t *handle = (micro_player_t *)lisa_mem_calloc(1, sizeof(micro_player_t));
	if (!handle) return NULL;

	handle->m_state = MICRO_PLAYER_ST_NONE;
	handle->m_want_stop = false;
	if (track_buf_size < MICRO_PLAYER_TRACK_MIN_SIZE) {
		handle->m_track_buf_size = MICRO_PLAYER_TRACK_MIN_SIZE;
	} else {
		handle->m_track_buf_size = track_buf_size;
	}

	handle->m_track = lisa_track_create(NULL);
	if (handle->m_track == NULL) {
		LISA_PLY_LOGE(TAG, "create track fail");
		goto micro_track_fail;
	}
	handle->m_trackid = lisa_track_gen_id(handle->m_track);

	lisa_player_auth_init();

	handle->m_msg_que = lisa_queue_create(MICRO_PLAYER_MSG_QUE_COUNT,
			(uint8_t *)(MICRO_PLAYER_MSG_QUE_NAME), sizeof(micro_player_msg_t));
	if (!handle->m_msg_que) {
		LISA_PLY_LOGE(TAG, "create micor player msg queue fail");
		goto micro_msg_queue_fail;
	}

	handle->m_run = true;
	lisa_thread_attr_t attr;
	attr.name = (uint8_t *)MICRO_PLAYER_TD_NAME;
	attr.priority = MICRO_PLAYER_TD_PRIORITY;
	attr.stack_size = MICRO_PLAYER_TD_STACK_SIZE;
	handle->m_td = lisa_thread_create(&attr, _micro_player_td_func, handle);
	if (!handle->m_td) {
		LISA_PLY_LOGE(TAG, "create micro player thread fail");
		goto micro_thread_fail;
	}

	LISA_PLY_LOGI(TAG, "micro player create [out]");
	return handle;

micro_thread_fail:
	lisa_queue_delete(handle->m_msg_que);
micro_msg_queue_fail:
	lisa_track_destory(handle->m_track);
micro_track_fail:
	lisa_mem_free(handle);
	LISA_PLY_LOGI(TAG, "micro player create [err]");
	return NULL;
}

void lisa_player_micro_destory(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "micro player destory [in]");

	micro_player_t *handle = (micro_player_t *)h;
	if (handle) {
		// Exit Thread
		handle->m_run = false;
		micro_player_msg_t msg = {
				.type = MICRO_PLAYER_MSG_NONE,
		};
		if (lisa_queue_push(handle->m_msg_que, &msg, sizeof(micro_player_msg_t), 0) != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push exit event to que fail");
		}
		lisa_thread_mdelay(500);
		// Delete Queue
		lisa_queue_delete(handle->m_msg_que);
		// Release Track
		lisa_track_destory(handle->m_track);
		// Uninit auth
		lisa_player_auth_uninit();

		lisa_mem_free(handle);
	}

	LISA_PLY_LOGI(TAG, "micro player destory [out]");
}

PlayerErr lisa_player_micro_play(PLAYER_HANDLE h, const char *const url)
{
	micro_player_t *handle = (micro_player_t *)h;
	if (handle) {
		strcpy(handle->m_url, url);
		micro_player_msg_t msg = {
				.type = MICRO_PLAYER_MSG_PLAY,
		};
		if (lisa_queue_push(handle->m_msg_que, &msg, sizeof(micro_player_msg_t), 0) != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push play event to que fail for %s", url);
			return PLAYER_ERR;
		}
		return PLAYER_OK;
	}
	return PLAYER_INVALID_HANDLE;
}

PlayerErr lisa_player_micro_stop(PLAYER_HANDLE h)
{
	micro_player_t *handle = (micro_player_t *)h;
	if (handle) {
		if (handle->m_state == MICRO_PLAYER_ST_PLAYING) {
			LISA_PLY_LOGD(TAG, "want stop micro player");
			// want Stop
			handle->m_want_stop = true;
		} else {
			LISA_PLY_LOGD(TAG, "micro player not playing, dont need stop");
		}
	}
	return PLAYER_OK;
}

PlayerErr lisa_player_micro_set_vol(PLAYER_HANDLE h, int vol)
{
	micro_player_t *handle = (micro_player_t *)h;
	if (handle) {
		return lisa_track_set_vol(handle->m_track, vol);
	}
	return PLAYER_INVALID_HANDLE;
}

PlayerErr lisa_player_micro_throw_low_energy(PLAYER_HANDLE h, int throw_time_ms)
{
	micro_player_t *handle = (micro_player_t *)h;
	lisa_track_set_max_throw_size(handle->m_track, throw_time_ms);
	return PLAYER_OK;
}
