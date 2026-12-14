// Sys include
#include <stdio.h>
#include <fcntl.h>
#include <string.h>
// Player interface
#include "lisa_player.h"
#include "player.h"
// lisa porting
#include <player_log.h>
#include <lisa_mem.h>
#include <lisa_queue.h>
#include <lisa_thread.h>
#include <lisa_mutex.h>
#include <lisa_semaphore.h>
// lisa player inner include
#include "lisa_play.h"
#include "lisa_demux.h"
#include "lisa_decode.h"
#include "lisa_track.h"
#include "flow_base.h"
#include "mempool_util.h"
#include "url.h"
#include "http.h"
#include "player_common.h"
#include "avformat/avformat.h"
#include "lisa_auth.h"

#define TAG "lisa-player"

#ifndef LISA_PLAYER_STOP_MSG_TIMEOUT_MS
#define LISA_PLAYER_STOP_MSG_TIMEOUT_MS (1000)
#endif

#ifndef LISA_PLAYER_STOP_WAIT_TIMEOUT_MS
#define LISA_PLAYER_STOP_WAIT_TIMEOUT_MS (5000)
#endif

static inline bool _player_is_seeking(const lisa_player_t *handle)
{
	return __atomic_load_n(&handle->m_seeking, __ATOMIC_ACQUIRE);
}

static inline void _player_set_seeking(lisa_player_t *handle, bool seeking)
{
	__atomic_store_n(&handle->m_seeking, seeking, __ATOMIC_RELEASE);
}

/*
 * A network read can keep the player thread away from its control queue long
 * enough for FLOW_EVT/PROGRESS messages to fill it.  STOP must not wait behind
 * those stale notifications: they describe the stream we are abandoning and
 * keeping them only delays recovery after a Wi-Fi loss.  Drain only FLOW_EVT/
 * PROGRESS messages; RESET and other control messages may have a waiter and
 * must be restored in their original order.
 */
static void _player_discard_stale_messages(lisa_player_t *handle)
{
	player_msg_t msg;
	player_msg_t pending[LISA_PLAYER_MSG_QUE_COUNT];
	uint32_t pending_count = 0;
	uint32_t dropped = 0;

	while (lisa_queue_pop((lisa_queue_t *)handle->m_que, &msg,
			 sizeof(msg), 0) == LISA_OK) {
		if (msg.type == PLAYER_MSG_FLOW_EVT) {
			if (msg.arg2 != NULL) {
				lisa_mem_free(msg.arg2);
			}
			dropped++;
		} else if (msg.type == PLAYER_MSG_PROGRESS) {
			dropped++;
		} else if (pending_count < LISA_PLAYER_MSG_QUE_COUNT) {
			pending[pending_count++] = msg;
		} else {
			/* The queue cannot contain more than LISA_PLAYER_MSG_QUE_COUNT
			 * entries; keep this guard in case a port changes that invariant. */
			LISA_PLY_LOGE(TAG, "control queue overflow while stopping");
		}
	}

	for (uint32_t i = 0; i < pending_count; i++) {
		if (lisa_queue_push((lisa_queue_t *)handle->m_que, &pending[i],
				 sizeof(pending[i]), LISA_OS_WAIT_FOREVER) != LISA_OK) {
			LISA_PLY_LOGE(TAG, "restore control message %u while stopping failed", i);
		}
	}

	/* A dropped PROGRESS message must not permanently suppress future reports. */
	if (handle->m_progress_msg_lock != NULL) {
		lisa_mutex_lock((lisa_mutex_t *)handle->m_progress_msg_lock,
				LISA_OS_WAIT_FOREVER);
		handle->m_progress_msg_pending = false;
		handle->m_progress_allow_paused = false;
		lisa_mutex_unlock((lisa_mutex_t *)handle->m_progress_msg_lock);
	}

	if (dropped > 0U) {
		LISA_PLY_LOGW(TAG, "drop %u stale notifications before stop", dropped);
	}
}

static void _player_notify_playing(lisa_player_t *handle)
{
	PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_PLAYING, 0, 0);
	if (handle->m_play) {
		lisa_play_report_progress(handle->m_play, false);
		lisa_play_set_progress_active(handle->m_play, true);
	}
}

static int _player_enqueue_progress(lisa_player_t *handle, uint32_t position_ms,
		bool completed, bool allow_paused)
{
	if (!handle->m_progress_msg_lock) return LISA_FAIL;

	lisa_mutex_lock((lisa_mutex_t *)handle->m_progress_msg_lock, LISA_OS_WAIT_FOREVER);
	handle->m_progress_position_ms = position_ms;
	if (allow_paused) {
		handle->m_progress_allow_paused = true;
	}
	if (handle->m_progress_msg_pending) {
		lisa_mutex_unlock((lisa_mutex_t *)handle->m_progress_msg_lock);
		return LISA_OK;
	}
	handle->m_progress_msg_pending = true;
	lisa_mutex_unlock((lisa_mutex_t *)handle->m_progress_msg_lock);

	player_msg_t msg = {
			.type = PLAYER_MSG_PROGRESS,
	};
	int ret = lisa_queue_push((lisa_queue_t *)handle->m_que, &msg, sizeof(msg),
			completed ? LISA_OS_WAIT_FOREVER : 0);
	if (ret != LISA_OK) {
		lisa_mutex_lock((lisa_mutex_t *)handle->m_progress_msg_lock, LISA_OS_WAIT_FOREVER);
		handle->m_progress_msg_pending = false;
		handle->m_progress_allow_paused = false;
		lisa_mutex_unlock((lisa_mutex_t *)handle->m_progress_msg_lock);
	}
	return ret;
}

// 其它地方使用内存池地方
#ifndef LISA_PLAYER_MEMPOOL_OTHER
#define LISA_PLAYER_MEMPOOL_OTHER (60 * 1024)
#endif
// 默认音量最大
#define LISA_PLAYER_DEFAULT_VOLUME (100)
// 最大音量
#define LISA_PLAYER_MAX_VOLUME (100)
// 最小音量
#define LISA_PLAYER_MIN_VOLUME (0)

// Lisa Player Version
static const char __lisa_player_ver__[] =
				PLY2STR(LISA_PLAYER_VER_MAJOR)"."
				PLY2STR(LISA_PLAYER_VER_MINOR)"."
				PLY2STR(LISA_PLAYER_VER_RESVE)"."
				PLY2STR(LISA_PLAYER_VER_BUILD)"_"
				PLY2STR(LISA_PLAYER_GIT_REVISION);

// 主消息处理函数
void _player_td_func(void *arg);
// 播放器Reset
PlayerErr _player_reset(PLAYER_HANDLE h, player_reset_type by);
// 播放器错误处理
void _player_error(lisa_player_t *handle, int err_code);
// 播放器Reset
PlayerErr _player_prepare(PLAYER_HANDLE h);
// 播放器play
PlayerErr _player_play(PLAYER_HANDLE h);
// 播放器seek
PlayerErr _player_seek(PLAYER_HANDLE h, int seek_ms);

static uint32_t s_demux_data_que_size = DEMUX_DATA_QUE_SIZE;

static uint32_t lisa_player_get_memorypool_size(uint32_t demux_quebuf_size)
{
	return demux_quebuf_size + DECODE_DATA_QUE_SIZE + LISA_PLAYER_MEMPOOL_OTHER;
}

static PlayerErr lisa_player_config_demux_quebuf_size(lisa_player_t *handle)
{
	s_demux_data_que_size = DEMUX_DATA_QUE_SIZE;
	PlayerErr ret = lisa_player_cache_config();
	if (ret != PLAYER_OK) {
		LISA_PLY_LOGW(TAG, "config demux quebuf size fail %d", ret);
		return ret;
	}
	if (s_demux_data_que_size == 0) {
		LISA_PLY_LOGW(TAG, "invalid demux quebuf size 0");
		return PLAYER_INVALID_PARAM;
	}

	handle->m_demux_quebuf_size = s_demux_data_que_size;
	return PLAYER_OK;
}

void lisa_player_set_loglev(int level)
{
	lisa_player_log_set_level(level);
}

void lisa_player_dns_cache_clear(void)
{
#if (ONLY_OFFLINE == 0)
	/* 不包含 dns.h：它引入的 lwIP 头与 mempool 类型定义冲突。 */
	extern void dns_clear_cache(void);
	dns_clear_cache();
#endif
}

const char * lisa_player_get_version()
{
#ifdef LISA_PLAYER_VERSION
	static char *player_version = LISA_PLAYER_VERSION;
	return player_version;
#else
	return __lisa_player_ver__;
#endif
}

PlayerErr lisa_player_cache_set(uint32_t size)
{
	if (size == 0) {
		LISA_PLY_LOGW(TAG, "invalid demux quebuf size 0");
		return PLAYER_INVALID_PARAM;
	}

	s_demux_data_que_size = size;
	return PLAYER_OK;
}

__attribute__((weak)) PlayerErr lisa_player_cache_config(void)
{
	return lisa_player_cache_set(DEMUX_DATA_QUE_SIZE);
}

PLAYER_HANDLE lisa_player_create_by_card(const char *name, int id, const char *const card_name)
{
	LISA_PLY_LOGI(TAG, "lisa player create [in]");
#ifdef LISA_PLAYER_VERSION
	LISA_PLY_LOGI(TAG, "lisa player version %s", LISA_PLAYER_VERSION);
#else
	LISA_PLY_LOGI(TAG, "lisa player version %s", __lisa_player_ver__);
#endif

	LISA_PLY_LOGD(TAG, "mempool size: %d, stack size: %d",
						LISA_PLAYER_MEMPOOL_OTHER, LISA_PLAYER_TD_STACK_SIZE);

	lisa_player_t *handle = (lisa_player_t *)lisa_mem_calloc(1, sizeof(lisa_player_t));
	if (!handle) {
		LISA_PLY_LOGE(TAG, "malloc player fail");
		return NULL;
	}

	if (lisa_player_config_demux_quebuf_size(handle) != PLAYER_OK) {
		goto PLAYER_ERR_MEMPOOL_INIT;
	}
	LISA_PLY_LOGI(TAG, "demux quebuf size: %u", handle->m_demux_quebuf_size);
	if (mempool_init(lisa_player_get_memorypool_size(handle->m_demux_quebuf_size)) < 0) {
		LISA_PLY_LOGE(TAG, "init memory pool fail");
		goto PLAYER_ERR_MEMPOOL_INIT;
	}

#ifdef PLAYER_PLATFORM_FREERTOS
	handle->m_demux_task_mem = lisa_mem_alloc(DEMUX_DATA_TD_STACK_SIZE);
	if (!handle->m_demux_task_mem) {
		LISA_PLY_LOGE(TAG, "malloc demux task memory %d fail", DEMUX_DATA_TD_STACK_SIZE);
		goto PLAYER_ERR_DEMUX_TASK_INIT;
	}
	handle->m_decode_task_mem = lisa_mem_alloc(DECODE_DATA_TD_STACK_SIZE);
	if (!handle->m_decode_task_mem) {
		LISA_PLY_LOGE(TAG, "malloc decode task memory %d fail", DECODE_DATA_TD_STACK_SIZE);
		goto PLAYER_ERR_DECODE_TASK_INIT;
	}
	handle->m_play_task_mem = lisa_mem_alloc(PLAY_DATA_TD_STACK_SIZE);
	if (!handle->m_play_task_mem) {
		LISA_PLY_LOGE(TAG, "malloc play task memory %d fail", PLAY_DATA_TD_STACK_SIZE);
		goto PLAYER_ERR_PLAY_TASK_INIT;
	}
#else
	handle->m_demux_task_mem = NULL;
	handle->m_decode_task_mem = NULL;
	handle->m_play_task_mem = NULL;
#endif

	handle->m_demux_quebuf_mem = mempool_malloc(handle->m_demux_quebuf_size);
	if (!(handle->m_demux_quebuf_mem)) {
		LISA_PLY_LOGE(TAG, "malloc demux quebuf %u from mempool fail", handle->m_demux_quebuf_size);
		goto LISA_DEMUX_ERR_DEMUX_QUEBUF;
	}

	handle->m_decode_quebuf_mem = mempool_malloc(DECODE_DATA_QUE_SIZE);
	if (!(handle->m_decode_quebuf_mem)) {
		LISA_PLY_LOGE(TAG, "malloc decode quebuf %d from mempool fail", DECODE_DATA_QUE_SIZE);
		goto LISA_DECODE_ERR_DECODE_QUEBUF;
	}

	handle->m_track = lisa_track_create(card_name);
	if (handle->m_track == NULL) {
		LISA_PLY_LOGE(TAG, "create track fail");
		goto PLAYER_ERR_TRACK_INIT;
	}

	lisa_player_auth_init();

	handle->m_init = false;
	handle->m_throw_time = 0;
	handle->m_decode_prepared_count = DECODE_PREPARED_COUNT;
	handle->m_readstream_buf_size = 0;
	handle->m_http_read_retry_count = READ_RETRY_CNT;
	handle->m_http_prefetch_disabled = false;
	handle->m_http_prefetch_start_size_override = false;
	handle->m_http_prefetch_start_size = 0;
	handle->m_release_on_stop = false;
	handle->m_prob_fmt = -1;
	handle->m_cb = NULL;
	handle->m_url_ctx = NULL;
	const int name_len = strlen(name);
	handle->m_name = lisa_mem_alloc(name_len + 1);
	memcpy(handle->m_name, name, name_len + 1);

	handle->m_que = (struct lisa_queue_t *)lisa_queue_create(
			LISA_PLAYER_MSG_QUE_COUNT, (uint8_t *)(LISA_PLAYER_MSG_QUE_NAME), sizeof(player_msg_t));
	if (!handle->m_que) {
		LISA_PLY_LOGE(TAG, "create player queue fail");
		goto PLAYER_ERR_QUE_CREATE;
	}

	handle->m_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(2);
	if (!handle->m_sem) {
		LISA_PLY_LOGE(TAG, "create player semaphore fail");
		goto PLAYER_ERR_SEM_CREATE;
	}

	handle->m_reset_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(2);
	if (!handle->m_reset_sem) {
		LISA_PLY_LOGE(TAG, "create player reset semaphore fail");
		goto PLAYER_ERR_RESET_SEM_CREATE;
	}

	handle->m_stop_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(2);
	if (!handle->m_stop_sem) {
		LISA_PLY_LOGE(TAG, "create player stop semaphore fail");
		goto PLAYER_ERR_RESET_STOP_SEM_CREATE;
	}

	handle->m_resume_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(2);
	if (!handle->m_resume_sem) {
		LISA_PLY_LOGE(TAG, "create player resume semaphore fail");
		goto PLAYER_ERR_RESET_RESUME_SEM_CREATE;
	}

	handle->m_stream_opened = false;
	handle->m_stream_prot_created = false;
	handle->m_stream_prot_sem = (struct lisa_semaphore_t *)lisa_semaphore_create(1);
	if (!handle->m_stream_prot_sem) {
		LISA_PLY_LOGE(TAG, "create stream protocol semaphore fail");
		goto PLAYER_ERR_STREAM_PROT_SEM_CREATE;
	}

	handle->m_lock = (struct lisa_mutex_t *)lisa_mutex_create();
	if (!(handle->m_lock)) {
		LISA_PLY_LOGE(TAG, "create player lock fail");
		goto PLAYER_ERR_LOCK_CREATE;
	}
	handle->m_progress_msg_lock = (struct lisa_mutex_t *)lisa_mutex_create();
	if (!(handle->m_progress_msg_lock)) {
		LISA_PLY_LOGE(TAG, "create progress message lock fail");
		goto PLAYER_ERR_PROGRESS_MSG_LOCK_CREATE;
	}

	handle->m_run = true;
	lisa_thread_attr_t attr;
	attr.name = (uint8_t *)LISA_PLAYER_TD_NAME;
	attr.priority = LISA_PLAYER_TD_PRIORITY;
	attr.stack_size = LISA_PLAYER_TD_STACK_SIZE;
	handle->m_td = (struct lisa_thread_t *)lisa_thread_create(&attr, _player_td_func, handle);
	if (!handle->m_td) {
		LISA_PLY_LOGE(TAG, "create player thread fail");
		goto PLAYER_ERR_TD_CREATE;
	}

	handle->m_init = true;
	handle->m_player_state = PLAYER_ST_NONE;
	handle->m_seeking = false;
	handle->m_id = id;
	handle->m_app_data_hook = NULL;
	handle->m_app_hook_type = PLAYER_HOOK_NONE;
	__atomic_store_n(&handle->m_progress_interval_ms,
			LISA_PLAYER_PROGRESS_INTERVAL_MS, __ATOMIC_RELEASE);

	LISA_PLY_LOGI(TAG, "lisa player create [out]");
	return handle;

PLAYER_ERR_TD_CREATE:
	if (handle->m_progress_msg_lock) {
		lisa_mutex_delete((lisa_mutex_t *)handle->m_progress_msg_lock);
	}
PLAYER_ERR_PROGRESS_MSG_LOCK_CREATE:
	if (handle->m_lock) lisa_mutex_delete((lisa_mutex_t *)(handle->m_lock));
PLAYER_ERR_LOCK_CREATE:
	if (handle->m_stream_prot_sem) lisa_semaphore_delete((lisa_semaphore_t *)handle->m_stream_prot_sem);
PLAYER_ERR_STREAM_PROT_SEM_CREATE:
	if (handle->m_resume_sem) lisa_semaphore_delete((lisa_semaphore_t *)handle->m_resume_sem);
PLAYER_ERR_RESET_RESUME_SEM_CREATE:
	if (handle->m_stop_sem) lisa_semaphore_delete((lisa_semaphore_t *)handle->m_stop_sem);
PLAYER_ERR_RESET_STOP_SEM_CREATE:
	if (handle->m_reset_sem) lisa_semaphore_delete((lisa_semaphore_t *)handle->m_reset_sem);
PLAYER_ERR_RESET_SEM_CREATE:
	if (handle->m_sem) lisa_semaphore_delete((lisa_semaphore_t *)handle->m_sem);
PLAYER_ERR_SEM_CREATE:
	if (handle->m_que) lisa_queue_delete((lisa_queue_t *)handle->m_que);
PLAYER_ERR_QUE_CREATE:
	if (handle->m_name) lisa_mem_free(handle->m_name);
	lisa_track_destory(handle->m_track);
	lisa_player_auth_uninit();
PLAYER_ERR_TRACK_INIT:
	if (handle->m_decode_quebuf_mem) mempool_free(handle->m_decode_quebuf_mem);
LISA_DECODE_ERR_DECODE_QUEBUF:
	if (handle->m_demux_quebuf_mem) mempool_free(handle->m_demux_quebuf_mem);
LISA_DEMUX_ERR_DEMUX_QUEBUF:
	if (handle->m_play_task_mem) lisa_mem_free(handle->m_play_task_mem);
PLAYER_ERR_PLAY_TASK_INIT:
	if (handle->m_decode_task_mem) lisa_mem_free(handle->m_decode_task_mem);
PLAYER_ERR_DECODE_TASK_INIT:
	if (handle->m_demux_task_mem) lisa_mem_free(handle->m_demux_task_mem);
PLAYER_ERR_DEMUX_TASK_INIT:
	mempool_uninit();
PLAYER_ERR_MEMPOOL_INIT:
	if (handle) lisa_mem_free(handle);
	LISA_PLY_LOGE(TAG, "lisa player create [err]");
	return NULL;
}

PLAYER_HANDLE lisa_player_create(const char *name, int id)
{
	return lisa_player_create_by_card(name, id, "");
}

void lisa_player_destory(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player destory [in]");

	lisa_player_t *handle = (lisa_player_t *)h;
	if (!handle) return;

	int ret = PLAYER_PUSH_MSG_WITH_T_A2(
			handle, PLAYER_MSG_RESET, PLAYER_RESET_BY_DESTORY, ((void *)handle));
	if (ret != LISA_OK) {
		LISA_PLY_LOGE(TAG, "push reset msg to queue fail");
	} else {
		LISA_PLY_LOGD(TAG, "wait reset ...");
		lisa_semaphore_take((lisa_semaphore_t *)(handle->m_reset_sem), LISA_OS_WAIT_FOREVER);
		LISA_PLY_LOGD(TAG, "reset complete ...");
	}

	handle->m_run = false;
	ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_EXIT);
	if (ret != LISA_OK) {
		LISA_PLY_LOGW(TAG, "push exit msg to queue fail");
	} else {
		ret = lisa_semaphore_take((lisa_semaphore_t *)handle->m_sem, LISA_OS_WAIT_FOREVER);
		if (ret != LISA_OK) LISA_PLY_LOGW(TAG, "take exit msg sem fail");
	}
	if (handle->m_lock) lisa_mutex_delete((lisa_mutex_t *)handle->m_lock);
	if (handle->m_progress_msg_lock) {
		lisa_mutex_delete((lisa_mutex_t *)handle->m_progress_msg_lock);
	}
#if !defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)
	if (handle->m_td) lisa_thread_delete((lisa_thread_t *)handle->m_td);
#endif
	if (handle->m_reset_sem) lisa_semaphore_delete((lisa_semaphore_t *)(handle->m_reset_sem));
	if (handle->m_stop_sem) lisa_semaphore_delete((lisa_semaphore_t *)(handle->m_stop_sem));
	if (handle->m_resume_sem) lisa_semaphore_delete((lisa_semaphore_t *)(handle->m_resume_sem));
	if (handle->m_stream_prot_sem) lisa_semaphore_delete((lisa_semaphore_t *)(handle->m_stream_prot_sem));
	if (handle->m_sem) lisa_semaphore_delete((lisa_semaphore_t *)handle->m_sem);
	if (handle->m_que) lisa_queue_delete((lisa_queue_t *)handle->m_que);
	if (handle->m_name) lisa_mem_free(handle->m_name);
	// track释放
	if (handle->m_track) lisa_track_destory(handle->m_track);
	if (handle->m_play_task_mem) lisa_mem_free(handle->m_play_task_mem);
	if (handle->m_decode_task_mem) lisa_mem_free(handle->m_decode_task_mem);
	if (handle->m_demux_task_mem) lisa_mem_free(handle->m_demux_task_mem);
	if (handle->m_demux_quebuf_mem) mempool_free(handle->m_demux_quebuf_mem);
	if (handle->m_decode_quebuf_mem) mempool_free(handle->m_decode_quebuf_mem);
	if (handle->m_decode_getbuf_mem) lisa_mem_free(handle->m_decode_getbuf_mem);
	if (handle) lisa_mem_free(handle);

	// 内存池释放
	mempool_uninit();
	lisa_player_auth_uninit();

	LISA_PLY_LOGI(TAG, "player destory [out]");
}

PlayerErr lisa_player_set_callback(PLAYER_HANDLE h, player_callback cb)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set player callback");
	__atomic_store_n(&((lisa_player_t *)h)->m_cb, cb, __ATOMIC_RELEASE);

	return PLAYER_OK;
}

PlayerErr lisa_player_set_progress_interval(PLAYER_HANDLE h, uint32_t interval_ms)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set progress interval");
	if (interval_ms > 0 && interval_ms < LISA_PLAYER_PROGRESS_MIN_INTERVAL_MS) {
		LISA_PLY_LOGE(TAG, "progress interval %u is less than %u ms",
				interval_ms, LISA_PLAYER_PROGRESS_MIN_INTERVAL_MS);
		return PLAYER_INVALID_PARAM;
	}

	lisa_player_t *handle = (lisa_player_t *)h;
	lisa_mutex_lock((lisa_mutex_t *)handle->m_lock, LISA_OS_WAIT_FOREVER);
	__atomic_store_n(&handle->m_progress_interval_ms, interval_ms, __ATOMIC_RELEASE);
	if (handle->m_play) {
		lisa_play_set_progress_interval(handle->m_play, interval_ms);
	}
	lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
	return PLAYER_OK;
}

PlayerErr lisa_player_set_decode_prepared_count(PLAYER_HANDLE h, uint32_t count)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set decode prepared count");
	if (count == 0) {
		return PLAYER_INVALID_PARAM;
	}

	((lisa_player_t *)h)->m_decode_prepared_count = count;
	LISA_PLY_LOGI(TAG, "set decode prepared count %u", count);

	return PLAYER_OK;
}

PlayerErr lisa_player_reserve_decode_buffer(PLAYER_HANDLE h, uint32_t size)
{
	lisa_player_t *handle = (lisa_player_t *)h;
	void *buffer;

	PLAYER_CODE_HANDLE_CHECK(handle, "reserve decode buffer");
	if (size == 0) return PLAYER_INVALID_PARAM;

	lisa_mutex_lock((lisa_mutex_t *)handle->m_lock, LISA_OS_WAIT_FOREVER);
	if (handle->m_decode != NULL) {
		lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
		return PLAYER_INVALID_STATE;
	}
	if (handle->m_decode_getbuf_size >= size) {
		lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
		return PLAYER_OK;
	}
	buffer = lisa_mem_realloc(handle->m_decode_getbuf_mem, size);
	if (buffer == NULL) {
		lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
		return PLAYER_NO_MEMORY;
	}
	handle->m_decode_getbuf_mem = buffer;
	handle->m_decode_getbuf_size = size;
	lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
    return PLAYER_OK;
}

PlayerErr lisa_player_set_readstream_buf_size(PLAYER_HANDLE h, uint32_t size)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set readstream buf size");

	lisa_player_t *handle = (lisa_player_t *)h;
	if (handle->m_url_ctx != NULL || handle->m_player_state != PLAYER_ST_NONE) {
		LISA_PLY_LOGW(TAG, "current state is %d, can't set readstream buf size",
				handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}

	handle->m_readstream_buf_size = size;
	LISA_PLY_LOGI(TAG, "set readstream buf size %u", size);

	return PLAYER_OK;
}

PlayerErr lisa_player_set_http_read_retry_count(PLAYER_HANDLE h, uint32_t count)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set http read retry count");
	if (count == 0) {
		LISA_PLY_LOGW(TAG, "invalid http read retry count 0");
		return PLAYER_INVALID_PARAM;
	}

	lisa_player_t *handle = (lisa_player_t *)h;
	if (handle->m_url_ctx != NULL || handle->m_player_state != PLAYER_ST_NONE) {
		LISA_PLY_LOGW(TAG, "current state is %d, can't set http read retry count",
				handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}

	handle->m_http_read_retry_count = count;
	LISA_PLY_LOGI(TAG, "set http read retry count %u", count);

	return PLAYER_OK;
}

PlayerErr lisa_player_set_http_prefetch(PLAYER_HANDLE h, bool enabled)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set http prefetch");
	lisa_player_t *handle = (lisa_player_t *)h;
	if (handle->m_url_ctx != NULL || handle->m_player_state != PLAYER_ST_NONE) {
		return PLAYER_INVALID_STATE;
	}
	handle->m_http_prefetch_disabled = !enabled;
	return PLAYER_OK;
}

PlayerErr lisa_player_set_http_prefetch_start_size(PLAYER_HANDLE h, uint32_t start_size)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set http prefetch start size");
	lisa_player_t *handle = (lisa_player_t *)h;
	if (handle->m_url_ctx != NULL || handle->m_player_state != PLAYER_ST_NONE) {
		return PLAYER_INVALID_STATE;
	}
	handle->m_http_prefetch_start_size_override = true;
	handle->m_http_prefetch_start_size = start_size;
	return PLAYER_OK;
}

PlayerErr lisa_player_set_release_on_stop(PLAYER_HANDLE h, bool enabled)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set release on stop");
	lisa_player_t *handle = (lisa_player_t *)h;
	if (handle->m_url_ctx != NULL || handle->m_player_state != PLAYER_ST_NONE) {
		return PLAYER_INVALID_STATE;
	}
	handle->m_release_on_stop = enabled;
	return PLAYER_OK;
}

PlayerErr lisa_player_seturl(PLAYER_HANDLE h, const char *url)
{
	LISA_PLY_LOGI(TAG, "lisa player seturl [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "set url");
	PLAYER_CODE_ARG_CHECK(url, "url", PLAYER_INVALID_PARAM);

	if (!lisa_player_auth_can_play()) {
		LISA_PLY_LOG(TAG, "!!!!!! LISA PLAYER AUTH CHECK FAIL !!!!!!");
		return PLAYER_AUTH_FAIL;
	}

	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_player_state == PLAYER_ST_STOPED) {
		LISA_PLY_LOGI(TAG, "player stoped, now reset before seturl");
		int ret = PLAYER_PUSH_MSG_WITH_T_A2(
				handle, PLAYER_MSG_RESET, PLAYER_RESET_BY_REPLAY, ((void *)handle));
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push reset msg to queue fail");
			return PLAYER_ERR;
		}

		LISA_PLY_LOGD(TAG, "wait reset ...");
		lisa_semaphore_take((lisa_semaphore_t *)(handle->m_reset_sem), LISA_OS_WAIT_FOREVER);
		LISA_PLY_LOGD(TAG, "reset complete ...");
	}

	if (handle->m_player_state != PLAYER_ST_NONE) {
		LISA_PLY_LOGW(TAG, "current state is %d, can't set url", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}

	if (handle->m_url_ctx != NULL ||
		handle->m_demux != NULL ||
		handle->m_decode != NULL ||
		handle->m_play != NULL) {
		LISA_PLY_LOGW(TAG, "maybe has memory leak");
	}

	// 构建Context
	URLContext *ctx = buildURLContext(url, NULL, 0);
	if (!ctx) {
		LISA_PLY_LOGE(TAG, "build url context fail");
		return PLAYER_INVALID_CTX;
	}
	ctx->readstream_buf_size = handle->m_readstream_buf_size;
	ctx->http_read_retry_count = handle->m_http_read_retry_count;
	ctx->http_prefetch_disabled = handle->m_http_prefetch_disabled;
	ctx->http_prefetch_start_size_override = handle->m_http_prefetch_start_size_override;
	ctx->http_prefetch_start_size = handle->m_http_prefetch_start_size;
	handle->m_url_ctx = ctx;

	// 标记流数据未打开
	handle->m_stream_opened = false;

	// Ready Prepare
	int ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_PREPARE);
	if (ret != LISA_OK) {
		LISA_PLY_LOGE(TAG, "push prepare msg to queue fail");
		destoryURLContext(ctx);
		return PLAYER_ERR;
	}

	LISA_PLY_LOGI(TAG, "lisa player seturl [out]");
	return PLAYER_OK;
}

int lisa_player_get_format(PLAYER_HANDLE h)
{
	PLAYER_CODE_HANDLE_CHECK(h, "get format");
	lisa_player_t *handle = (lisa_player_t *)h;

	return handle->m_prob_fmt;
}

PlayerErr lisa_player_seturl_with_header(PLAYER_HANDLE h, const char *url, const char *headers, int header_len)
{
	LISA_PLY_LOGI(TAG, "lisa player seturl [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "set url");
	PLAYER_CODE_ARG_CHECK(url, "url", PLAYER_INVALID_PARAM);

	if (!lisa_player_auth_can_play()) {
		LISA_PLY_LOG(TAG, "!!!!!! LISA PLAYER AUTH CHECK FAIL !!!!!!");
		return PLAYER_AUTH_FAIL;
	}

	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_player_state == PLAYER_ST_STOPED) {
		LISA_PLY_LOGI(TAG, "player stoped, now reset before seturl");
		int ret = PLAYER_PUSH_MSG_WITH_T_A2(
				handle, PLAYER_MSG_RESET, PLAYER_RESET_BY_REPLAY, ((void *)handle));
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push reset msg to queue fail");
			return PLAYER_ERR;
		}

		LISA_PLY_LOGD(TAG, "wait reset ...");
		lisa_semaphore_take((lisa_semaphore_t *)(handle->m_reset_sem), LISA_OS_WAIT_FOREVER);
		LISA_PLY_LOGD(TAG, "reset complete ...");
	}

	if (handle->m_player_state != PLAYER_ST_NONE) {
		LISA_PLY_LOGW(TAG, "current state is %d, can't set url", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}

	if (handle->m_url_ctx != NULL ||
		handle->m_demux != NULL ||
		handle->m_decode != NULL ||
		handle->m_play != NULL) {
		LISA_PLY_LOGW(TAG, "maybe has memory leak");
	}

	// 构建Context
	URLContext *ctx = buildURLContext(url, headers, header_len);
	if (!ctx) {
		LISA_PLY_LOGE(TAG, "build url context fail");
		return PLAYER_INVALID_CTX;
	}
	ctx->readstream_buf_size = handle->m_readstream_buf_size;
	ctx->http_read_retry_count = handle->m_http_read_retry_count;
	ctx->http_prefetch_disabled = handle->m_http_prefetch_disabled;
	ctx->http_prefetch_start_size_override = handle->m_http_prefetch_start_size_override;
	ctx->http_prefetch_start_size = handle->m_http_prefetch_start_size;
	handle->m_url_ctx = ctx;

	// Ready Prepare
	int ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_PREPARE);
	if (ret != LISA_OK) {
		LISA_PLY_LOGE(TAG, "push prepare msg to queue fail");
		destoryURLContext(ctx);
		return PLAYER_ERR;
	}

	LISA_PLY_LOGI(TAG, "lisa player seturl [out]");
	return PLAYER_OK;
}

int lisa_player_put_stream_data(PLAYER_HANDLE h, uint8_t *data, uint32_t size, uint32_t wait_ms)
{
	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "put_stream_data");

	URLContext *ctx = handle->m_url_ctx;
	PLAYER_CODE_HANDLE_CHECK(ctx, "put_stream_data ctx");

	lisa_mutex_lock((lisa_mutex_t *)(handle->m_lock), LISA_OS_WAIT_FOREVER);
	if (!handle->m_stream_opened) {
		LISA_PLY_LOGI(TAG, "wait stream open...");
		handle->m_stream_prot_created = true;
		lisa_mutex_unlock((lisa_mutex_t *)(handle->m_lock));
		lisa_semaphore_take((lisa_semaphore_t *)(handle->m_stream_prot_sem), LISA_OS_WAIT_FOREVER);
		// 重新获得锁
		lisa_mutex_lock((lisa_mutex_t *)(handle->m_lock), LISA_OS_WAIT_FOREVER);
		handle->m_stream_prot_created = false;
		LISA_PLY_LOGI(TAG, "stream has opened");
	}
	lisa_mutex_unlock((lisa_mutex_t *)(handle->m_lock));

	if (ctx->prot) {
		if (ctx->prot->hook.put) {
			return ctx->prot->hook.put(ctx, (char *)data, size, wait_ms);
		}
	} else {
		LISA_PLY_LOGE(TAG, "protocol is null for put stream data");
	}
	return PLAYER_INVALID_HANDLE;
}

PlayerErr lisa_player_play(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "lisa player play [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "play");
	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_player_state == PLAYER_ST_PREPARED ||
			handle->m_player_state == PLAYER_ST_STOPED) {
		int err_code = _player_play(handle);
		if (err_code == PLAYER_OK) {
			handle->m_player_state = PLAYER_ST_PLAYING;
			player_flow_msg_t *flow_msg = (player_flow_msg_t *)lisa_mem_alloc(sizeof(player_flow_msg_t));
			flow_msg->type = FLOW_PLAY;
			flow_msg->evt = FLOW_EVT_AUDIO_START;
			flow_msg->arg1 = 0;
			flow_msg->arg = handle;
			int ret = PLAYER_PUSH_MSG_WITH_T_A2(handle, PLAYER_MSG_FLOW_EVT, 0, flow_msg);
			if (ret != LISA_OK) {
				LISA_PLY_LOGE(TAG, "push play event to queue fail");
				lisa_mem_free(flow_msg);
				return PLAYER_ERR;
			}
			// PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_PLAYING, 0, 0);
		} else {
			handle->m_player_state = PLAYER_ST_ERROR;
			// 内部reset
			_player_reset(handle, PLAYER_RESET_BY_PLAY_ERROR);
			player_flow_msg_t *flow_msg = (player_flow_msg_t *)lisa_mem_alloc(sizeof(player_flow_msg_t));
			flow_msg->type = FLOW_PLAY;
			flow_msg->evt = FLOW_EVT_PLAY_ERROR;
			flow_msg->arg1 = err_code;
			flow_msg->arg = handle;
			int ret = PLAYER_PUSH_MSG_WITH_T_A2(handle, PLAYER_MSG_FLOW_EVT, 0, flow_msg);
			if (ret != LISA_OK) {
				LISA_PLY_LOGE(TAG, "push error event to queue fail");
				lisa_mem_free(flow_msg);
				return PLAYER_ERR;
			} else {
				// Play Operation Fail
				return PLAYER_OP_FAIL;
			}
		}

		LISA_PLY_LOGI(TAG, "lisa player play [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support play", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_pause(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "lisa player pause [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "pause");
	lisa_player_t *handle = (lisa_player_t *)h;

	if (_player_is_seeking(handle)) {
		LISA_PLY_LOGW(TAG, "player seeking, can't pause");
		return PLAYER_OP_FAIL;
	}

	if (handle->m_player_state == PLAYER_ST_PLAYING ||
		handle->m_player_state == PLAYER_ST_PREPARED) {
		// Ready Pause
		int ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_PAUSE);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push pause msg to queue fail");
			return PLAYER_ERR;
		}
		LISA_PLY_LOGI(TAG, "lisa player pause [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support pause", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_resume(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "lisa player resume [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "resume");
	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_player_state == PLAYER_ST_PAUSED) {
		// Ready Resume
		int ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_REUSME);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push resume msg to queue fail");
			return PLAYER_ERR;
		}
		LISA_PLY_LOGI(TAG, "lisa player resume [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support resume", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_resume_sync(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "lisa player sync resume [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "sync_resume");
	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_player_state == PLAYER_ST_PAUSED) {
		// Ready Resume
		int ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_REUSME);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push resume msg to queue fail");
			return PLAYER_ERR;
		} else {
			LISA_PLY_LOGD(TAG, "wait sync resume ...");
			lisa_semaphore_take((lisa_semaphore_t *)(handle->m_resume_sem), LISA_OS_WAIT_FOREVER);
			LISA_PLY_LOGD(TAG, "sync resume complete ...");
		}
		
		LISA_PLY_LOGI(TAG, "lisa player sync resume [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support sync resume", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_stop(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "lisa player stop [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "stop");
	lisa_player_t *handle = (lisa_player_t *)h;
	URLContext *ctx = handle->m_url_ctx;

	// Stop是上层的恢复手段, 不能被Seek挡住: 若Demux因资源末尾/网络异常没有回调
	// Seek Complete, Seek标记会一直存在, 拒绝Stop会让播放器再也无法被停止和重播
	if (_player_is_seeking(handle)) {
		LISA_PLY_LOGW(TAG, "player seeking, force stop");
		_player_set_seeking(handle, false);
	}

	if (handle->m_demux) {
		lisa_demux_mark_stop(handle->m_demux, true);
	}

	if (ctx && ctx->prot && ctx->prot->url_pre_close) {
		ctx->prot->url_pre_close(ctx);
	}

	if (handle->m_player_state == PLAYER_ST_PLAYING || handle->m_player_state == PLAYER_ST_PAUSED) {
		// Ready Stop
		_player_discard_stale_messages(handle);
		int ret = PLAYER_PUSH_MSG_WITH_T(handle, PLAYER_MSG_STOP);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push stop msg to queue fail");
			return PLAYER_ERR;
		}
		LISA_PLY_LOGI(TAG, "lisa player stop [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support stop", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_stop_sync(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "lisa player sync stop [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "sync_stop");
	lisa_player_t *handle = (lisa_player_t *)h;
	URLContext *ctx = handle->m_url_ctx;

	// 同lisa_player_stop: Stop必须能够打断未完成的Seek
	if (_player_is_seeking(handle)) {
		LISA_PLY_LOGW(TAG, "player seeking, force sync stop");
		_player_set_seeking(handle, false);
	}

	if (handle->m_demux) {
		lisa_demux_mark_stop(handle->m_demux, true);
	}

	if (ctx && ctx->prot && ctx->prot->url_pre_close) {
		ctx->prot->url_pre_close(ctx);
	}

	if (handle->m_player_state == PLAYER_ST_PLAYING ||
		handle->m_player_state == PLAYER_ST_PAUSED ||
		handle->m_player_state == PLAYER_ST_PREPARED ||
		handle->m_player_state == PLAYER_ST_READY_TO_PLAY) {
		// Ready Stop
		if (lisa_semaphore_clear((lisa_semaphore_t *)(handle->m_stop_sem)) != LISA_OK) {
			LISA_PLY_LOGE(TAG, "clear stop semaphore fail");
			return PLAYER_ERR;
		}

		_player_discard_stale_messages(handle);

		player_msg_t stop_msg = {
				.type = PLAYER_MSG_STOP,
		};
		int ret;
		do {
			ret = lisa_queue_push((lisa_queue_t *)handle->m_que, &stop_msg,
					sizeof(stop_msg), LISA_PLAYER_STOP_MSG_TIMEOUT_MS);
			if (ret != LISA_OK && handle->m_release_on_stop && handle->m_run) {
				LISA_PLY_LOGW(TAG, "stop queue busy, waiting for cleanup admission");
			}
		} while (ret != LISA_OK && handle->m_release_on_stop && handle->m_run);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push stop msg timeout after %d ms, state=%d",
					LISA_PLAYER_STOP_MSG_TIMEOUT_MS, handle->m_player_state);
			return PLAYER_ERR;
		}

		LISA_PLY_LOGD(TAG, "wait sync stop ...");
		do {
			ret = lisa_semaphore_take((lisa_semaphore_t *)(handle->m_stop_sem),
					LISA_PLAYER_STOP_WAIT_TIMEOUT_MS);
			if (ret != LISA_OK && handle->m_release_on_stop && handle->m_run) {
				/* 等待同一次 STOP 完成，不能重新发送 STOP，否则可能与销毁
				 * 并发执行，并将中间的停止状态误判为资源已全部释放。 */
				LISA_PLY_LOGW(TAG, "stop cleanup pending, state=%d; keep waiting",
						handle->m_player_state);
			}
		} while (ret != LISA_OK && handle->m_release_on_stop && handle->m_run);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG,
					"sync stop timeout after %d ms, state=%d, run=%d, player_td=%p",
					LISA_PLAYER_STOP_WAIT_TIMEOUT_MS, handle->m_player_state,
					handle->m_run, (void *)handle->m_td);
			return PLAYER_OP_FAIL;
		}
		LISA_PLY_LOGD(TAG, "sync stop complete ...");
		LISA_PLY_LOGI(TAG, "lisa player sync stop [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support sync stop", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_reset(PLAYER_HANDLE h)
{
	PLAYER_CODE_HANDLE_CHECK(h, "reset");
	lisa_player_t *handle = (lisa_player_t *)h;
	URLContext *ctx = handle->m_url_ctx;

	if (ctx && ctx->prot && ctx->prot->url_pre_close) {
		ctx->prot->url_pre_close(ctx);
	}

	if (handle->m_player_state == PLAYER_ST_NONE) {
		LISA_PLY_LOGW(TAG, "player has reseted");
		return PLAYER_OP_FAIL;
	}
	if (handle->m_player_state == PLAYER_ST_READY_TO_PLAY) {
		LISA_PLY_LOGW(TAG, "player ready to play, not reset");
		return PLAYER_OP_FAIL;
	}

	int ret = PLAYER_PUSH_MSG_WITH_T_A2(
			handle, PLAYER_MSG_RESET, PLAYER_RESET_BY_USR, ((void *)handle));
	if (ret != LISA_OK) {
		LISA_PLY_LOGE(TAG, "push reset msg to queue fail");
		return PLAYER_ERR;
	}

	LISA_PLY_LOGI(TAG, "wait reset ...");
	lisa_semaphore_take((lisa_semaphore_t *)(handle->m_reset_sem), LISA_OS_WAIT_FOREVER);
	LISA_PLY_LOGI(TAG, "reset complete ...");
	return PLAYER_OK;
}

PlayerErr lisa_player_seek(PLAYER_HANDLE h, int seek_ms)
{
	return lisa_player_seek_ex_tagged(h, seek_ms, NULL, 0U);
}

PlayerErr lisa_player_seek_ex(PLAYER_HANDLE h, int seek_ms,
		player_before_seek_callback before_seek)
	{
	return lisa_player_seek_ex_tagged(h, seek_ms, before_seek, 0U);
}

PlayerErr lisa_player_seek_ex_tagged(PLAYER_HANDLE h, int seek_ms,
		player_before_seek_callback before_seek, uint32_t request_id)
{
	LISA_PLY_LOGI(TAG, "lisa player seek [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "seek");
	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_prob_fmt == AVCodec_PCM) {
		LISA_PLY_LOGW(TAG, "pcm mode not support seek");
		return PLAYER_DEMUX_SEEK_UNSUPPORT;
	}

	PLAYER_CODE_ARG_CHECK(handle->m_url_ctx, "url ctx", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_url_ctx->prot, "url prot", PLAYER_ERR);

	/* HLS 的 seek 由 demux 按分片完成，不依赖播放列表 HTTP 连接的字节 Range
	 * 能力；chunked 或未知长度的播放列表不能因此阻止 seek 请求进入 demux。 */
	if (handle->m_prob_fmt != AVCodec_HLS &&
			!(handle->m_url_ctx->prot->url_seekable(handle->m_url_ctx))) {
		LISA_PLY_LOGW(TAG, "player not support seek");
		return PLAYER_DEMUX_SEEK_UNSUPPORT;
	}

	if (_player_is_seeking(handle)) {
		LISA_PLY_LOGW(TAG, "player seeking, can't seek");
		return PLAYER_OP_FAIL;
	}

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	/* 拒绝必须在这里同步完成: demux_proc_data_seek() 把 demux_seek 的任何非 0
	 * 返回都当成 FLOW_EVT_AUDIO_ERR, 会触发 _player_error 把整条流拆掉。
	 * 直播列表(duration 为 0)和越界目标在这里挡住, 行为和以前被 url_seekable
	 * 挡下时一致: 同步返回错误码, 不动正在播的流。 */
	if (handle->m_prob_fmt == AVCodec_HLS) {
		int32_t duration = lisa_demux_get_duration(handle->m_demux);
		if (duration <= 0) {
			LISA_PLY_LOGW(TAG, "hls has no fixed duration, seek unsupported");
			return PLAYER_DEMUX_SEEK_UNSUPPORT;
		}
		if (seek_ms < 0 || seek_ms >= duration) {
			LISA_PLY_LOGW(TAG, "hls seek %d out of range (duration %d)", seek_ms, duration);
			return PLAYER_DEMUX_SEEK_ERRORTIME;
		}
	}
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	if (handle->m_player_state == PLAYER_ST_PLAYING || 
		handle->m_player_state == PLAYER_ST_PAUSED ||
		handle->m_player_state == PLAYER_ST_PREPARED) {
		// Ready Seek
		lisa_play_set_progress_active(handle->m_play, false);
		_player_set_seeking(handle, true);
		player_msg_t seek_msg = {
				.type = PLAYER_MSG_SEEK,
				.arg1 = seek_ms,
				.before_seek = before_seek,
				.seek_request_id = request_id,
		};
		int ret = lisa_queue_push((lisa_queue_t *)handle->m_que, &seek_msg,
				sizeof(seek_msg), LISA_OS_WAIT_FOREVER);
		if (ret != LISA_OK) {
			LISA_PLY_LOGE(TAG, "push seek msg to queue fail");
			_player_set_seeking(handle, false);
			if (handle->m_player_state == PLAYER_ST_PLAYING) {
				lisa_play_set_progress_active(handle->m_play, true);
			}
			return PLAYER_ERR;
		}
		LISA_PLY_LOGI(TAG, "lisa player seek [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support seek", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerErr lisa_player_seek_sync(PLAYER_HANDLE h, int seek_ms)
{
	LISA_PLY_LOGI(TAG, "lisa player seek sync [in]");

	PLAYER_CODE_HANDLE_CHECK(h, "seek");
	lisa_player_t *handle = (lisa_player_t *)h;

	if (handle->m_prob_fmt == AVCodec_PCM) {
		LISA_PLY_LOGW(TAG, "pcm mode not support seek");
		return PLAYER_DEMUX_SEEK_UNSUPPORT;
	}

	PLAYER_CODE_ARG_CHECK(handle->m_url_ctx, "url ctx", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_url_ctx->prot, "url prot", PLAYER_ERR);

	/* HLS 的 seek 由 demux 按分片完成，不依赖播放列表 HTTP 连接的字节 Range
	 * 能力；chunked 或未知长度的播放列表不能因此阻止 seek 请求进入 demux。 */
	if (handle->m_prob_fmt != AVCodec_HLS &&
			!(handle->m_url_ctx->prot->url_seekable(handle->m_url_ctx))) {
		LISA_PLY_LOGW(TAG, "player not support seek");
		return PLAYER_DEMUX_SEEK_UNSUPPORT;
	}

	if (_player_is_seeking(handle)) {
		LISA_PLY_LOGW(TAG, "player seeking, can't seek");
		return PLAYER_OP_FAIL;
	}

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	/* 拒绝必须在这里同步完成: demux_proc_data_seek() 把 demux_seek 的任何非 0
	 * 返回都当成 FLOW_EVT_AUDIO_ERR, 会触发 _player_error 把整条流拆掉。
	 * 直播列表(duration 为 0)和越界目标在这里挡住, 行为和以前被 url_seekable
	 * 挡下时一致: 同步返回错误码, 不动正在播的流。 */
	if (handle->m_prob_fmt == AVCodec_HLS) {
		int32_t duration = lisa_demux_get_duration(handle->m_demux);
		if (duration <= 0) {
			LISA_PLY_LOGW(TAG, "hls has no fixed duration, seek unsupported");
			return PLAYER_DEMUX_SEEK_UNSUPPORT;
		}
		if (seek_ms < 0 || seek_ms >= duration) {
			LISA_PLY_LOGW(TAG, "hls seek %d out of range (duration %d)", seek_ms, duration);
			return PLAYER_DEMUX_SEEK_ERRORTIME;
		}
	}
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	if (handle->m_player_state == PLAYER_ST_PLAYING || 
		handle->m_player_state == PLAYER_ST_PAUSED ||
		handle->m_player_state == PLAYER_ST_PREPARED) {

		// 开始Seek
		lisa_play_set_progress_active(handle->m_play, false);
		_player_set_seeking(handle, true);
		handle->m_active_seek_request_id = 0U;
		lisa_demux_set_seek_request_id(handle->m_demux, 0U);
		PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_SEEKING, 0, 0);
		// Seeking
		int err_code = _player_seek(handle, seek_ms);
		if (err_code != PLAYER_OK) {
			_player_set_seeking(handle, false);
			_player_error(handle, err_code);
		}
		LISA_PLY_LOGI(TAG, "lisa player seek sync [out]");
		return PLAYER_OK;
	} else {
		LISA_PLY_LOGW(TAG, "current state %d not support seek", handle->m_player_state);
		return PLAYER_INVALID_STATE;
	}
}

PlayerState lisa_player_get_state(PLAYER_HANDLE h)
{
	PLAYER_CODE_HANDLE_CHECK(h, "get_state");
	return ((lisa_player_t *)h)->m_player_state;
}

int32_t lisa_player_get_duration(PLAYER_HANDLE h)
{
	PLAYER_CODE_HANDLE_CHECK(h, "duration");
	lisa_player_t *handle = (lisa_player_t *)h;

	lisa_mutex_lock((lisa_mutex_t *)(handle->m_lock), LISA_OS_WAIT_FOREVER);

	PLAYER_CODE_ARG_CHECK_UNLOCK(handle->m_demux, "demux", PLAYER_ERR, handle->m_lock);
	PLAYER_CODE_ARG_CHECK_UNLOCK(handle->m_url_ctx, "url_context", PLAYER_ERR, handle->m_lock);

	uint32_t dur = lisa_demux_get_duration(handle->m_demux);

	lisa_mutex_unlock((lisa_mutex_t *)(handle->m_lock));
	return dur;
}

int32_t lisa_player_get_pos(PLAYER_HANDLE h)
{
	PLAYER_CODE_HANDLE_CHECK(h, "pos");
	lisa_player_t *handle = (lisa_player_t *)h;

	lisa_mutex_lock((lisa_mutex_t *)(handle->m_lock), LISA_OS_WAIT_FOREVER);

	PLAYER_CODE_ARG_CHECK_UNLOCK(handle->m_demux, "demux", PLAYER_ERR, handle->m_lock);
	PLAYER_CODE_ARG_CHECK_UNLOCK(handle->m_play, "play", PLAYER_ERR, handle->m_lock);

	// Seek位置
	uint32_t seek_pos = lisa_demux_get_seek(handle->m_demux);
	// 已经播放时间
	uint32_t play_ms = lisa_play_get_play_ms(handle->m_play);

	lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
	return seek_pos + play_ms;
}

PlayerErr lisa_player_set_vol(PLAYER_HANDLE h, int vol)
{
	PLAYER_CODE_HANDLE_CHECK(h, "set_vol");

	if (vol < LISA_PLAYER_MIN_VOLUME || vol > LISA_PLAYER_MAX_VOLUME) {
		LISA_PLY_LOGE(TAG, "vol %d is invalid", vol);
		return PLAYER_ERR;
	}

	lisa_player_t *handle = (lisa_player_t *)h;
	return lisa_track_set_vol(handle->m_track, vol);
}

PlayerErr lisa_player_pre_close(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player pre close ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "pre_close");

	URLContext *ctx = handle->m_url_ctx;
	PLAYER_CODE_ARG_CHECK(ctx, "url context", PLAYER_INVALID_CTX);

	int ret = PLAYER_OK;
	if (ctx->prot->url_pre_close) {
		ret = ctx->prot->url_pre_close(ctx);
	}
	if (ret != PLAYER_OK) {
		LISA_PLY_LOGW(TAG, "player pre close exception %d", ret);
	}
	return ret;
}

PlayerErr lisa_player_throw_begin_data(PLAYER_HANDLE h, int throw_time_ms)
{
	PLAYER_CODE_HANDLE_CHECK(h, "throw data");
	lisa_player_t *handle = (lisa_player_t *)h;
	handle->m_throw_time = throw_time_ms;
	return PLAYER_OK;
}

PlayerErr lisa_player_throw_low_energy(PLAYER_HANDLE h, int max_ms)
{
	PLAYER_CODE_HANDLE_CHECK(h, "throw data");
	lisa_player_t *handle = (lisa_player_t *)h;
	lisa_track_set_max_throw_size(handle->m_track, max_ms);
	return PLAYER_OK;
}

PlayerErr lisa_player_hook_data(PLAYER_HANDLE h, flow_data_hook hook, int type)
{
	if (type != PLAYER_HOOK_DEMUX && type != PLAYER_HOOK_DECODE) {
		LISA_PLY_LOGW(TAG, "not support hook type %d", type);
		return PLAYER_ERR;
	}

	PLAYER_CODE_HANDLE_CHECK(h, "set decode data hook");

	lisa_player_t *handle = (lisa_player_t *)h;
	handle->m_app_data_hook = hook;
	handle->m_app_hook_type = type;
	return PLAYER_OK;
}

int _flow_evt_cb(flow_type t, flow_evt evt, int arg1, void *arg)
{
	lisa_player_t *handle = (lisa_player_t *)arg;
	if (evt == FLOW_EVT_AUDIO_PROGRESS || evt == FLOW_EVT_AUDIO_PROGRESS_SEEK ||
		evt == FLOW_EVT_AUDIO_PROGRESS_COMPLETE) {
		_player_enqueue_progress(handle, (uint32_t)arg1,
				evt == FLOW_EVT_AUDIO_PROGRESS_COMPLETE,
				evt == FLOW_EVT_AUDIO_PROGRESS_SEEK);
		return 0;
	}

	player_flow_msg_t *flow_msg = (player_flow_msg_t *)lisa_mem_alloc(sizeof(player_flow_msg_t));
	if (!flow_msg) {
		LISA_PLY_LOGE(TAG, "alloc flow msg fail");
		return -1;
	}
	flow_msg->type = t;
	flow_msg->evt = evt;
	flow_msg->arg1 = arg1;
	flow_msg->arg = arg;
	int ret = PLAYER_PUSH_MSG_WITH_T_A2(handle, PLAYER_MSG_FLOW_EVT, 0, flow_msg);
	if (ret != LISA_OK) {
		LISA_PLY_LOGE(TAG, "push flow msg to queue fail");
		lisa_mem_free(flow_msg);
		return -1;
	}
	return 0;
}

static int _probe_audio_format(const uint8_t *buf, int read_len)
{
#ifdef _LISA_PLAYER_AMR_ENABLE_
	int amr_format = probe_amr(buf, read_len);
	if (amr_format == AVCodec_AMR_NB) {
		return amr_format;
	}
#endif
	if (probe_wav(buf, read_len) == 0) {
		return AVCodec_WAV;
#ifdef _LISA_PLAYER_AAC_ENABLE_
	} else if (probe_m4a(buf, read_len) == 0) {
		return AVCodec_M4A_AAC;
	} else if (probe_aac(buf, read_len) == 0) {
		return AVCodec_AAC;
#endif
#ifdef _LISA_PLAYER_HLS_ENABLE_
	} else if (probe_hls(buf, read_len) == 0) {
		return AVCodec_HLS;
#endif
	} else if (probe_mp3(buf, read_len) == 0) {
		return AVCodec_MP3;
#ifdef _LISA_PLAYER_TS_ENABLE_
	} else if (probe_ts(buf, read_len) == 0) {
		return AVCodec_TS;
#endif
#ifdef _LISA_PLAYER_OGG_ENABLE_
	} else if (probe_ogg(buf, read_len) == 0) {
		return AVCodec_OGG;
#endif
	}
	return -1;
}

/** 资源预加载 */
PlayerErr _player_prepare(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player prepare ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "prepare");

	URLContext *ctx = handle->m_url_ctx;
	PLAYER_CODE_ARG_CHECK(ctx, "url context", PLAYER_INVALID_CTX);

	int ret = PLAYER_ERR;
	unsigned char *buf = NULL;
	int read_len = 0;
	int probe_fmt = -1;
	if (probe_pcm((const uint8_t *)ctx->filename, strlen(ctx->filename)) == 0) {
		ret = ctx->prot->url_open(ctx, ctx->filename, O_RDONLY);

		lisa_mutex_lock((lisa_mutex_t *)(handle->m_lock), LISA_OS_WAIT_FOREVER);
		// 标记流数据已打开
		handle->m_stream_opened = true;
		if (handle->m_stream_prot_created) {
			lisa_semaphore_give((lisa_semaphore_t *)(handle->m_stream_prot_sem));
		}
		lisa_mutex_unlock((lisa_mutex_t *)(handle->m_lock));
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "open pcm probe url fail %d", ret);
			return PLAYER_ERR;
		}

		probe_fmt = AVCodec_PCM;
	} else {
		buf = lisa_mem_alloc(LISA_PLAYER_PROBE_BUF_SIZE);
		if (!buf) {
			LISA_PLY_LOGE(TAG, "malloc probe buf fail");
			return PLAYER_NO_MEMORY;
		}

		ret = ctx->prot->url_open(ctx, ctx->filename, O_RDONLY);
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "open probe url fail %d", ret);
			lisa_mem_free(buf);
			return PLAYER_ERR;
		}

		int min_probe_len = LISA_PLAYER_PROBE_MIN_BUF_SIZE;
		if (min_probe_len > LISA_PLAYER_PROBE_BUF_SIZE) {
			min_probe_len = LISA_PLAYER_PROBE_BUF_SIZE;
		}
		read_len = 0;
		while (read_len < min_probe_len) {
			int n = ctx->prot->url_read(ctx, buf + read_len,
					min_probe_len - read_len);
			if (n <= 0) {
				if (read_len == 0) {
					read_len = n;
				}
				break;
			}
			read_len += n;
		}
		if (read_len > 0) {
			probe_fmt = _probe_audio_format((const uint8_t *)buf, read_len);
			if (probe_fmt < 0 && read_len == min_probe_len &&
				min_probe_len < LISA_PLAYER_PROBE_BUF_SIZE) {
				while (read_len < LISA_PLAYER_PROBE_BUF_SIZE) {
					int n = ctx->prot->url_read(ctx, buf + read_len,
							LISA_PLAYER_PROBE_BUF_SIZE - read_len);
					if (n <= 0) {
						break;
					}
					read_len += n;
				}
				probe_fmt = _probe_audio_format((const uint8_t *)buf, read_len);
			}
			if (probe_fmt < 0) {  // 未侦测到格式
				LISA_PLY_LOGE(TAG, "not find support format");
				lisa_mem_free(buf);
				return PLAYER_ERR;
			}
			// 释放Buffer
			lisa_mem_free(buf);
		} else {
			// 侦测格式错误时退出
			LISA_PLY_LOGE(TAG, "probe error");
			lisa_mem_free(buf);
			return PLAYER_ERR;
		}

		// 关闭数据
		LISA_PLY_LOGI(TAG, "probe end, reseek data");
		ret = ctx->prot->url_seek(ctx, 0, SEEK_SET);
		if (ret < 0) {
			// Seek出错关闭且退出
			LISA_PLY_LOGE(TAG, "probe reseek error, close url");
			ctx->prot->url_close(ctx);

			ret = ctx->prot->url_open(ctx, ctx->filename, O_RDONLY);
			// lisa_mem_free(buf);
			if (ret != 0) {
				LISA_PLY_LOGE(TAG, "probe open again error");
				return PLAYER_ERR;
			}
		}
	}

	handle->m_prob_fmt = probe_fmt;
	LISA_PLY_LOGI(TAG, "probe format %d", handle->m_prob_fmt);

	// 初始化Demux模块
	if (handle->m_demux_task_mem) {
		memset(handle->m_demux_task_mem, 0, DEMUX_DATA_TD_STACK_SIZE);
	}
	if (handle->m_demux_quebuf_mem) {
		memset(handle->m_demux_quebuf_mem, 0, handle->m_demux_quebuf_size);
	}
	handle->m_demux = lisa_demux_create(ctx, handle->m_prob_fmt, _flow_evt_cb,
			handle->m_demux_quebuf_mem, handle->m_demux_quebuf_size, handle->m_demux_task_mem, h);
	if (!handle->m_demux) {
		LISA_PLY_LOGE(TAG, "create demux fail");
		goto PLAYER_PREPARE_END;
	}
	// 初始化Decode模块
	if (handle->m_decode_task_mem) {
		memset(handle->m_decode_task_mem, 0, DECODE_DATA_TD_STACK_SIZE);
	}
	if (handle->m_decode_quebuf_mem) {
		memset(handle->m_decode_quebuf_mem, 0, DECODE_DATA_QUE_SIZE);
	}
	handle->m_decode = lisa_decode_create(ctx, handle->m_demux, handle->m_prob_fmt,
			handle->m_throw_time, handle->m_decode_prepared_count, handle->m_track,
			_flow_evt_cb, handle->m_decode_quebuf_mem, handle->m_decode_task_mem,
			handle->m_decode_getbuf_mem ? &handle->m_decode_getbuf_mem : NULL,
			handle->m_decode_getbuf_mem ? &handle->m_decode_getbuf_size : NULL, h);
	if (!handle->m_decode) {
		LISA_PLY_LOGE(TAG, "create decode fail");
		goto PLAYER_PREPARE_ERR_DECODE;
	}
	// 初始化Play模块
	if (handle->m_play_task_mem) {
		memset(handle->m_play_task_mem, 0, PLAY_DATA_TD_STACK_SIZE);
	}
	handle->m_play = lisa_play_create(
			handle->m_decode, handle->m_prob_fmt, handle->m_track, _flow_evt_cb, handle->m_play_task_mem, h);
	if (!handle->m_decode) {
		LISA_PLY_LOGE(TAG, "create play fail");
		goto PLAYER_PREPARE_ERR_PLAY;
	}
	lisa_play_set_progress_interval(handle->m_play,
			__atomic_load_n(&handle->m_progress_interval_ms, __ATOMIC_ACQUIRE));
	lisa_play_set_progress_context(handle->m_play, 0, 0);

	if (handle->m_app_data_hook != NULL) {
		switch(handle->m_app_hook_type) {
			case PLAYER_HOOK_DEMUX: {
				flow_base_t demux_base = handle->m_demux->base;
				demux_base.vt.data_func.set_app_data_hook(&demux_base, handle->m_app_data_hook);
			} break;
			case PLAYER_HOOK_DECODE: {
				flow_base_t decode_base = handle->m_decode->base;
				decode_base.vt.data_func.set_app_data_hook(&decode_base, handle->m_app_data_hook);
			} break;
			default: break;
		}
	}

	ret = PLAYER_OK;
	goto PLAYER_PREPARE_END;

PLAYER_PREPARE_ERR_PLAY:
	if (handle->m_decode) lisa_decode_destory(handle->m_decode);
PLAYER_PREPARE_ERR_DECODE:
	if (handle->m_demux) lisa_demux_destory(handle->m_demux);
PLAYER_PREPARE_END:
	return ret;
}

/** 资源播放 */
PlayerErr _player_play(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player play ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "play");

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	flow_base_t decode_base = handle->m_decode->base;
	int ret = decode_base.vt.ctrl_func.start(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "start decode fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	flow_base_t play_base = handle->m_play->base;
	ret = play_base.vt.ctrl_func.start(&play_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "start play fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	return PLAYER_OK;
}

/** 资源暂停 */
PlayerErr _player_pause(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player pause ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "pause");

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	int ret = -1;
	flow_base_t demux_base = handle->m_demux->base;
	flow_base_t decode_base = handle->m_decode->base;
	flow_base_t play_base = handle->m_play->base;

	ret = lisa_demux_data_interrupt(handle->m_demux, false);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "interrupt demux data fail");
		return PLAYER_OP_FAIL;
	}

	if (demux_base.vt.data_func.data_full(&demux_base) == 0) {
		ret = lisa_demux_continue(handle->m_demux);
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "continue demux fail");
			return PLAYER_OP_FAIL;
		}
	}

	ret = play_base.vt.ctrl_func.pause(&play_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "pause play fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	/*
	 * play_base.vt.ctrl_func.pause() 是异步置位，play 线程随后会进入
	 * play_proc_hook(FLOW_CTL_PAUSE) 执行 play_discard_pending_pcm("pause")、
	 * audio_play_flush_for_stop() 并归还 Track 所有权。
	 * 此处不能再并发调用 lisa_track_flush()，否则会与 play 线程竞态递增
	 * arcs_track generation，导致其中一方抢走唯一 flush_sem，另一方（play 线程）
	 * 死等 3000ms 超时并长时间占住 Track 阻塞后续唤醒提示音。
	 */

	ret = decode_base.vt.ctrl_func.pause(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "pause decode fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	ret = demux_base.vt.ctrl_func.pause(&demux_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "pause demux fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	return PLAYER_OK;
}

/** 资源恢复 */
PlayerErr _player_resume(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player resume ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "resume");

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	int ret = -1;
	flow_base_t demux_base = handle->m_demux->base;
	flow_base_t decode_base = handle->m_decode->base;
	flow_base_t play_base = handle->m_play->base;

	ret = demux_base.vt.ctrl_func.resume(&demux_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "resume demux fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	ret = decode_base.vt.ctrl_func.resume(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "resume decode fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	ret = play_base.vt.ctrl_func.resume(&play_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "resume play fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	return PLAYER_OK;
}

/** 资源停止 */
PlayerErr _player_stop(PLAYER_HANDLE h)
{
	LISA_PLY_LOGI(TAG, "player stop ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "stop");

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	int ret = -1;
	flow_base_t demux_base = handle->m_demux->base;
	flow_base_t decode_base = handle->m_decode->base;
	flow_base_t play_base = handle->m_play->base;

	URLContext *ctx = handle->m_url_ctx;

	if (ctx && ctx->prot && ctx->prot->hook.stop) {
		ctx->prot->hook.stop(handle->m_url_ctx);
	}

	ret = lisa_demux_data_interrupt(handle->m_demux, true);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "interrupt demux data fail");
		return PLAYER_OP_FAIL;
	}

	ret = lisa_decode_stop_decode(handle->m_decode);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "stop decode data fail");
		return PLAYER_OP_FAIL;
	}

	// 先清空队列
	// 防止demux满, continue送不进去
	demux_base.vt.data_func.clear_data(&demux_base);
	// 送一个continue数据进入流程中
	ret = lisa_demux_continue(handle->m_demux);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "continue demux fail");
		return PLAYER_OP_FAIL;
	}

	ret = play_base.vt.ctrl_func.stop(&play_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "stop play fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	ret = decode_base.vt.ctrl_func.stop(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "stop decode fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	ret = demux_base.vt.ctrl_func.stop(&demux_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "stop demux fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	LISA_PLY_LOGI(TAG, "player stop end");
	return PLAYER_OK;
}

/** 播放器重置 */
PlayerErr _player_reset(PLAYER_HANDLE h, player_reset_type by)
{
	LISA_PLY_LOGI(TAG, "player reset by \"%s\" start", PRINT_RESET_T(by));

	PLAYER_CODE_HANDLE_CHECK(h, "reset");

	lisa_player_t *handle = (lisa_player_t *)h;
	URLContext *ctx = handle->m_url_ctx;

	lisa_mutex_lock((lisa_mutex_t *)(handle->m_lock), LISA_OS_WAIT_FOREVER);

	LISA_PLY_LOGD(TAG, "player ready reset by \"%s\"", PRINT_RESET_T(by));

	if (ctx && ctx->prot && ctx->prot->url_pre_close) {
		ctx->prot->url_pre_close(ctx);
	}

	if (handle->m_demux) {
		LISA_PLY_LOGD(TAG, "clear demux data");
		flow_base_t demux_base = handle->m_demux->base;
		// 清空 demux 队列
		demux_base.vt.data_func.clear_data(&demux_base);
		demux_base.vt.data_func.reset_flag(&demux_base);
	}

	if (handle->m_decode) {
		LISA_PLY_LOGD(TAG, "clear decode data");
		flow_base_t decode_base = handle->m_decode->base;
		// 清空 decode 队列
		decode_base.vt.data_func.clear_data(&decode_base);
		decode_base.vt.data_func.reset_flag(&decode_base);
	}

	if (handle->m_play) {
		LISA_PLY_LOGD(TAG, "clear play data");
		flow_base_t play_base = handle->m_play->base;
		// 清空 play 队列
		play_base.vt.data_func.clear_data(&play_base);
		play_base.vt.data_func.reset_flag(&play_base);
	}

	// 送 Exit 消息到队列中
	if (handle->m_demux) {
		// 清空 demux 队列
		flow_base_t demux_base = handle->m_demux->base;
		demux_base.vt.data_func.clear_data(&demux_base);
		LISA_PLY_LOGD(TAG, "put exit data to demux buf");
		lisa_demux_exit_data_link(handle->m_demux);
	}

	// Fix: 系统调用时序导致 Play 线程无法退出
	// 		> Demux 模块获取数据出错
	//			>> 送 Exit Msg 消息到 Demux 队列 (后续 Decode 线程会从 Demux 队列获取到该消息)
	//			>> 退出 Demux 线程
	//			exception:
	// 				此处 Demux 线程先退出, 紧接着 Decode 线程也退出了
	//		> Player 主消息线程收到错误回调
	//			>> Reset 各模块
	// 				>>> 清空 Demux/Decode/Play 队列
	//					此时 Play 线程没调度到, Decode 队列存有的 Exit Msg 无法被 Play 线程拿到
	//					此处又清空了各模块的队列
	//				>>> 送一个 Exit Msg到 Demux 队列
	//					此时 Demux/Decode 线程已经退出, 该消息无法流转下去了
	//				>>> 逆初始化 Play 模块
	//					此处需要退出 Play 线程
	//			exception:
	//				此时 Demux/Decode 线程已经退出了, Exit Msg 无法流转到 Play 线程, 因此 Play 线程无法退出
	// Solve: 此处送一个退出消息到 Decode 队列, 则 Play 线程肯定能获取到退出消息来退出 Play 线程

	if (handle->m_decode) {
		// 送 Exit 消息到 Decode 队列中, 确保 Play 线程肯定能收到退出消息
		LISA_PLY_LOGD(TAG, "put exit data to decode buf");
		lisa_decode_exit_data_link(handle->m_decode);
	}

	if (handle->m_decode) {
		LISA_PLY_LOGD(TAG, "continue decode thread");
		flow_base_t decode_base = handle->m_decode->base;
		decode_base.vt.ctrl_func.continuee(&decode_base);
	}

	LISA_PLY_LOGD(TAG, "ready destory all module");
	//////// 恢复Play模块   ////////
	if (handle->m_play) {
		lisa_play_destory_ex(handle->m_play, by == PLAYER_RESET_BY_USR);
		handle->m_play = NULL;
	}
	//////// 恢复Decode模块 ////////
	if (handle->m_decode) {
		lisa_decode_destory(handle->m_decode);
		handle->m_decode = NULL;
	}
	//////// 恢复Demux模块  ////////
	if (handle->m_demux) {
		lisa_demux_destory(handle->m_demux);
		handle->m_demux = NULL;
	}

	//////// 恢复上下文 ////////
	if (handle->m_url_ctx) {
		// if (handle->m_prob_fmt != AVCodec_PCM) {
			// Note: URL Close
			int ret = handle->m_url_ctx->prot->url_close(handle->m_url_ctx);
			if (ret != 0) {
				LISA_PLY_LOGE(TAG, "url context close fail %d", ret);
			}
		// }
		destoryURLContext(handle->m_url_ctx);
		handle->m_url_ctx = NULL;
	}
	/* 旧工作线程已全部退出，不会再产生 FLOW/PROGRESS。必须在发布 NONE
	 * 和唤醒 reset 等待者前清理其残留消息，防止旧 seek 完成事件进入新请求。 */
	_player_discard_stale_messages(handle);
	// 恢复探测格式
	handle->m_prob_fmt = -1;
	// 恢复播放器状态
	handle->m_player_state = PLAYER_ST_NONE;
	// 非Seek状态
	_player_set_seeking(handle, false);
	// 恢复流打开状态
	handle->m_stream_opened = false;

	lisa_mutex_unlock((lisa_mutex_t *)handle->m_lock);
	LISA_PLY_LOGI(TAG, "player reset by \"%s\" end", PRINT_RESET_T(by));
	return PLAYER_OK;
}

/** 资源Seek */
PlayerErr _player_seek(PLAYER_HANDLE h, int seek_ms)
{
	LISA_PLY_LOGI(TAG, "player seek start ...");

	lisa_player_t *handle = (lisa_player_t *)h;
	PLAYER_CODE_HANDLE_CHECK(handle, "stop");

	PLAYER_CODE_ARG_CHECK(handle->m_demux, "demux", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_decode, "decode", PLAYER_ERR);
	PLAYER_CODE_ARG_CHECK(handle->m_play, "play", PLAYER_ERR);

	int ret = -1;
	flow_base_t demux_base = handle->m_demux->base;
	flow_base_t decode_base = handle->m_decode->base;
	flow_base_t play_base = handle->m_play->base;

	LISA_PLY_LOGI(TAG, "player seek player status : %d", handle->m_player_state);

	if (lisa_demux_drop_data_for_seek(handle->m_demux) != 0) {
		LISA_PLY_LOGE(TAG, "enable demux seek data gate fail");
		return PLAYER_OP_FAIL;
	}
	if (handle->m_url_ctx && handle->m_url_ctx->prot &&
		handle->m_url_ctx->prot->url_pre_close) {
		/* Cancel the old-position read before waiting for the demux thread
		 * to run the target Range seek. */
		(void)handle->m_url_ctx->prot->url_pre_close(handle->m_url_ctx);
	}

	// 先打断 Demux，避免 clear 后旧输入再次进入队列
	LISA_PLY_LOGI(TAG, "player seek step: interrupt demux data");
	ret = lisa_demux_data_interrupt(handle->m_demux, false);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "interrupt demux data fail");
		return PLAYER_OP_FAIL;
	}

	// 清除Demux数据
	LISA_PLY_LOGI(TAG, "player seek step: clear demux data");
	ret = demux_base.vt.data_func.clear_data(&demux_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "demux flow: clear fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	// if (handle->m_player_state != PLAYER_ST_PAUSED && handle->m_player_state != PLAYER_ST_PREPARED) {
	// 	// 暂停Demux
	// 	LISA_PLY_LOGI(TAG, "player seek step: pause demux");
	// 	ret = demux_base.vt.ctrl_func.pause(&demux_base);
	// 	if (ret != 0) {
	// 		LISA_PLY_LOGE(TAG, "demux flow: pause fail");
	// 		return PLAYER_OP_FAIL;
	// 	}
	// }

	// 清除Decode数据
	LISA_PLY_LOGI(TAG, "player seek step: clear decode data");
	ret = decode_base.vt.data_func.clear_data(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "decode flow: clear fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	// 清除Play数据
	LISA_PLY_LOGI(TAG, "player seek step: clear play data");
	ret = play_base.vt.data_func.clear_data(&play_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "play flow: clear fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	/* Reset codec-owned state on the decode thread before post-seek data is
	 * consumed.  MP3 keeps compressed tail bytes and a cross-frame bit
	 * reservoir, neither of which may survive a discontinuous seek. */
	LISA_PLY_LOGI(TAG, "player seek step: reset decode state");
	ret = lisa_decode_reset_for_seek(handle->m_decode, (uint32_t)seek_ms);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "decode flow: seek reset fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	/* A decode already in flight when Seek started may have queued one final
	 * old PCM block before handling the reset request. */
	ret = decode_base.vt.data_func.clear_data(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "decode flow: post-reset clear fail %d", ret);
		lisa_decode_resume_after_seek(handle->m_decode);
		return PLAYER_OP_FAIL;
	}

	LISA_PLY_LOGI(TAG, "player seek step: flush track data");
	ret = lisa_track_flush(handle->m_track, handle->m_play->m_track_id);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "track flush fail %d", ret);
		lisa_decode_resume_after_seek(handle->m_decode);
		return PLAYER_OP_FAIL;
	}

	// Seek Demux
	LISA_PLY_LOGI(TAG, "player seek step: seek demux");
	ret = demux_base.vt.ctrl_func.seek(&demux_base, seek_ms);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "demux flow: seek fail %d", ret);
		lisa_decode_resume_after_seek(handle->m_decode);
		return PLAYER_OP_FAIL;
	}
	ret = lisa_decode_resume_after_seek(handle->m_decode);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "decode flow: resume after seek fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	// 唤醒可能已经暂停的Demux/Decode线程
	// 发生场景:
	//  1. Demux读到资源末尾后置完成标记并暂停线程(此时Play还在播放缓存的数据)
	//  2. Decode取到Demux的结束标记后同样置完成标记并暂停线程
	//  3. 此时Seek仅仅是标记need_seek, 若不唤醒线程则Seek请求无人执行,
	//     Demux不会回调Seek Complete, 播放器会一直停留在Seek状态,
	//     后续Seek/Pause/Stop全部被拒绝
	// 注: flow start对处于播放态的模块只标记need_start, 可重复调用
	LISA_PLY_LOGI(TAG, "player seek step: wakeup demux and decode");
	lisa_decode_reset_complete(handle->m_decode);
	ret = demux_base.vt.ctrl_func.start(&demux_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "demux flow: start fail %d", ret);
		return PLAYER_OP_FAIL;
	}
	ret = decode_base.vt.ctrl_func.start(&decode_base);
	if (ret != 0) {
		LISA_PLY_LOGE(TAG, "decode flow: start fail %d", ret);
		return PLAYER_OP_FAIL;
	}

	lisa_play_clear_data(handle->m_play);
	// 进度基准使用本次Seek的目标位置: Demux记录的Seek位置要等Demux线程真正执行完
	// Seek才更新, 此处取Demux的值会拿到上一次的位置, 导致Seek期间上报的进度回退
	lisa_play_set_progress_context(handle->m_play, seek_ms,
			lisa_demux_get_duration(handle->m_demux));
	LISA_PLY_LOGI(TAG, "player seek end");
	return PLAYER_OK;
}

/** 播放器错误 */
void _player_error(lisa_player_t *handle, int err_code)
{
	handle->m_player_state = PLAYER_ST_ERROR;
	// 内部reset
	_player_reset(handle, PLAYER_RESET_BY_PLAY_ERROR);
	// 外部调用reset恢复
	PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_ERROR, err_code, 0);
}

#define PRINT_MOD_STR(mod)                      \
	(((mod) == FLOW_DEMUX)           ? "demux"  \
			: ((mod) == FLOW_DECODE) ? "decode" \
			: ((mod) == FLOW_PLAY)   ? "play"   \
									 : "other")
/** 处理模块消息 */
int _handle_flow_evt(flow_type t, flow_evt evt, int arg1, void *arg)
{
	lisa_player_t *handle = (lisa_player_t *)arg;
	LISA_PLY_LOGI(TAG, "handle %d flow evt %d, arg1 %d", t, evt, arg1);

	if (evt == FLOW_EVT_AUDIO_ERR) {
		LISA_PLY_LOGE(TAG, "%s module error %d", PRINT_MOD_STR(t), arg1);
		// 错误统一处理
		_player_error(handle, arg1);
		return 0;
	}

	if (handle->m_player_state == PLAYER_ST_NONE) {
		if (t != FLOW_DECODE && evt != FLOW_EVT_AUDIO_START) {
			LISA_PLY_LOGW(TAG, "ignore %d flow evt %d, arg1 %d when state none", t, evt, arg1);
			return 0;
		}
	}

	switch (t) {
		case FLOW_DEMUX: {
			if (evt == FLOW_EVT_AUDIO_END) {
				// 此处相当于Nearly Complete
				PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_NEARLY_COMPLETE, 0, 0);
			} else if (evt == FLOW_EVT_AUDIO_SEEK_COMPLETE) {
				// Seek Complete
				_player_set_seeking(handle, false);
				lisa_play_set_progress_context(handle->m_play,
						lisa_demux_get_seek(handle->m_demux),
						lisa_demux_get_duration(handle->m_demux));
				PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_SEEK_COMPLETE, arg1, 0);
				lisa_play_report_seek_progress(handle->m_play);
				if (handle->m_player_state == PLAYER_ST_PLAYING) {
					lisa_play_set_progress_active(handle->m_play, true);
				}
			}
		} break;
		case FLOW_DECODE: {
			if (evt == FLOW_EVT_AUDIO_START) {
				lisa_play_wait_thread_start(handle->m_play);
				lisa_play_set_progress_context(handle->m_play,
						lisa_demux_get_seek(handle->m_demux),
						lisa_demux_get_duration(handle->m_demux));
				// 此处相当于Prepared
				handle->m_player_state = PLAYER_ST_PREPARED;
				PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_PREPARED, 0, 0);
			} else if (evt == FLOW_EVT_AUDIO_END) {
				// nothing
			}
		} break;
		case FLOW_PLAY: {
			if (evt == FLOW_EVT_AUDIO_END) {  // 此处相当于Complete
				// 恢复如初
				_player_reset(handle, PLAYER_RESET_BY_PLAY_COMPLETE);
				// 置状态为None
				handle->m_player_state = PLAYER_ST_PLAYBACK_COMPLETE;
				// 回调播放完成
				PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_PLAYBACK_COMPLETE, 0, 0);
				mempool_usage();
			} else if (evt == FLOW_EVT_AUDIO_START) {
				// 回调播放中
				_player_notify_playing(handle);
			} else if (evt == FLOW_EVT_PLAY_ERROR) {
				PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_ERROR, arg1, 0);
			}
		} break;
	}
	return 0;
}

void _player_td_func(void *arg)
{
	LISA_PLY_LOGI(TAG, "player msg thread in");
	lisa_player_t *handle = (lisa_player_t *)arg;

	player_msg_t msg;
	lisa_err_t ret = 0;
	PlayerErr err_code = PLAYER_OK;

	while (handle->m_run) {
		ret = lisa_queue_pop(
				(lisa_queue_t *)handle->m_que, &msg, sizeof(player_msg_t), LISA_OS_WAIT_FOREVER);
		if (ret != LISA_OK) {
			// LISA_PLY_LOGW(TAG, "pop player msg fail %d", ret);
			continue;
		}

		if (msg.type == PLAYER_MSG_EXIT) {
			LISA_PLY_LOGW(TAG, "exit player thread");
			break;
		}

		LISA_PLY_LOGD(TAG, "handle %d msg start", msg.type);
		switch (msg.type) {
			case PLAYER_MSG_PREPARE: {
				err_code = _player_prepare(handle);
				if (err_code == PLAYER_OK) {  // 此处不作为Prepared标记
				} else {
					_player_error(handle, err_code);
				}
			} break;
			case PLAYER_MSG_PLAY: {
				err_code = _player_play(handle);
				if (err_code == PLAYER_OK) {
					handle->m_player_state = PLAYER_ST_PLAYING;
					_player_notify_playing(handle);
				} else {
					_player_error(handle, err_code);
				}
			} break;
			case PLAYER_MSG_PAUSE: {
				err_code = _player_pause(handle);
				if (err_code == PLAYER_OK) {
					handle->m_player_state = PLAYER_ST_PAUSED;
					lisa_play_set_progress_active(handle->m_play, false);
					PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_PAUSED, 0, 0);
				} else {
					_player_error(handle, err_code);
				}
			} break;
			case PLAYER_MSG_REUSME: {
				err_code = _player_resume(handle);
				if (err_code == PLAYER_OK) {
					handle->m_player_state = PLAYER_ST_PLAYING;
					_player_notify_playing(handle);
				} else {
					_player_error(handle, err_code);
				}
				lisa_semaphore_give((lisa_semaphore_t *)(handle->m_resume_sem));
			} break;
			case PLAYER_MSG_STOP: {
				err_code = PLAYER_OK;
				if (handle->m_player_state == PLAYER_ST_NONE) {
					LISA_PLY_LOGW(TAG, "player already none");
				} else if (handle->m_player_state == PLAYER_ST_PLAYBACK_COMPLETE) {
					LISA_PLY_LOGW(TAG, "player has playback completed");
				} else {
					err_code = _player_stop(handle);
					if (err_code == PLAYER_OK) {
						handle->m_player_state = PLAYER_ST_STOPED;
						lisa_play_set_progress_active(handle->m_play, false);
						/* 在资源所属线程完成收尾，再发出 STOPPED 和同步完成通知，
						 * 确保调用方此后启动视频时旧资源已释放。释放后保留 NONE
						 * 状态，避免重复 STOP 操作已销毁的模块。 */
						if (handle->m_release_on_stop) {
							_player_reset(handle, PLAYER_RESET_BY_STOP);
						}
						PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_STOPED, 0, 0);
					} else {
						_player_error(handle, err_code);
					}
				}
				lisa_semaphore_give((lisa_semaphore_t *)(handle->m_stop_sem));
			} break;
			case PLAYER_MSG_SEEK: {
				/* 请求已通过接口校验并成功入队，先完成输出侧切换，再清理解码链路。 */
				handle->m_active_seek_request_id = msg.seek_request_id;
				if (msg.before_seek != NULL) {
					msg.before_seek();
				}
				// 开始Seek
				lisa_play_set_progress_active(handle->m_play, false);
				PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_SEEKING,
						(int)msg.seek_request_id, 0);
				lisa_demux_set_seek_request_id(handle->m_demux,
						msg.seek_request_id);
				// Seeking
				err_code = _player_seek(handle, msg.arg1);
				if (err_code == PLAYER_OK) {
					// 由Demux模块发送Seek Complete
					// PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_SEEK_COMPLETE, 0, 0);
				} else {
					_player_set_seeking(handle, false);
					_player_error(handle, err_code);
				}
			} break;
			case PLAYER_MSG_RESET: {
				// Reset
				lisa_player_t *handle = (lisa_player_t *)(msg.arg2);
				_player_reset(handle, msg.arg1);
				handle->m_player_state = PLAYER_ST_NONE;
				lisa_semaphore_give((lisa_semaphore_t *)(handle->m_reset_sem));
			} break;
			case PLAYER_MSG_FLOW_EVT: {
				// TODO 释放时间片, lisa_thread里无法释放时间片
				// lisa_thread_yield();
				lisa_thread_mdelay(10);
				if (msg.arg2) {
					player_flow_msg_t *flow_msg = (player_flow_msg_t *)msg.arg2;
					_handle_flow_evt(flow_msg->type, flow_msg->evt, flow_msg->arg1, flow_msg->arg);

					// 释放第二个参数内存
					lisa_mem_free(msg.arg2);
				}
			} break;
			case PLAYER_MSG_PROGRESS: {
				lisa_mutex_lock((lisa_mutex_t *)handle->m_progress_msg_lock,
						LISA_OS_WAIT_FOREVER);
				uint32_t position_ms = handle->m_progress_position_ms;
				bool allow_paused = handle->m_progress_allow_paused;
				handle->m_progress_allow_paused = false;
				handle->m_progress_msg_pending = false;
				lisa_mutex_unlock((lisa_mutex_t *)handle->m_progress_msg_lock);
				bool state_allows_progress = handle->m_player_state == PLAYER_ST_PLAYING ||
						(allow_paused && handle->m_player_state == PLAYER_ST_PAUSED);
				bool progress_enabled = __atomic_load_n(
						&handle->m_progress_interval_ms, __ATOMIC_ACQUIRE) > 0;
				if (progress_enabled && state_allows_progress &&
					!_player_is_seeking(handle) && handle->m_play) {
					uint32_t duration_ms = lisa_play_get_progress_duration(handle->m_play);
					PLAYER_NOTIFY_EVT(handle, PLAYER_EVT_PROGRESS,
							position_ms > INT32_MAX ? INT32_MAX : (int)position_ms,
							duration_ms > INT32_MAX ? INT32_MAX : (int)duration_ms);
				}
			} break;
			default:
				break;
		}
		LISA_PLY_LOGD(TAG, "handle %d msg end", msg.type);
	}

	// 清除队列消息
	while (lisa_queue_pop((lisa_queue_t *)(handle->m_que), &msg, sizeof(player_msg_t), 0) ==
			LISA_OK) {
		// 如需释放资源, 在此处释放
	}

	// 通知外部可以销毁线程
	if (handle->m_sem) lisa_semaphore_give((lisa_semaphore_t *)handle->m_sem);
	LISA_PLY_LOGI(TAG, "player msg thread out");
#if !defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)
	lisa_thread_delete(handle->m_td);
#endif
}
