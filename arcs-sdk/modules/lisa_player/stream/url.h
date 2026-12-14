#ifndef _AUDIO_PLAYER_STREAM_URL_H_
#define _AUDIO_PLAYER_STREAM_URL_H_

#include <stdint.h>
#include <stdbool.h>

typedef struct AVIOInterruptCB {
	int (*callback)(void *);
	void *opaque;
} AVIOInterruptCB;

enum AVERROR {
	AVERROR_PARAM_ERR = -3,
	AVERROR_OPEN_FAIL = -2,
	AVERROR_EOF = -1,
	AVERROR_OK = 0,
};

enum AVDatsSource {
	AVDS_MEM,
	AVDS_FILE,
	AVDS_FLASH,
	AVDS_HTTP,
	AVDS_HLS,
};

typedef struct URLContext {
	const struct URLProtocol *prot;
	void *priv_data;
	void *format;
	char *filename; /**< specified URL */
	int flags;
	int max_packet_size; /**< if non zero, the stream is packetized with this max packet size */
	int is_streamed; /**< true if streamed (no seek possible), default = false */
	int is_connected;
	AVIOInterruptCB interrupt_callback;
	int64_t rw_timeout; /**< maximum time to wait for (network) read/write operation completion, in
						   mcs */
	int min_packet_size; /**< if non zero, the stream is packetized with this min packet size */
	char *param;
	int param_len;
	uint32_t readstream_buf_size; /**< 0 disables readstream cache */
	uint32_t http_read_retry_count;
	bool http_prefetch_disabled; /**< 按实例禁用预取，零值保留默认策略 */
	bool http_prefetch_start_size_override; /**< true 时使用 http_prefetch_start_size 覆盖 Kconfig 默认值 */
	uint32_t http_prefetch_start_size; /**< 按实例 HTTP 预取起播水位（字节），0 表示首包即播 */
} URLContext;

typedef struct AVIOHook {
	int (*put)(URLContext *h, const char *const data, uint32_t size, uint32_t wait_ms);
	int (*stop)(URLContext *h);
} AVIOHook;

typedef struct URLProtocol {
	const char *name;
	int (*url_open)(URLContext *h, const char *url, int flags);

	/**
	 * Read data from the protocol.
	 * If data is immediately available (even less than size), EOF is
	 * reached or an error occurs (including EINTR), return immediately.
	 * Otherwise:
	 * In non-blocking mode, return AVERROR(EAGAIN) immediately.
	 * In blocking mode, wait for data/EOF/error with a short timeout (0.1s),
	 * and return AVERROR(EAGAIN) on timeout.
	 * Checking interrupt_callback, looping on EINTR and EAGAIN and until
	 * enough data has been read is left to the calling function; see
	 * retry_transfer_wrapper in avio.c.
	 */
	int (*url_read)(URLContext *h, unsigned char *buf, int size);
	int64_t (*url_seek)(URLContext *h, int64_t pos, int whence);
	int (*url_close)(URLContext *h);
	int (*url_read_pause)(URLContext *h, int pause);
	int (*url_get_file_handle)(URLContext *h);
	long (*url_get_file_size)(URLContext *h);
	long (*url_get_file_pos)(URLContext *h);
	int (*url_seekable)(URLContext *h);
	int (*url_pre_close)(URLContext *h);
	int (*url_open_retry)(URLContext *h, int64_t pos);

	int priv_data_size;
	int flags;
	AVIOHook hook;
} URLProtocol;

URLContext *buildURLContext(const char *url, const char *param, int len);
void destoryURLContext(URLContext *h);

#endif
