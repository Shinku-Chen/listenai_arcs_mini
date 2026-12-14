#ifndef HTTP_RECV_CONTROL_H
#define HTTP_RECV_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#define HTTP_RECV_POLL_TIMEOUT_MS 50U
#define HTTP_RECV_RETRY_WINDOW_MS 500U
#define HTTP_RECV_POLLS_PER_RETRY \
	(HTTP_RECV_RETRY_WINDOW_MS / HTTP_RECV_POLL_TIMEOUT_MS)

static inline void http_recv_request_cancel(int *cancelled)
{
	__atomic_store_n(cancelled, 1, __ATOMIC_RELEASE);
}

static inline void http_recv_clear_cancel(int *cancelled)
{
	__atomic_store_n(cancelled, 0, __ATOMIC_RELEASE);
}

static inline bool http_recv_is_cancelled(const int *cancelled)
{
	return __atomic_load_n(cancelled, __ATOMIC_ACQUIRE) != 0;
}

static inline uint32_t http_recv_poll_limit(uint32_t read_retry_count)
{
	if (read_retry_count > UINT32_MAX / HTTP_RECV_POLLS_PER_RETRY) {
		return UINT32_MAX;
	}
	return read_retry_count * HTTP_RECV_POLLS_PER_RETRY;
}

#endif /* HTTP_RECV_CONTROL_H */
