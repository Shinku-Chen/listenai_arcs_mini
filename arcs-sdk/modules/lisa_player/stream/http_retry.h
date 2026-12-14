#if (ONLY_OFFLINE == 0)
#ifndef _AUDIO_PLAYER_HTTP_RETRY_H_
#define _AUDIO_PLAYER_HTTP_RETRY_H_

#include "url.h"
#include "http.h"
#include <stdint.h>
#include <lisa_mutex.h>
#include <lisa_semaphore.h>
#include <lisa_thread.h>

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

typedef struct HttpContext {
	NetContext *context;
	char *url;
	int end_retry;
	/*
	 * 开启预取后由独立线程独占底层 HTTP 连接；解码线程只访问下面的环形
	 * 缓存。索引、长度和状态均在 prefetch_lock 保护下读写，停止时先等待
	 * 生产者退出，再释放缓存和同步对象，避免关闭/seek 与收包线程并发释放。
	 */
	uint8_t *prefetch_buf;
	uint32_t prefetch_capacity;
	uint32_t prefetch_read;
	uint32_t prefetch_write;
	uint32_t prefetch_len;
	uint8_t *prefetch_read_buf;
	int64_t read_pos;
	int64_t prefetch_base_pos;
	int64_t prefetch_write_pos;
	uint32_t prefetch_failure_count;
	/* 缓存耗尽并持续超时后的终止错误，受 prefetch_lock 保护。 */
	int prefetch_error;
	uint32_t prefetch_start_size;
	uint32_t prefetch_low_size;
	uint32_t prefetch_high_size;
	volatile int prefetch_rebuffering;
	volatile int prefetch_stop;
	/* 在重连期间由 worker 持有；停止路径据此避免并发调用底层 close。 */
	uint8_t prefetch_reconnecting;
	volatile int prefetch_eof;
	volatile int prefetch_started;
	volatile int prefetch_buffering;
	/* 缓存或线程资源申请失败后，本次播放回退同步读取，避免重复申请。 */
	volatile int prefetch_disabled;
	lisa_mutex_t *prefetch_lock;
	lisa_semaphore_t *prefetch_data_sem;
	lisa_semaphore_t *prefetch_space_sem;
	lisa_semaphore_t *prefetch_done_sem;
	lisa_thread_t *prefetch_thread;
} HttpContext;

HttpContext *buildHttpContext();

#endif
#endif
