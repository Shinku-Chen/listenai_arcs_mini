#if (ONLY_OFFLINE == 0)
#include "http_retry.h"
#include "http_recv_control.h"
#include "lisa_mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lisa_thread.h"
#include "lisa_mutex.h"
#include "lisa_semaphore.h"
#include "lisa_time.h"
#include "player_log.h"

#define TAG "http_retry"

#ifndef HTTP_RETRY_REOPEN_MAX_COUNT
#define HTTP_RETRY_REOPEN_MAX_COUNT 30
#endif

#ifndef HTTP_RETRY_REOPEN_INTERVAL_MS
#define HTTP_RETRY_REOPEN_INTERVAL_MS 500
#endif

#define HTTP_RETRY_CANCEL_POLL_MS 20U

#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_CACHE_SIZE
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_CACHE_SIZE (192U * 1024U)
#endif
#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE (16U * 1024U)
#endif
#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_LOW_SIZE
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_LOW_SIZE (32U * 1024U)
#endif
#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_HIGH_SIZE
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_HIGH_SIZE (144U * 1024U)
#endif
#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_START_SIZE
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_START_SIZE (64U * 1024U)
#endif
#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_THREAD_STACK_SIZE
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_THREAD_STACK_SIZE 8192U
#endif
#ifndef CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_THREAD_PRIORITY
#define CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_THREAD_PRIORITY 7U
#endif

#define HTTP_PREFETCH_WAIT_MS 100U
#define HTTP_PREFETCH_STREAM_READ_SIZE (4U * 1024U)
#ifndef HTTP_PREFETCH_STREAM_START_TIMEOUT_MS
#define HTTP_PREFETCH_STREAM_START_TIMEOUT_MS 600U
#endif
#ifndef HTTP_PREFETCH_REBUFFER_SIZE
#define HTTP_PREFETCH_REBUFFER_SIZE (4U * 1024U)
#endif
#ifndef HTTP_PREFETCH_REBUFFER_TIMEOUT_MS
#define HTTP_PREFETCH_REBUFFER_TIMEOUT_MS 800U
#endif
#ifndef HTTP_PREFETCH_REBUFFER_MIN_WRITTEN
#define HTTP_PREFETCH_REBUFFER_MIN_WRITTEN (2U * 1024U)
#endif
#define HTTP_PREFETCH_REOPEN_AFTER_FAILURES 2U
#define HTTP_SEEK_RETRY_MAX_COUNT 3U
#define HTTP_SEEK_RETRY_INTERVAL_MS 100U
#ifndef HTTP_PREFETCH_FAILURE_TIMEOUT_MS
#define HTTP_PREFETCH_FAILURE_TIMEOUT_MS 15000U
#endif
/* 非 seekable 流式源无法 Range 重连：首次 6s 读超时后再给 1 轮 6s 容忍（共 ~12s），
 * 既覆盖云端慢工具停顿，又避免假死连接干等 ~25s 才退出。 */
#ifndef HTTP_PREFETCH_STREAM_FAILURE_TIMEOUT_MS
#define HTTP_PREFETCH_STREAM_FAILURE_TIMEOUT_MS 6000U
#endif
#define HTTP_PREFETCH_RETRY_BACKOFF_MAX_MS 5000U

extern const URLProtocol ff_http_protocol;

#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
static uint32_t prefetch_cache_write(HttpContext *c, const uint8_t *src,
		uint32_t len)
{
	uint32_t free_len = c->prefetch_capacity - c->prefetch_len;
	uint32_t n = len < free_len ? len : free_len;
	uint32_t first = n;
	uint32_t until_wrap = c->prefetch_capacity - c->prefetch_write;
	if (first > until_wrap) first = until_wrap;
	memcpy(c->prefetch_buf + c->prefetch_write, src, first);
	if (n > first) memcpy(c->prefetch_buf, src + first, n - first);
	c->prefetch_write = (c->prefetch_write + n) % c->prefetch_capacity;
	c->prefetch_len += n;
	c->prefetch_write_pos += (int64_t)n;
	return n;
}

static uint32_t prefetch_cache_read(HttpContext *c, uint8_t *dst,
		uint32_t len)
{
	uint32_t n = len < c->prefetch_len ? len : c->prefetch_len;
	uint32_t first = n;
	uint32_t until_wrap = c->prefetch_capacity - c->prefetch_read;
	if (first > until_wrap) first = until_wrap;
	memcpy(dst, c->prefetch_buf + c->prefetch_read, first);
	if (n > first) memcpy(dst + first, c->prefetch_buf, n - first);
	c->prefetch_read = (c->prefetch_read + n) % c->prefetch_capacity;
	c->prefetch_len -= n;
	return n;
}

static void prefetch_signal(lisa_semaphore_t *sem)
{
	if (sem) (void)lisa_semaphore_give(sem);
}

static uint32_t prefetch_retry_delay_ms(uint32_t failures)
{
	uint32_t delay = HTTP_PREFETCH_WAIT_MS;

	if (delay == 0U) {
		delay = 100U;
	}
	while (failures > 1U && delay < HTTP_PREFETCH_RETRY_BACKOFF_MAX_MS) {
		delay = delay > HTTP_PREFETCH_RETRY_BACKOFF_MAX_MS / 2U ?
			HTTP_PREFETCH_RETRY_BACKOFF_MAX_MS : delay * 2U;
		failures--;
	}
	return delay;
}

/* 停止请求使用原子读，避免取消线程与收包线程之间出现重连窗口。 */
static bool prefetch_stop_requested(HttpContext *c)
{
	return __atomic_load_n(&c->prefetch_stop, __ATOMIC_ACQUIRE) != 0;
}

static bool prefetch_started(HttpContext *c)
{
	return __atomic_load_n(&c->prefetch_started, __ATOMIC_ACQUIRE) != 0;
}

static void prefetch_thread_entry(void *arg)
{
	HttpContext *c = (HttpContext *)arg;
	URLContext underlying = {0};
	uint32_t failures = 0;
	uint64_t starvation_start_ms = 0U;
	bool starvation_started = false;
	underlying.priv_data = c->context;

	for (;;) {
		uint32_t free_len;
		bool at_high_watermark;
		lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
		if (prefetch_stop_requested(c)) {
			lisa_mutex_unlock(c->prefetch_lock);
			break;
		}
		free_len = c->prefetch_capacity - c->prefetch_len;
		at_high_watermark = c->prefetch_high_size != 0U &&
			c->prefetch_len >= c->prefetch_high_size;
		lisa_mutex_unlock(c->prefetch_lock);

		/* 达到高水位后暂停生产，直到消费者释放空间，避免无界地填充缓存。 */
		if (at_high_watermark ||
			free_len < CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE) {
			(void)lisa_semaphore_take(c->prefetch_space_sem, HTTP_PREFETCH_WAIT_MS);
			continue;
		}

		uint32_t req = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE;
		if (c->context && c->context->filesize <= 0 &&
			req > HTTP_PREFETCH_STREAM_READ_SIZE) {
			req = HTTP_PREFETCH_STREAM_READ_SIZE;
		}
		if (req > free_len) req = free_len;
		int result = ff_http_protocol.url_read(&underlying,
				c->prefetch_read_buf, (int)req);
		if (result > 0) {
			uint32_t previous_failures = failures;
			lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
			if (!prefetch_stop_requested(c)) {
				(void)prefetch_cache_write(c, c->prefetch_read_buf,
						(uint32_t)result);
				/* 失败计数的所有写入都与消费者读取一样受同一把锁保护。 */
				c->prefetch_failure_count = 0;
			}
			lisa_mutex_unlock(c->prefetch_lock);
			if (previous_failures != 0U) {
				LISA_PLY_LOGI(TAG, "prefetch recovered after %u failures",
						(unsigned)previous_failures);
			}
			failures = 0;
			starvation_started = false;
			prefetch_signal(c->prefetch_data_sem);
			continue;
		}
		if (result == 0) {
			lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
			c->prefetch_eof = 1;
			lisa_mutex_unlock(c->prefetch_lock);
			prefetch_signal(c->prefetch_data_sem);
			break;
		}

		failures++;
		uint64_t now_ms = lisa_os_get_tick_ms();
		lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
		c->prefetch_failure_count = failures;
		if (c->prefetch_len == 0U) {
			if (!starvation_started) {
				starvation_start_ms = now_ms;
				starvation_started = true;
			}
		} else {
			starvation_started = false;
		}
		uint32_t failure_timeout_ms = (c->context && c->context->filesize <= 0) ?
			HTTP_PREFETCH_STREAM_FAILURE_TIMEOUT_MS : HTTP_PREFETCH_FAILURE_TIMEOUT_MS;
		bool terminal_failure = starvation_started &&
			now_ms >= starvation_start_ms &&
			now_ms - starvation_start_ms >= failure_timeout_ms;
		if (terminal_failure)
			c->prefetch_error = result;
		lisa_mutex_unlock(c->prefetch_lock);
		/* 一次连续故障只报首个事件；后续重试由 recv diag 汇总，避免刷屏。 */
		if (failures == 1U) {
			uint32_t depth;
			lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
			depth = c->prefetch_len;
			lisa_mutex_unlock(c->prefetch_lock);
			LISA_PLY_LOGW(TAG, "prefetch stalled ret=%d depth=%u",
					result, (unsigned)depth);
		}
		prefetch_signal(c->prefetch_data_sem);
		if (terminal_failure) {
			LISA_PLY_LOGE(TAG, "prefetch failed ret=%d after %u ms starvation",
				result, (unsigned)(now_ms - starvation_start_ms));
			break;
		}
		/*
		 * 前两次失败先保留现有连接并短暂等待，给 EAGAIN/EINTR 一类瞬态
		 * 错误恢复机会；连续失败后才从当前偏移重建 HTTP 连接。
		 */
		if (failures < HTTP_PREFETCH_REOPEN_AFTER_FAILURES) {
			lisa_thread_mdelay(prefetch_retry_delay_ms(failures));
		} else if (!prefetch_stop_requested(c) &&
			c->context->filesize > 0 && ff_http_protocol.url_open_retry) {
		RETRY_RECONNECT:
			long pos = ff_http_protocol.url_get_file_pos(&underlying);
			bool reconnect = false;
			bool reconnect_failed = false;
			lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
			if (!prefetch_stop_requested(c)) {
				/*
				 * 与 prefetch_stop() 共用这把锁完成状态切换：停止线程
				 * 看到 reconnecting=1 时只发取消请求，底层关闭由 worker
				 * 在 url_open_retry() 返回后串行执行。
				 */
				c->prefetch_reconnecting = 1U;
				reconnect = true;
			}
			lisa_mutex_unlock(c->prefetch_lock);
			/*
			 * url_open_retry() 可能重置底层取消状态，因此调用前后都必须
			 * 检查停止请求。若停止发生在重连期间，返回后立即再次取消并
			 * 关闭新连接，保证 worker 能走到 done 信号，close/seek 才能继续。
			 */
			if (reconnect && !prefetch_stop_requested(c)) {
				reconnect_failed = ff_http_protocol.url_open_retry(&underlying, pos) != 0;
			}
			lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
			c->prefetch_reconnecting = 0U;
			bool stopped = prefetch_stop_requested(c);
			lisa_mutex_unlock(c->prefetch_lock);
			if (stopped) {
				http_recv_request_cancel(&c->end_retry);
				if (ff_http_protocol.url_pre_close)
					ff_http_protocol.url_pre_close(&underlying);
				break;
			}
			/* url_open_retry() closes the old socket before connecting. Do not
			 * issue another read against its invalid descriptor after a failure. */
			if (reconnect_failed) {
				/* Reconnect failures do not reach the outer read path, so repeat
				 * the starvation check here to keep a permanent outage bounded. */
				uint64_t reconnect_now_ms = lisa_os_get_tick_ms();
				bool reconnect_terminal_failure = false;
				lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
				if (c->prefetch_len == 0U) {
					if (!starvation_started) {
						starvation_start_ms = reconnect_now_ms;
						starvation_started = true;
					}
				} else {
					starvation_started = false;
				}
				reconnect_terminal_failure = starvation_started &&
					reconnect_now_ms >= starvation_start_ms &&
					reconnect_now_ms - starvation_start_ms >=
					HTTP_PREFETCH_FAILURE_TIMEOUT_MS;
				if (reconnect_terminal_failure)
					c->prefetch_error = result;
				lisa_mutex_unlock(c->prefetch_lock);
				prefetch_signal(c->prefetch_data_sem);
				if (reconnect_terminal_failure) {
					LISA_PLY_LOGE(TAG,
						"prefetch reconnect failed ret=%d after %u ms starvation",
						result,
						(unsigned)(reconnect_now_ms - starvation_start_ms));
					break;
				}
				lisa_thread_mdelay(prefetch_retry_delay_ms(failures));
				goto RETRY_RECONNECT;
			}
		} else {
			lisa_thread_mdelay(prefetch_retry_delay_ms(failures));
		}
	}
	prefetch_signal(c->prefetch_data_sem);
	prefetch_signal(c->prefetch_space_sem);
	prefetch_signal(c->prefetch_done_sem);
}

static void prefetch_resources_free(HttpContext *c)
{
	if (c->prefetch_data_sem) lisa_semaphore_delete(c->prefetch_data_sem);
	if (c->prefetch_space_sem) lisa_semaphore_delete(c->prefetch_space_sem);
	if (c->prefetch_done_sem) lisa_semaphore_delete(c->prefetch_done_sem);
	if (c->prefetch_lock) lisa_mutex_delete(c->prefetch_lock);
	if (c->prefetch_read_buf) lisa_mem_free(c->prefetch_read_buf);
	if (c->prefetch_buf) lisa_mem_free(c->prefetch_buf);
	c->prefetch_data_sem = NULL;
	c->prefetch_space_sem = NULL;
	c->prefetch_done_sem = NULL;
	c->prefetch_lock = NULL;
	c->prefetch_read_buf = NULL;
	c->prefetch_buf = NULL;
}

static int prefetch_start(HttpContext *c, int64_t initial_pos, uint32_t start_size)
{
	c->prefetch_capacity = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_CACHE_SIZE;
	if (c->prefetch_capacity < CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE)
		c->prefetch_capacity = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE;
	c->prefetch_lock = lisa_mutex_create();
	c->prefetch_data_sem = lisa_semaphore_create(1);
	c->prefetch_space_sem = lisa_semaphore_create(1);
	c->prefetch_done_sem = lisa_semaphore_create(1);
	if (!c->prefetch_lock ||
		!c->prefetch_data_sem || !c->prefetch_space_sem || !c->prefetch_done_sem) {
		LISA_PLY_LOGW(TAG, "prefetch disabled: sync alloc failed");
		prefetch_resources_free(c);
		return -1;
	}
	/* 建链时只初始化轻量状态，大块音频缓存延迟到首次读取时申请。 */
	c->prefetch_buf = NULL;
	c->prefetch_read_buf = NULL;
	c->prefetch_thread = NULL;
	__atomic_store_n(&c->prefetch_disabled, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&c->prefetch_stop, 0, __ATOMIC_RELEASE);
	c->prefetch_reconnecting = 0U;
	c->prefetch_eof = 0;
	c->prefetch_error = 0;
	__atomic_store_n(&c->prefetch_started, 0, __ATOMIC_RELEASE);
	c->prefetch_buffering = 1;
	c->prefetch_start_size = start_size;
	if (c->prefetch_start_size > c->prefetch_capacity)
		c->prefetch_start_size = c->prefetch_capacity;
	c->prefetch_low_size = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_LOW_SIZE;
	if (c->prefetch_low_size >= c->prefetch_capacity)
		c->prefetch_low_size = c->prefetch_capacity / 4U;
	c->prefetch_high_size = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_HIGH_SIZE;
	if (c->prefetch_high_size > c->prefetch_capacity)
		c->prefetch_high_size = c->prefetch_capacity;
	if (c->prefetch_high_size <= c->prefetch_low_size)
		c->prefetch_high_size = c->prefetch_low_size +
			(c->prefetch_capacity - c->prefetch_low_size) / 2U;
	if (c->prefetch_high_size < CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE)
		c->prefetch_high_size = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE;
	if (c->prefetch_start_size > c->prefetch_high_size)
		c->prefetch_start_size = c->prefetch_high_size;
	c->prefetch_read = 0;
	c->prefetch_write = 0;
	c->prefetch_len = 0;
	c->prefetch_rebuffering = 0;
	c->read_pos = initial_pos;
	c->prefetch_base_pos = initial_pos;
	c->prefetch_write_pos = initial_pos;
	return 0;
}

/* 首次实际读取音频时才申请缓存并启动线程，资源不足则回退同步读取。 */
static int prefetch_activate(HttpContext *c)
{
	if (!c || !c->prefetch_lock)
		return -1;
	if (__atomic_load_n(&c->prefetch_disabled, __ATOMIC_ACQUIRE))
		return -1;

	lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
	if (prefetch_started(c)) {
		lisa_mutex_unlock(c->prefetch_lock);
		return 0;
	}
	if (prefetch_stop_requested(c)) {
		lisa_mutex_unlock(c->prefetch_lock);
		return -1;
	}

	/* 预取是可选优化，失败时不能触发系统全局的分配失败重启。 */
	c->prefetch_buf = lisa_mem_align_try_alloc(4U, c->prefetch_capacity);
	c->prefetch_read_buf = lisa_mem_align_try_alloc(
		4U, CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE);
	if (!c->prefetch_buf || !c->prefetch_read_buf) {
		LISA_PLY_LOGW(TAG, "prefetch disabled: buffer alloc failed");
		__atomic_store_n(&c->prefetch_disabled, 1, __ATOMIC_RELEASE);
		if (c->prefetch_read_buf) {
			lisa_mem_free(c->prefetch_read_buf);
			c->prefetch_read_buf = NULL;
		}
		if (c->prefetch_buf) {
			lisa_mem_free(c->prefetch_buf);
			c->prefetch_buf = NULL;
		}
		lisa_mutex_unlock(c->prefetch_lock);
		return -1;
	}

	lisa_thread_attr_t attr = {
		.name = (uint8_t *)"lisa_http_prefetch",
		.stack_size = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_THREAD_STACK_SIZE,
		.priority = CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_THREAD_PRIORITY,
	};
	/*
	 * 在线程创建前发布运行状态。worker 首次访问资源也会获取同一把锁，
	 * 因此 close/seek 不会把已经启动的线程误判为未启动并释放其资源。
	 */
	__atomic_store_n(&c->prefetch_started, 1, __ATOMIC_RELEASE);
	c->prefetch_thread = lisa_thread_create(&attr, prefetch_thread_entry, c);
	if (!c->prefetch_thread) {
		__atomic_store_n(&c->prefetch_started, 0, __ATOMIC_RELEASE);
		__atomic_store_n(&c->prefetch_disabled, 1, __ATOMIC_RELEASE);
		lisa_mutex_unlock(c->prefetch_lock);
		lisa_mem_free(c->prefetch_read_buf);
		lisa_mem_free(c->prefetch_buf);
		c->prefetch_read_buf = NULL;
		c->prefetch_buf = NULL;
		return -1;
	}
	lisa_mutex_unlock(c->prefetch_lock);
	return 0;
}

static void prefetch_stop(HttpContext *c)
{
	bool reconnecting;
	/* The start path publishes under this lock before creating the worker. */
	if (!c->prefetch_lock) return;
	lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
	if (!prefetch_started(c)) {
		lisa_mutex_unlock(c->prefetch_lock);
		return;
	}
	__atomic_store_n(&c->prefetch_stop, 1, __ATOMIC_RELEASE);
	reconnecting = c->prefetch_reconnecting != 0U;
	lisa_mutex_unlock(c->prefetch_lock);
	http_recv_request_cancel(&c->end_retry);
	URLContext underlying = {0};
	underlying.priv_data = c->context;
	/* 重连由 worker 自己收尾，避免 close 与 url_open_retry 并发操作 socket。 */
	if (!reconnecting && ff_http_protocol.url_pre_close)
		ff_http_protocol.url_pre_close(&underlying);
	prefetch_signal(c->prefetch_data_sem);
	prefetch_signal(c->prefetch_space_sem);
	/* 收包路径支持取消；必须等生产线程释放套接字后，才能释放环形缓存和同步对象。 */
	(void)lisa_semaphore_take(c->prefetch_done_sem, LISA_OS_WAIT_FOREVER);
	lisa_thread_t *thread = c->prefetch_thread;
	__atomic_store_n(&c->prefetch_started, 0, __ATOMIC_RELEASE);
	c->prefetch_thread = NULL;
	/*
	 * FreeRTOS 的线程 wrapper 返回后会自删除，并由 idle cleanup 释放
	 * lisa_thread_t；owner 不能再次操作该句柄。Linux/Zephyr 没有这层
	 * 自动回收，仍由 owner 在同步完成后 join/free。
	 */
#if !defined(PLAYER_PLATFORM_FREERTOS)
	if (thread) {
		(void)lisa_thread_delete(thread);
	}
#else
	(void)thread;
#endif
}
#endif

static int http_retry_need_reopen(URLContext *url_context, int result, int size, long file_size)
{
	if (result < 0) {
		return 1;
	}

	/* A short positive read is valid stream progress.  http_read() may return
	 * it when the socket supplied fewer bytes than requested; reopening here
	 * would overwrite those bytes in the caller's buffer and duplicate them
	 * from the old Range offset.  Only an empty read with data remaining needs
	 * a Range reopen. */
	if (result == 0 && file_size > 0) {
		long pos = ff_http_protocol.url_get_file_pos(url_context);
		return pos != file_size;
	}

	return 0;
}

/* 重连间隔分片等待，停止请求最多延迟一个分片即可生效。 */
static void http_retry_wait_cancellable(HttpContext *c, uint32_t wait_ms)
{
	while (wait_ms > 0U && !http_recv_is_cancelled(&c->end_retry)) {
		uint32_t slice = wait_ms < HTTP_RETRY_CANCEL_POLL_MS ?
				wait_ms : HTTP_RETRY_CANCEL_POLL_MS;
		lisa_thread_mdelay(slice);
		wait_ms -= slice;
	}
}

static int http_read_retry(URLContext *h, unsigned char *buf, int size)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	/* URL 打开阶段不占用大缓存，首个解码读取到来后才尝试启用预取。 */
	if (c->prefetch_lock && !prefetch_started(c) &&
		!__atomic_load_n(&c->prefetch_disabled, __ATOMIC_ACQUIRE))
		(void)prefetch_activate(c);
	if (prefetch_started(c)) {
		int total = 0;
		bool wait_started = false;
		uint64_t wait_start_ms = 0U;
		bool start_wait_expired = false;
		while (total < size) {
			lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
			/*
			 * 首播与真正读空后的轻量补缓冲：
			 * 1) 非 seekable 流式源首次启播最多等待 START_TIMEOUT_MS（从首个有效字节到达计时），
			 *    既吃满 ~1s 抗抖动缓冲，又避免服务器慢吐时无限拖慢首响；
			 * 2) 播放中仅在缓存真正耗尽（prefetch_len == 0）时才触发少量补缓冲，
			 *    避免在 low_size 水位误停，也避免刚来几百字节就放行造成连环碎卡；
			 * 3) 网络故障/EOF/停止时立即取消目标门限放行，不死等。
			 */
			bool is_stream = (c->context && c->context->filesize <= 0);
			uint32_t target_size = 0U;
			uint32_t wait_timeout_ms = 0U;
			if (c->prefetch_buffering && c->prefetch_failure_count == 0U) {
				if (c->prefetch_rebuffering) {
					target_size = HTTP_PREFETCH_REBUFFER_SIZE;
					if (target_size > c->prefetch_high_size) {
						target_size = c->prefetch_high_size;
					}
					wait_timeout_ms = HTTP_PREFETCH_REBUFFER_TIMEOUT_MS;
				} else {
					target_size = c->prefetch_start_size;
					if (is_stream) {
						wait_timeout_ms = HTTP_PREFETCH_STREAM_START_TIMEOUT_MS;
					}
				}
			}
			if (c->prefetch_buffering && target_size > 0U &&
				c->prefetch_len < target_size &&
				!c->prefetch_eof && !c->prefetch_stop &&
				c->prefetch_error == 0) {
				bool wait_expired = false;
				if (wait_timeout_ms > 0U && c->prefetch_len > 0U) {
					uint64_t now_ms = lisa_os_get_tick_ms();
					if (!wait_started) {
						wait_start_ms = now_ms;
						wait_started = true;
					} else if (now_ms >= wait_start_ms &&
						now_ms - wait_start_ms >= wait_timeout_ms) {
						wait_expired = true;
					}
				}
				if (!wait_expired) {
					lisa_mutex_unlock(c->prefetch_lock);
					(void)lisa_semaphore_take(c->prefetch_data_sem, HTTP_PREFETCH_WAIT_MS);
					continue;
				}
				if (!c->prefetch_rebuffering) {
					start_wait_expired = true;
				}
			}
			c->prefetch_buffering = 0;
			c->prefetch_rebuffering = 0;
			wait_started = false;
			if (c->prefetch_len > 0) {
				uint32_t n = prefetch_cache_read(c, buf + total,
					(uint32_t)(size - total));
				total += (int)n;
				c->read_pos += n;
				lisa_mutex_unlock(c->prefetch_lock);
				prefetch_signal(c->prefetch_space_sem);
				continue;
			}
			int eof = c->prefetch_eof;
			int error = c->prefetch_error;
			int stopped = c->prefetch_stop;
			uint64_t written = c->prefetch_write_pos >= c->prefetch_base_pos ?
				(uint64_t)(c->prefetch_write_pos - c->prefetch_base_pos) : 0U;
			if (!eof && !stopped && error == 0 &&
				c->prefetch_failure_count == 0U &&
				!start_wait_expired &&
				c->read_pos > c->prefetch_base_pos &&
				written >= HTTP_PREFETCH_REBUFFER_MIN_WRITTEN) {
				c->prefetch_buffering = 1;
				c->prefetch_rebuffering = 1;
			}
			lisa_mutex_unlock(c->prefetch_lock);
			if (eof || stopped || error) break;
			(void)lisa_semaphore_take(c->prefetch_data_sem, HTTP_PREFETCH_WAIT_MS);
		}
		if (total > 0) return total;
		lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
		int eof = c->prefetch_eof;
		int error = c->prefetch_error;
		lisa_mutex_unlock(c->prefetch_lock);
		return eof ? 0 : (error != 0 ? error : -1);
	}
#endif
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	long current_pos = ff_http_protocol.url_get_file_pos(&url_context);
	int result = ff_http_protocol.url_read(&url_context, buf, size);
	if (http_recv_is_cancelled(&c->end_retry)) return result;
	int seekable = ff_http_protocol.url_seekable(&url_context);
	long file_size = ff_http_protocol.url_get_file_size(&url_context);
	if (http_retry_need_reopen(&url_context, result, size, file_size)) {
		if (seekable && file_size > 0) {
			/* Error/empty reads do not advance the protocol position. */
			LISA_PLY_LOGW(TAG, "read incomplete, reopen retry from pos %ld (result=%d)",
			              current_pos, result);
			goto READ_RETRY;
		}
	}
	return result;

READ_RETRY:
	for (int retry_count = 1; retry_count <= HTTP_RETRY_REOPEN_MAX_COUNT; retry_count++) {
		if (http_recv_is_cancelled(&c->end_retry)) {
			return result;
		}

		result = ff_http_protocol.url_open_retry(&url_context, current_pos);
		if (result == 0) {
			result = ff_http_protocol.url_read(&url_context, buf, size);
			if (!http_retry_need_reopen(&url_context, result, size, file_size)) {
				if (retry_count > 1) {
					LISA_PLY_LOGI(TAG, "reopen retry recovered at %d/%d",
						      retry_count, HTTP_RETRY_REOPEN_MAX_COUNT);
				}
				return result;
			}
		}

		if (retry_count < HTTP_RETRY_REOPEN_MAX_COUNT) {
			http_retry_wait_cancellable(c, HTTP_RETRY_REOPEN_INTERVAL_MS);
		}
	}

	LISA_PLY_LOGE(TAG, "reopen retry exceeded %d times, report read error",
		      HTTP_RETRY_REOPEN_MAX_COUNT);
	return -1;
}

static int http_retry_open(URLContext *h, const char *url, int flags)
{
	HttpContext *c = h->priv_data;
	(void)flags;
	if (!c || !url) return -1;
	http_recv_clear_cancel(&c->end_retry);

	c->context = buildNetContext();
	if (c->context == NULL) return -1;
	if (h->http_read_retry_count > 0) {
		c->context->read_retry_count = h->http_read_retry_count;
	}
	char *url_str = lisa_mem_alloc(strlen(url) + 1);
	if (!url_str) {
		lisa_mem_free(c->context);
		c->context = NULL;
		return -1;
	}
	strcpy(url_str, url);
	c->url = url_str;

	URLContext url_context = {0};
	url_context.priv_data = c->context;
	url_context.param = h->param;
	url_context.param_len = h->param_len;
	url_context.http_read_retry_count = h->http_read_retry_count;
	url_context.readstream_buf_size = h->readstream_buf_size;
	int ret = ff_http_protocol.url_open(&url_context, c->url, 0);

#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	if (ret == 0 && !h->http_prefetch_disabled) {
		uint32_t start_size = h->http_prefetch_start_size_override
			? h->http_prefetch_start_size
			: CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_START_SIZE;
		if (prefetch_start(c, 0U, start_size) != 0) {
			/* 预取资源不足不影响建链；保留原有同步读取路径作为低内存回退。 */
			prefetch_resources_free(c);
		}
	}
#endif
	if (ret != 0) {
		/* open 失败时 http_retry_close() 不会被调用——调用方（如 demux_hls_data）
		 * 只在 open 成功时才 url_close，失败时直接 destoryURLContext()，而后者
		 * 只释放 priv_data 本身，不管里面的 context/url。不在这里还回去，
		 * 每次失败的请求就漏一份 NetContext 加一份 URL 字符串；seek 会主动取消
		 * 在途分片请求，这条路不是罕见路径。 */
		URLContext cleanup = {0};
		cleanup.priv_data = c->context;
		ff_http_protocol.url_close(&cleanup);
		lisa_mem_free(c->context);
		c->context = NULL;
		lisa_mem_free(c->url);
		c->url = NULL;
	}
	return ret;
}

static int http_retry_close(URLContext *h)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	prefetch_stop(c);
	prefetch_resources_free(c);
#endif
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	ff_http_protocol.url_close(&url_context);
	if (c && c->context) lisa_mem_free(c->context);
	c->context = NULL;
	if (c->url) lisa_mem_free(c->url);
	c->url = NULL;
	return 0;
}

static int64_t http_retry_seek(URLContext *h, int64_t pos, int whence)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	if (c->prefetch_lock && whence == SEEK_SET && prefetch_started(c)) {
		bool rewound = false;
		lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
		if (c->prefetch_error == 0 &&
			pos >= c->prefetch_base_pos &&
			pos <= c->read_pos &&
			c->prefetch_write_pos >= c->prefetch_base_pos) {
			uint64_t written = (uint64_t)(c->prefetch_write_pos - c->prefetch_base_pos);
			uint64_t max_in_flight =
				(uint64_t)CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_READ_SIZE;
			if (written + max_in_flight <= (uint64_t)c->prefetch_capacity) {
				c->prefetch_read = (uint32_t)(pos - c->prefetch_base_pos);
				c->prefetch_len = (uint32_t)(c->prefetch_write_pos - pos);
				c->read_pos = pos;
				c->prefetch_buffering = 0;
				c->prefetch_rebuffering = 0;
				rewound = true;
			}
		}
		lisa_mutex_unlock(c->prefetch_lock);
		if (rewound) {
			return pos;
		}
	}
	if (c->prefetch_lock) {
		prefetch_stop(c);
		prefetch_resources_free(c);
	}
#endif
	/*
	 * pre_close/stop 同时会取消底层 HTTP 传输。新的拖动会发起 Range 请求，
	 * 必须先清除外层和底层的取消状态；只清除外层标志会让
	 * _http_open_retry() 在入口处直接拒绝本次 seek。
	 */
	http_recv_clear_cancel(&c->end_retry);
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	int64_t ret = -1;
	for (uint32_t retry_count = 1U;
		retry_count <= HTTP_SEEK_RETRY_MAX_COUNT; retry_count++) {
		/* url_seek 会清除底层取消状态再建链；seek 期间到来的 stop 只留在
		 * c->end_retry 上，若继续重试会让底层重新进入不可取消的连接。 */
		if (retry_count > 1U && http_recv_is_cancelled(&c->end_retry)) {
			LISA_PLY_LOGW(TAG, "seek cancelled retry=%u pos=%lld",
					(unsigned)retry_count, (long long)pos);
			break;
		}
		ret = ff_http_protocol.url_seek(&url_context, pos, whence);
		if (ret >= 0) {
			if (retry_count > 1U) {
				LISA_PLY_LOGI(TAG, "seek recovered retry=%u pos=%lld",
						(unsigned)retry_count, (long long)pos);
			}
			break;
		}
		if (retry_count < HTTP_SEEK_RETRY_MAX_COUNT) {
			http_retry_wait_cancellable(c, HTTP_SEEK_RETRY_INTERVAL_MS);
		}
	}
#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	if (ret >= 0 && !h->http_prefetch_disabled) {
		uint32_t start_size = h->http_prefetch_start_size_override
			? h->http_prefetch_start_size
			: CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH_START_SIZE;
		c->read_pos = ret;
		if (prefetch_start(c, ret, start_size) != 0) {
			prefetch_resources_free(c);
		}
	}
#endif
	return ret;
}

static int http_retry_pre_close(URLContext *h)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
		CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	bool reconnecting = false;
	if (prefetch_started(c)) {
		lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
		__atomic_store_n(&c->prefetch_stop, 1, __ATOMIC_RELEASE);
		reconnecting = c->prefetch_reconnecting != 0U;
		lisa_mutex_unlock(c->prefetch_lock);
	}
	http_recv_request_cancel(&c->end_retry);
	/* 重连中的 socket 由 worker 在 url_open_retry() 返回后关闭，避免并发操作。 */
	if (!reconnecting && ff_http_protocol.url_pre_close)
		return ff_http_protocol.url_pre_close(&url_context);
	return 0;
	#else
	/* 底层 pre_close 只取消 NetworkContext；外层重连循环检查的是 c->end_retry，
	 * 不同时置位会让停止期间继续重连数十秒，拖住 demux 线程。 */
	http_recv_request_cancel(&c->end_retry);
	return ff_http_protocol.url_pre_close(&url_context);
	#endif
}

static int http_retry_get_handle(URLContext *h)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	return ff_http_protocol.url_get_file_handle(&url_context);
}

static long http_retry_get_size(URLContext *h)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	return ff_http_protocol.url_get_file_size(&url_context);
}

static long http_retry_get_pos(URLContext *h)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
	URLContext url_context = {0};
	url_context.priv_data = c->context;
#if defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_PREFETCH
	if (prefetch_started(c)) {
		long pos;
		lisa_mutex_lock(c->prefetch_lock, LISA_OS_WAIT_FOREVER);
		pos = (long)c->read_pos;
		lisa_mutex_unlock(c->prefetch_lock);
		return pos;
	}
#endif
	return ff_http_protocol.url_get_file_pos(&url_context);
}

static int http_retry_seekable(URLContext *h)
{
	HttpContext *c = h->priv_data;
	if (!c) return -1;
	URLContext url_context = {0};
	url_context.priv_data = c->context;
	return ff_http_protocol.url_seekable(&url_context);
}

const URLProtocol ff_http_retry_protocol = {
		.name = "http_retry",
		.url_open = http_retry_open,
		.url_read = http_read_retry,
		.url_seek = http_retry_seek,
		.url_close = http_retry_close,
		.url_pre_close = http_retry_pre_close,
		.url_open_retry = NULL,
		.url_read_pause = NULL,
		.url_get_file_handle = http_retry_get_handle,
		.url_get_file_size = http_retry_get_size,
		.url_get_file_pos = http_retry_get_pos,
		.url_seekable = http_retry_seekable,
		.priv_data_size = sizeof(HttpContext),
		.hook.put = NULL,
		.hook.stop = NULL,
};

HttpContext *buildHttpContext()
{
	HttpContext *net_cxt = (HttpContext *)lisa_mem_calloc(1, sizeof(HttpContext));
	return net_cxt;
}

#endif
