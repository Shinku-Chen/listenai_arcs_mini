#include "stream.h"
#include "lisa_mem.h"
#include "player_log.h"
#include "lisa_typedef.h"

#define TAG "stream"

// Ring buffer size
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
#define LS_AV_STREAM_BUF_SIZE (16 * 1024)
#else
#ifndef LS_AV_STREAM_BUF_SIZE
#define LS_AV_STREAM_BUF_SIZE (512 * 1024)
#endif
#endif
// Read audio data timeout
#define LS_AV_STREAM_GET_TIMEOUT (100)
// Read audio data timeout when next read (put_len > 0)
#define LS_AV_STREAM_GET_TIMEOUT_NEXT (100)
// Max size for one put operation
#define LS_AV_STREAM_PUT_MAX_SIZE (4 * 1024)
// Max read timeout count, each count is 100ms
#define LS_AV_STREAM_READ_TIMEOUT_MAX_COUNT (100)
// Max read timeout count (put_len > 0), each count is 100ms
#define LS_AV_STREAM_READ_TIMEOUT_NEXT_MAX_COUNT (100)

static int stream_open(URLContext *h, const char *url, int flags)
{
	StreamContext *c = h->priv_data;

	int ret = AVERROR_OK;
	c->buf = lisa_mem_alloc(LS_AV_STREAM_BUF_SIZE);
	if (c->buf == NULL) {
		LISA_PLY_LOGE(TAG, "malloc stream buffer fail");
		ret = AVERROR_OPEN_FAIL;
		goto STREAM_ERR;
	}

	c->ringbuf = ring_buffer_init(c->buf, LS_AV_STREAM_BUF_SIZE);
	if (c->ringbuf == NULL) {
		LISA_PLY_LOGE(TAG, "create stream ringbuf fail");
		ret = AVERROR_OPEN_FAIL;
		goto STREAM_ERR;
	}

	c->get_sem = lisa_semaphore_create(1);
	if (c->get_sem == NULL) {
		LISA_PLY_LOGE(TAG, "create stream get sem fail");
		ret = AVERROR_OPEN_FAIL;
		goto STREAM_ERR;
	}

	c->put_sem = lisa_semaphore_create(1);
	if (c->put_sem == NULL) {
		LISA_PLY_LOGE(TAG, "create stream put sem fail");
		ret = AVERROR_OPEN_FAIL;
		goto STREAM_ERR;
	}

	LISA_PLY_LOGI(TAG, "stream open success");

	return AVERROR_OK;

STREAM_ERR:
	if (c->buf) lisa_mem_free(c->buf);
	if (c->ringbuf) ring_buffer_free(c->ringbuf);
	if (c->get_sem) lisa_semaphore_delete(c->get_sem);
	if (c->put_sem) lisa_semaphore_delete(c->put_sem);
	return ret;
}

static int stream_read(URLContext *h, unsigned char *buf, int size)
{
	StreamContext *c = h->priv_data;

	if (c == NULL) return -1;
	if (c->buf == NULL || c->ringbuf == NULL) return -1;
	if (c->eof == 1) return -1;

	int read_timeout_count = 0;
	int read_timeout_count_max = c->put_len > 0? LS_AV_STREAM_READ_TIMEOUT_NEXT_MAX_COUNT:LS_AV_STREAM_READ_TIMEOUT_MAX_COUNT;
	int remain_len = ring_buffer_len(c->ringbuf);
	int wait_timeout = c->put_len > 0? LS_AV_STREAM_GET_TIMEOUT_NEXT:LS_AV_STREAM_GET_TIMEOUT;

STREAM_CHECK_AVAILABLE_DATA:
	if (remain_len < size && c->eof == 0 && !(c->put_end) &&
		// Read timeout count not exceed max count
		read_timeout_count < read_timeout_count_max) {

		LISA_PLY_LOGV(TAG, "wait audio enough %d:%d", remain_len, size);
		c->wait_avail_data = true;
		lisa_semaphore_take(c->get_sem, wait_timeout);
		c->wait_avail_data = false;

		read_timeout_count++;

		if (c->ringbuf) {
			remain_len = ring_buffer_len(c->ringbuf);
		}
		goto STREAM_CHECK_AVAILABLE_DATA;
	}

	if (read_timeout_count >= read_timeout_count_max) {
		if (remain_len < size) {
			LISA_PLY_LOGW(TAG, "read timeout (%dms), mark eof", read_timeout_count * wait_timeout);
			c->eof = 1;
			return -1;
		} else {
			LISA_PLY_LOGI(TAG, "read timeout (%dms) & have enough data", read_timeout_count * wait_timeout);
		}
	}

	if (c->eof == 1) return 0;

	int read_len = -1;
	if (c->ringbuf) {
		read_len = ring_buffer_get(c->ringbuf, buf, size);
		c->get_len += read_len;
	}

	// Notify data space, continue put operation
	if (c->wait_avail_space && c->put_sem) {
		lisa_semaphore_give(c->put_sem);
	}

	if (read_len == 0 && c->put_end) {
		LISA_PLY_LOGI(TAG, "read empty & put end, mark eof, get: %d, put: %d", c->get_len, c->put_len);
		c->eof = 1;
	}

	return read_len;
}

static int stream_hook_put(URLContext *h, const char *const data, uint32_t size, uint32_t wait_ms)
{
	StreamContext *c = h->priv_data;

	if (c == NULL) return -1;
	if (c->buf == NULL || c->ringbuf == NULL) return -1;
	if (c->eof == 1) {
		LISA_PLY_LOGV(TAG, "stream eof, put data fail");
		return -1;
	}
	if (data == NULL || size == 0) {
		LISA_PLY_LOGI(TAG, "put data complete, mark eof");
		c->put_end = true;
		// Notify data end, continue get operation
		if (c->wait_avail_data && c->get_sem) {
			lisa_semaphore_give(c->get_sem);
		}
		return 0;
	}

	int put_len = 0;
	int remain_space = LS_AV_STREAM_BUF_SIZE - ring_buffer_len(c->ringbuf);
	int remain_send_size = size;
	int send_size = 0;
	int one_send_size = 0;

	while (remain_send_size > 0)
	{
		if (c->eof == 1) {
			LISA_PLY_LOGD(TAG, "stream eof when put data, get: %d, put: %d", c->get_len, c->put_len);
			return -1;
		}

		one_send_size = (remain_send_size > LS_AV_STREAM_PUT_MAX_SIZE)? LS_AV_STREAM_PUT_MAX_SIZE:remain_send_size;

		while (remain_space < one_send_size)
		{
			if (c->eof == 1) {
				LISA_PLY_LOGD(TAG, "stream eof when put one data, get: %d, put: %d", c->get_len, c->put_len);
				return -1;
			}

			c->wait_avail_space = true;
			lisa_semaphore_take(c->put_sem, LISA_OS_WAIT_FOREVER);
			c->wait_avail_space = false;

			if (c->ringbuf) {
				remain_space = LS_AV_STREAM_BUF_SIZE - ring_buffer_len(c->ringbuf);
			}
		}

		// LISA_PLY_LOGD(TAG, "put data, get: %d, put: %d, remain: %d, one: %d",
		// 					c->get_len, c->put_len, remain_space, one_send_size);
		put_len = ring_buffer_put(c->ringbuf, (uint8_t *)data + send_size, one_send_size);
		if (put_len == 0) {
			// ring_buffer_put failed, update remain_space and retry
			LISA_PLY_LOGW(TAG, "put data fail, remain: %d", remain_space);
			if (c->ringbuf) {
				remain_space = LS_AV_STREAM_BUF_SIZE - ring_buffer_len(c->ringbuf);
			}
			continue;
		}

		c->put_len += put_len;
		remain_send_size -= put_len;
		send_size += put_len;

		// 重新更新剩余空间
		if (c->ringbuf) {
			remain_space = LS_AV_STREAM_BUF_SIZE - ring_buffer_len(c->ringbuf);
		}

		// Notify data enough, continue get operation
		if (c->wait_avail_data && c->get_sem) {
			lisa_semaphore_give(c->get_sem);
		}
	}

	return size;
}

static int stream_hook_stop(URLContext *h)
{
	StreamContext *c = h->priv_data;

	if (c == NULL) return -1;
	if (c->buf == NULL || c->ringbuf == NULL) return -1;
	if (c->eof == 1) {
		LISA_PLY_LOGE(TAG, "stream eof, stop fail");
		return -1;
	}

	LISA_PLY_LOGI(TAG, "mark stream stop");
	c->put_end = true;
	// Notify data end, continue get operation
	if (c->wait_avail_data && c->get_sem) {
		lisa_semaphore_give(c->get_sem);
	}

	LISA_PLY_LOGI(TAG, "mark stream eof");
	c->eof = 1;
	return 0;
}

static int64_t stream_seek(URLContext *h, int64_t pos, int whence)
{
	StreamContext *c = h->priv_data;
	return c->get_len;
}

static int stream_close(URLContext *h)
{
	StreamContext *c = h->priv_data;

	c->eof = 1;
	c->put_end = true;

	if (c->ringbuf) {
		ring_buffer_free(c->ringbuf);
		c->ringbuf = NULL;
	}
	if (c->buf) {
		lisa_mem_free(c->buf);
		c->buf = NULL;
	}
	if (c->get_sem) {
		lisa_semaphore_give(c->get_sem);
		lisa_semaphore_delete(c->get_sem);
		c->get_sem = NULL;
	}
	if (c->put_sem) {
		lisa_semaphore_give(c->put_sem);
		lisa_semaphore_delete(c->put_sem);
		c->put_sem = NULL;
	}

	c->get_len = 0;
	c->put_len = 0;
	c->wait_avail_data = false;
	c->wait_avail_space = false;

	return 0;
}

static int stream_pre_close(URLContext *h)
{
	StreamContext *c = h->priv_data;
	if (!c) return -1;

	c->eof = 1;
	c->put_end = true;
	/* 唤醒正在等数据的读线程，避免停止时再多等一个读超时周期。 */
	if (c->wait_avail_data && c->get_sem) {
		lisa_semaphore_give(c->get_sem);
	}
	return 0;
}

static long stream_get_file_size(URLContext *h)
{
	return -1;
}
static long stream_get_file_pos(URLContext *h)
{
	StreamContext *c = h->priv_data;
	return c->get_len;
}
static int stream_seekable(URLContext *h)
{
	return 0;
}

const URLProtocol ff_stream_protocol = {
		.name = "stream",
		.url_open = stream_open,
		.url_read = stream_read,
		.url_seek = stream_seek,
		.url_close = stream_close,
		.url_pre_close = stream_pre_close,
		.url_open_retry = NULL,
		.url_read_pause = NULL,
		.url_get_file_handle = NULL,
		.url_get_file_size = stream_get_file_size,
		.url_get_file_pos = stream_get_file_pos,
		.url_seekable = stream_seekable,
		.priv_data_size = sizeof(StreamContext),
		.hook.put = stream_hook_put,
		.hook.stop = stream_hook_stop,
};

StreamContext *buildStreamContext()
{
	StreamContext *c = (StreamContext *)lisa_mem_alloc(sizeof(StreamContext));
	c->eof = 0;
	c->put_len = 0;
	c->get_len = 0;
	c->wait_avail_data = false;
	c->wait_avail_space = false;
	c->put_end = false;
	c->buf = NULL;
	c->ringbuf = NULL;
	c->put_sem = NULL;
	c->get_sem = NULL;
	return c;
}