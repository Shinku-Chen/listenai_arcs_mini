#if (ONLY_OFFLINE == 0)
#include "http.h"
#ifndef BUILD_CSK6
#include <unistd.h>
#endif
#include "player_common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "http_parser.h"
#include <lisa_thread.h>
#include <lisa_time.h>

#if defined(CSK6_PLATFORM)
#include "sockets.h"
#elif defined(ARCS_PLATFORM)
#include "lwip/sockets.h"

#else
#include "netdb.h"
#include <sys/socket.h>
#include <sys/time.h>
#include <errno.h>
#endif
#include "http_recv_control.h"
#include <stdbool.h>
#ifdef PLAYER_SSL
#include <ze_transport_ssl.h>
#endif
#include <player_log.h>
#include <lisa_mem.h>
#include "dns.h"
#if defined(LISA_PLAYER_DECODE_LOG_AUDIO_CACHE) || defined(ARCS_PLATFORM)
#include "lisa_log.h"
#endif

#if defined(ARCS_PLATFORM)
#define HTTP_PROBE_LOG(fmt, ...) LISA_LOGI(TAG, fmt, ##__VA_ARGS__)
#define HTTP_PROBE_LOGW(fmt, ...) LISA_LOGW(TAG, fmt, ##__VA_ARGS__)
#else
#define HTTP_PROBE_LOG(fmt, ...) LISA_PLY_LOGW(TAG, fmt, ##__VA_ARGS__)
#define HTTP_PROBE_LOGW(fmt, ...) LISA_PLY_LOGW(TAG, fmt, ##__VA_ARGS__)
#endif

#define TAG "player_http"

#define HTTPS_PORT (443)
#define HTTP_PORT (80)
#define HTTPS_RECV_TIMEOUT (3000)
#define HTTP_CONNECT_TIMEOUT_MS (3000)
#define HTTP_SEND_RETRY_WINDOW_MS (500U)
#define HTTP_SEND_RETRY_DELAY_MS (10U)
#define HTTP_OPEN_MAX_ATTEMPTS (2U)
#define HTTP_OPEN_RETRY_DELAY_MS (250U)
/*
 * 流式 HTTP 滴流保护：
 * 正常流式 TTS 句间合成停顿会先短暂阻塞 1~3s，随后以 15~40 KB/s 突发下发；
 * 而云端/链路“滴流”故障表现为持续每秒仅吐出几百字节，每次都能打断 6s 单次读超时。
 * 仅对非 seekable 流式响应生效：在网络受限窗口（recv_ms * 2 >= win_ms）下，
 * 若速率持续 < 1.5 KB/s 累计达到 6s 且期间未恢复到 >= 4.0 KB/s 或进入播放反压，
 * 则主动中止读取，让上层播放器结束并恢复心跳。
 */
#ifdef LISA_PLAYER_HTTP_SPEED_PROBE_INTERVAL_MS
#define HTTP_SPEED_PROBE_WINDOW_MS ((uint32_t)(LISA_PLAYER_HTTP_SPEED_PROBE_INTERVAL_MS))
#else
#define HTTP_SPEED_PROBE_WINDOW_MS (100U)
#endif
#define HTTP_TRICKLE_LOW_BPS (1536U)
#define HTTP_TRICKLE_RECOVER_BPS (4096U)
#define HTTP_TRICKLE_ABORT_MS (6000U)
#define HTTP_TRICKLE_MIN_WINDOWS (3U)
#define HTTP_TRICKLE_WIN_CAP_MS (2000U)
#define HEADER_MAX_LEN (4 * 1024)
#define HEADER_TRANSFER_ENCODING "Transfer-Encoding"
#define HEADER_TRANSFER_LOCATION "Location"
#define HEADER_TRANSFER_RANGE "Accept-Ranges"
#define HEADER_TRANSFER_ENCODING_LEN (sizeof(HEADER_TRANSFER_ENCODING) - 1U)
#define HEADER_TRANSFER_LOCATION_LEN (sizeof(HEADER_TRANSFER_LOCATION) - 1U)
#define HEADER_TRANSFER_RANGE_LEN (sizeof(HEADER_TRANSFER_RANGE) - 1U)

// 标签 包含<!DOCTYPE html、<?xml等包含400、502等错误码
#define HTML_TAG '<' //网页标签
// json开头
#define JSON_TAG '{' //网页标签

#define NET_MALLOC lisa_mem_alloc
#define NET_CALLOC lisa_mem_calloc
#define NET_FREE lisa_mem_free

#if defined(CONFIG_SAL_USING_POSIX) && CONFIG_SAL_USING_POSIX
extern bool netdev_is_wifi(void);
#endif

struct NetworkContext {
	int mocked;
#ifdef PLAYER_SSL
	ze_transport_ssl_t ssl;
#endif
	int end_retry;
	uint32_t read_retry_count;
	uint64_t last_recv_exit_ms;
	uint32_t diag_recv_seq;
	uint32_t diag_timeout_count;
	uint64_t diag_last_log_ms;
	uint64_t speed_start_ms;
	uint64_t speed_win_start_ms;
	uint32_t speed_win_bytes;
	uint32_t speed_win_recv_ms;
	uint32_t speed_win_calls;
	uint32_t speed_total_bytes;
	uint32_t speed_total_recv_ms;
	bool trickle_guard_enable;
	bool trickle_aborted;
	uint32_t trickle_low_ms;
	uint32_t trickle_low_windows;
};

static void http_probe_speed(struct NetworkContext *ctx, int result, uint32_t cost_ms, uint64_t now)
{
	if (ctx->speed_start_ms == 0U) {
		uint64_t init_ms = (now >= cost_ms) ? (now - cost_ms) : now;
		ctx->speed_start_ms = init_ms;
		ctx->speed_win_start_ms = init_ms;
	}
	ctx->speed_win_calls++;
	ctx->speed_win_recv_ms += cost_ms;
	ctx->speed_total_recv_ms += cost_ms;
	if (result > 0) {
		ctx->speed_win_bytes += (uint32_t)result;
		ctx->speed_total_bytes += (uint32_t)result;
	}

	uint64_t win_elapsed = now - ctx->speed_win_start_ms;
	if (win_elapsed >= HTTP_SPEED_PROBE_WINDOW_MS) {
		uint32_t win_ms = (uint32_t)win_elapsed;
		uint32_t win_kbps10 = (uint32_t)(((uint64_t)ctx->speed_win_bytes * 10000ULL) /
						 ((uint64_t)win_ms * 1024ULL));
#ifdef LISA_PLAYER_HTTP_SPEED_PROBE
		uint32_t total_ms = (uint32_t)(now - ctx->speed_start_ms);
		if (total_ms == 0U) {
			total_ms = 1U;
		}
		uint32_t avg_kbps10 = (uint32_t)(((uint64_t)ctx->speed_total_bytes * 10000ULL) /
						 ((uint64_t)total_ms * 1024ULL));
		HTTP_PROBE_LOG(
			"pull speed win=%uB/%ums (%u.%u KB/s) recv=%ums calls=%u total=%uB avg=%u.%u KB/s",
			(unsigned)ctx->speed_win_bytes, (unsigned)win_ms,
			(unsigned)(win_kbps10 / 10U), (unsigned)(win_kbps10 % 10U),
			(unsigned)ctx->speed_win_recv_ms, (unsigned)ctx->speed_win_calls,
			(unsigned)ctx->speed_total_bytes,
			(unsigned)(avg_kbps10 / 10U), (unsigned)(avg_kbps10 % 10U));
#endif

		if (result > 0 && ctx->trickle_guard_enable && !ctx->trickle_aborted) {
			bool net_bound = ((uint64_t)ctx->speed_win_recv_ms * 2ULL >= (uint64_t)win_ms);
			bool low_rate = ((uint64_t)ctx->speed_win_bytes * 1000ULL <
					 (uint64_t)win_ms * HTTP_TRICKLE_LOW_BPS);
			bool recovered = ((uint64_t)ctx->speed_win_bytes * 1000ULL >=
					  (uint64_t)win_ms * HTTP_TRICKLE_RECOVER_BPS);
			if (!net_bound || recovered) {
				ctx->trickle_low_ms = 0U;
				ctx->trickle_low_windows = 0U;
			} else if (low_rate) {
				uint32_t step_ms = (win_ms > HTTP_TRICKLE_WIN_CAP_MS) ?
						   HTTP_TRICKLE_WIN_CAP_MS : win_ms;
				ctx->trickle_low_ms += step_ms;
				ctx->trickle_low_windows++;
				if (ctx->trickle_low_windows >= HTTP_TRICKLE_MIN_WINDOWS &&
				    ctx->trickle_low_ms >= HTTP_TRICKLE_ABORT_MS) {
					ctx->trickle_aborted = true;
					http_recv_request_cancel(&ctx->end_retry);
					HTTP_PROBE_LOGW(
						"slow trickle abort: low=%ums wins=%u win=%uB/%ums (%u.%u KB/s) recv=%ums total=%uB",
						(unsigned)ctx->trickle_low_ms,
						(unsigned)ctx->trickle_low_windows,
						(unsigned)ctx->speed_win_bytes, (unsigned)win_ms,
						(unsigned)(win_kbps10 / 10U), (unsigned)(win_kbps10 % 10U),
						(unsigned)ctx->speed_win_recv_ms,
						(unsigned)ctx->speed_total_bytes);
				}
			}
		}

		ctx->speed_win_start_ms = now;
		ctx->speed_win_bytes = 0U;
		ctx->speed_win_recv_ms = 0U;
		ctx->speed_win_calls = 0U;
	}
}

static void http_probe_speed_summary(struct NetworkContext *ctx)
{
#ifdef LISA_PLAYER_HTTP_SPEED_PROBE
	if (!ctx || ctx->speed_start_ms == 0U || ctx->speed_total_bytes == 0U) {
		return;
	}
	uint64_t now = lisa_os_get_tick_ms();
	uint32_t total_ms = (uint32_t)(now - ctx->speed_start_ms);
	if (total_ms == 0U) {
		total_ms = 1U;
	}
	uint32_t avg_kbps10 = (uint32_t)(((uint64_t)ctx->speed_total_bytes * 10000ULL) /
					 ((uint64_t)total_ms * 1024ULL));
	HTTP_PROBE_LOG(
		"pull speed summary total=%uB elapsed=%ums avg=%u.%u KB/s recv=%ums",
		(unsigned)ctx->speed_total_bytes, (unsigned)total_ms,
		(unsigned)(avg_kbps10 / 10U), (unsigned)(avg_kbps10 % 10U),
		(unsigned)ctx->speed_total_recv_ms);
	ctx->speed_start_ms = 0U;
#else
	if (ctx) {
		ctx->speed_start_ms = 0U;
	}
#endif
}

/*
 * 正常收包路径不逐次打印。这里只累计一次收包所经历的轮询、重试和耗时，
 * 用限频后的摘要区分真实网络阻塞与普通的短包返回，避免串口输出反过来
 * 抢占音频线程的调度时间。
 */
static void http_diag_recv(struct NetworkContext *ctx, int requested, int result,
				   uint32_t polls, uint32_t retry_count, uint32_t poll_limit,
				   int error, uint32_t cost_ms)
{
	uint64_t now = lisa_os_get_tick_ms();
	bool stalled = polls >= HTTP_RECV_POLLS_PER_RETRY || result < 0 || cost_ms >= 200U;

	http_probe_speed(ctx, result, cost_ms, now);

	if (!stalled) {
		return;
	}
	ctx->diag_recv_seq++;
	if (result < 0 || polls != 0U) {
		ctx->diag_timeout_count++;
	}
	if (ctx->diag_last_log_ms == 0U ||
		now - ctx->diag_last_log_ms >= 1000U) {
		LISA_PLY_LOGW(TAG,
			"recv diag seq=%u req=%d ret=%d polls=%u retry=%u limit=%u cost=%ums errno=%d timeouts=%u",
			(unsigned)ctx->diag_recv_seq, requested, result,
			(unsigned)polls, (unsigned)retry_count, (unsigned)poll_limit,
			(unsigned)cost_ms, error,
			(unsigned)ctx->diag_timeout_count);
		ctx->diag_last_log_ms = now;
	}
}

__attribute__((weak)) void lisaplayer_http_connected_hook()
{
	LISA_PLY_LOGV(TAG, "lisaplayer http connected hook");
}

__attribute__((weak)) void lisaplayer_http_received_hook(int size)
{
	LISA_PLY_LOGV(TAG, "lisaplayer http received %d hook", size);
}

__attribute__((weak)) void lisaplayer_http_recv1frame_hook(int body_len)
{
	LISA_PLY_LOGV(TAG, "lisaplayer http receive first frame %d hook", body_len);
}

static uint32_t _http_get_read_retry_count(uint32_t read_retry_count)
{
	return read_retry_count > 0 ? read_retry_count : READ_RETRY_CNT;
}

static HTTPStatus_t _get_url_address(const char *pUrl, size_t urlLen, const char **pAddress,
		size_t *pAddressLen, uint16_t *const pPort, const char **pPath, size_t *pPathLen)
{
	/* http-parser status. Initialized to 1 to signify failure. */
	int parserStatus = 1;
	struct http_parser_url urlParser;
	HTTPStatus_t httpStatus = HTTPSuccess;

	/* Sets all members in urlParser to 0. */
	http_parser_url_init(&urlParser);

	if ((pUrl == NULL) || (pAddress == NULL) || (pAddressLen == NULL)) {
		LogError(("NULL parameter passed to get_url_address()."));
		httpStatus = HTTPInvalidParameter;
	}

	if (httpStatus == HTTPSuccess) {
		parserStatus = http_parser_parse_url(pUrl, urlLen, 0, &urlParser);

		if (parserStatus != 0) {
			LogError(("Error parsing the input URL %.*s. Error code: %d.", (int32_t)urlLen, pUrl,
					parserStatus));
			httpStatus = HTTPParserInternalError;
		}
	}

	if (httpStatus == HTTPSuccess) {
		*pAddressLen = (size_t)(urlParser.field_data[UF_HOST].len);
		uint16_t querylen = (uint16_t)(urlParser.field_data[UF_QUERY].len);
		*pPathLen = (size_t)(urlParser.field_data[UF_PATH].len);
		*pPort = urlParser.port;
		if (urlParser.field_data[UF_QUERY].len > 0) {
			*pPathLen += (querylen + 1);
		}
		if (*pAddressLen == 0) {
			httpStatus = HTTPNoResponse;
			*pAddress = NULL;
		} else {
			*pAddress = &pUrl[urlParser.field_data[UF_HOST].off];
			*pPath = &pUrl[urlParser.field_data[UF_PATH].off];
		}
	}

	if (httpStatus != HTTPSuccess) {
		LogError(("Error parsing the address from URL %s. Error code %d", pUrl, httpStatus));
	}

	return httpStatus;
}

#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
static int skt_set_nonblocking(int socket, int on_off)
{
	int flags_orig, flags_new;

	// Get current socket flags; return if error.
	flags_orig = fcntl(socket, F_GETFL, 0);
	if (flags_orig < 0) return -1;

	// Adjust flags.
	if (on_off != 0)
		flags_new = flags_orig | O_NONBLOCK;
	else
		flags_new = flags_orig & ~O_NONBLOCK;

	// Set socket to blocking/nonblocking; return if error.
	if (fcntl(socket, F_SETFL, flags_new) < 0) {
		// Set flags back to where they were.
		fcntl(socket, F_SETFL, flags_orig);
		// And return.
		return -1;
	}
	return 0;
}
#endif

static void _ms_to_timeval(int timeout_ms, struct timeval *tv)
{
	if (timeout_ms == -1) {
		tv = NULL;
	}

	tv->tv_sec = timeout_ms / 1000;
	tv->tv_usec = (timeout_ms - (tv->tv_sec * 1000)) * 1000;
}

#ifdef PLAYER_SSL
int32_t _ssl_recv(NetworkContext_t *pNetworkContext, void *pBuffer, size_t bytesToRecv)
{
	int read_len = 0;
	int retry_cnt = 0;
	const uint32_t read_retry_count = _http_get_read_retry_count(pNetworkContext->read_retry_count);
	uint64_t recv_start_ms = lisa_os_get_tick_ms();
	int last_errno = 0;
	if (pNetworkContext->trickle_aborted) {
		return -1;
	}
#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
	uint32_t outside_cost_ms = pNetworkContext->last_recv_exit_ms ?
			(uint32_t)(recv_start_ms - pNetworkContext->last_recv_exit_ms) : 0;
#endif

	do {
		#if CONFIG_SAL_USING_POSIX
			if (!netdev_is_wifi()) {
		#else
			if (0) {
		#endif
			/* Use 4G module TCP recv for SSL transport */
			read_len = recv(pNetworkContext->mocked, pBuffer, bytesToRecv, 0);
			last_errno = read_len < 0 ? errno : 0;
			if (read_len < 0 && errno == EAGAIN) {
				lisa_thread_mdelay(10);
				retry_cnt++;
			} else {
				break;
			}
		} else {
			read_len = ze_transport_ssl_recv(&(pNetworkContext->ssl), pNetworkContext->mocked, pBuffer, bytesToRecv, 0);
			last_errno = read_len < 0 ? read_len : 0;
			if (read_len == MBEDTLS_ERR_SSL_TIMEOUT) {
				lisa_thread_mdelay(10);
				retry_cnt++;
			} else {
				break;
			}
		}
	} while (((uint32_t)retry_cnt < read_retry_count) &&
		!http_recv_is_cancelled(&pNetworkContext->end_retry));

	lisaplayer_http_received_hook(read_len);
	http_diag_recv(pNetworkContext, (int)bytesToRecv, read_len,
				(unsigned)retry_cnt, read_retry_count, read_retry_count,
				last_errno,
				(unsigned)(lisa_os_get_tick_ms() - recv_start_ms));
	if (pNetworkContext->trickle_aborted) {
		read_len = -1;
	}
#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
	uint64_t recv_end_ms = lisa_os_get_tick_ms();
	pNetworkContext->last_recv_exit_ms = recv_end_ms;
	LISA_LOGI(TAG, "read_len:%d,cost:%u ms,outside:%u ms", read_len,
			(unsigned int)(recv_end_ms - recv_start_ms), outside_cost_ms);
#endif
	return read_len;
}

int32_t _ssl_send(NetworkContext_t *pNetworkContext, const void *pBuffer, size_t bytesToSend)
{
	#if CONFIG_SAL_USING_POSIX
		if (!netdev_is_wifi()) {
	#else
		if (0) {
	#endif
		/* Use 4G module TCP send for SSL transport */
		return send(pNetworkContext->mocked, pBuffer, bytesToSend, 0);
	} else {
		int32_t ret = ze_transport_ssl_send(
				&(pNetworkContext->ssl), pNetworkContext->mocked, (char *)pBuffer, bytesToSend, 0);
		if (ret < 0) {
			LISA_PLY_LOGW(TAG, "transport send fail ret=%d len=%u", ret,
					(unsigned)bytesToSend);
		}
		return ret;
	}
}
#endif

int32_t _recv(NetworkContext_t *pNetworkContext, void *pBuffer, size_t bytesToRecv)
{
	int read_len = 0;
	const uint32_t read_retry_count = _http_get_read_retry_count(pNetworkContext->read_retry_count);
	const uint32_t poll_limit = http_recv_poll_limit(read_retry_count);
	uint32_t poll_count = 0;
	uint64_t recv_start_ms = lisa_os_get_tick_ms();
	int last_errno = 0;
	if (pNetworkContext->trickle_aborted) {
		return -1;
	}
#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
	uint32_t outside_cost_ms = pNetworkContext->last_recv_exit_ms ?
			(uint32_t)(recv_start_ms - pNetworkContext->last_recv_exit_ms) : 0;
#endif

	do {
		read_len = recv(pNetworkContext->mocked, pBuffer, bytesToRecv, 0);
		last_errno = read_len < 0 ? errno : 0;
		if (read_len < 0 && (errno == EWOULDBLOCK || errno == EINTR)) {
			poll_count++;
		} else {
			break;
		}
	} while (poll_count < poll_limit &&
		!http_recv_is_cancelled(&pNetworkContext->end_retry));

	lisaplayer_http_received_hook(read_len);
	http_diag_recv(pNetworkContext, (int)bytesToRecv, read_len,
				poll_count, read_retry_count, poll_limit, last_errno,
				(unsigned)(lisa_os_get_tick_ms() - recv_start_ms));
	if (pNetworkContext->trickle_aborted) {
		read_len = -1;
	}
#ifdef LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
	uint64_t recv_end_ms = lisa_os_get_tick_ms();
	pNetworkContext->last_recv_exit_ms = recv_end_ms;
	LISA_LOGI(TAG, "bytesToRecv:%d,read_len:%d,cost:%u ms,outside:%u ms",
			bytesToRecv, read_len,
			(unsigned int)(recv_end_ms - recv_start_ms), outside_cost_ms);
#endif

	return read_len;
}

/* 发送队列暂时不可用时在本次请求内重试，避免瞬态错误直接升级为 seek 失败。 */
static bool _send_errno_retryable(int error)
{
	if (error == EAGAIN || error == EWOULDBLOCK || error == EINTR ||
		error == EINPROGRESS || error == EALREADY) {
		return true;
	}
#ifdef ENAVAIL
	if (error == ENAVAIL) return true;
#endif
	return false;
}

int32_t _send(NetworkContext_t *pNetworkContext, const void *pBuffer, size_t bytesToSend)
{
	const uint64_t start_ms = lisa_os_get_tick_ms();
	uint32_t retry_count = 0U;
	int32_t ret;
	int last_errno = 0;

	for (;;) {
		ret = send(pNetworkContext->mocked, pBuffer, bytesToSend, 0);
		if (ret >= 0) break;

		last_errno = errno;
		if (!_send_errno_retryable(last_errno) ||
			lisa_os_get_tick_ms() - start_ms >= HTTP_SEND_RETRY_WINDOW_MS) {
			break;
		}
		retry_count++;
		lisa_thread_mdelay(HTTP_SEND_RETRY_DELAY_MS);
	}

	if (ret < 0) {
		LISA_PLY_LOGW(TAG, "send fail ret=%d errno=%d len=%u retry=%u", ret,
				last_errno, (unsigned)bytesToSend, (unsigned)retry_count);
	}
	return ret;
}

static int _set_socket_nonblocking(int socket, int on_off)
{
#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || \
	defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
	return skt_set_nonblocking(socket, on_off);
#else
	return ioctlsocket(socket, FIONBIO, &on_off);
#endif
}

/*
 * 重连路径使用可取消的非阻塞 connect。首次建链传入 NULL，保持原有
 * 阻塞连接行为；只有 stop/seek 可能并发到达的重连才进入轮询路径。
 */
static int _connect_socket_wait(int socket, const struct sockaddr *addr,
		int addr_len, const int *cancelled)
{
	if (!cancelled) {
		return connect(socket, addr, addr_len);
	}

	if (_set_socket_nonblocking(socket, 1) < 0) {
		return -1;
	}

	int ret = connect(socket, addr, addr_len);
	if (ret < 0 && errno != EINPROGRESS && errno != EWOULDBLOCK &&
		errno != EINTR && errno != EALREADY) {
		(void)_set_socket_nonblocking(socket, 0);
		return -1;
	}

	uint64_t start_ms = lisa_os_get_tick_ms();
	while (ret < 0) {
		if (http_recv_is_cancelled(cancelled)) {
			(void)_set_socket_nonblocking(socket, 0);
			return -1;
		}

		int so_error = 0;
		socklen_t error_len = sizeof(so_error);
		if (getsockopt(socket, SOL_SOCKET, SO_ERROR, &so_error, &error_len) < 0) {
			if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
				(void)_set_socket_nonblocking(socket, 0);
				return -1;
			}
		} else if (so_error == 0) {
			ret = 0;
			break;
		} else if (so_error != EINPROGRESS && so_error != EALREADY &&
			so_error != EAGAIN && so_error != EWOULDBLOCK &&
			so_error != ENOTCONN) {
			(void)_set_socket_nonblocking(socket, 0);
			return -1;
		}

		if (lisa_os_get_tick_ms() - start_ms >= HTTP_CONNECT_TIMEOUT_MS) {
			(void)_set_socket_nonblocking(socket, 0);
			return -1;
		}
		lisa_thread_mdelay(HTTP_RECV_POLL_TIMEOUT_MS);
	}

	return _set_socket_nonblocking(socket, 0);
}

#ifdef PLAYER_SSL
static int _connect_socket(const char *host, uint16_t port, bool use_ssl,
		ze_transport_ssl_t *ssl, const int *cancelled)
#else
static int _connect_socket(const char *host, uint16_t port, bool use_ssl,
		const int *cancelled)
#endif
{
	DNS_RESOLVE_FROM dns_from = DNS_RESOLVE_F_NONE;
	struct sockaddr remote_ip = {0};
	memset(&remote_ip, 0, sizeof(struct sockaddr));
	if (cancelled && http_recv_is_cancelled(cancelled)) {
		return -1;
	}

CONN_FAIL_DNS_CACHE_RETRY:
	if (cancelled && http_recv_is_cancelled(cancelled)) {
		return -1;
	}
	// if stream_host is not ip address, resolve it AF_INET,servername,&serveraddr.sin_addr
	if (inet_pton(AF_INET, host, &((struct sockaddr_in *)&remote_ip)->sin_addr) != 1) {
		if (dns_resolve(host, &remote_ip, &dns_from) < 0) {
			/* DNS failure is a transient network failure during route recovery. */
			LISA_PLY_LOGW(TAG, "dns resolve failed; caller may retry");
			LISA_PLY_LOGE(TAG, "dns parser fail");
			return -1;
		}
	}
	if (cancelled && http_recv_is_cancelled(cancelled)) {
		return -1;
	}

	if (port != 0) {
		LISA_PLY_LOGD(TAG, "connect socket with %d port", port);
	}

	((struct sockaddr_in *)&remote_ip)->sin_family = AF_INET;
#ifdef PLAYER_SSL
	if (use_ssl) {
		((struct sockaddr_in *)&remote_ip)->sin_port = htons((port != 0)? port:HTTPS_PORT);
	} else {
#endif
		((struct sockaddr_in *)&remote_ip)->sin_port = htons((port != 0)? port:HTTP_PORT);
#ifdef PLAYER_SSL
	}
#endif

	int tcp_socket;

	tcp_socket = socket(AF_INET, SOCK_STREAM, 0);
	if (tcp_socket < 0) {
		LISA_PLY_LOGE(TAG, "socket create failed\n");
		goto ERR_SOCKET;
	}

	int ret;

	// connect socket
#ifdef PLAYER_SSL
	if (use_ssl) {
		if (cancelled && http_recv_is_cancelled(cancelled)) {
			goto ERR_BLOCK;
		}
		#if CONFIG_SAL_USING_POSIX
			if (!netdev_is_wifi()) {
		#else
			if (0) {
		#endif
			/* 4G module: SSL handled by ML307 hardware, just connect */
			LISA_PLY_LOGD(TAG, "ssl %d connect (4G module SSL)...", tcp_socket);
			setsockopt(tcp_socket, SOL_SOCKET, SO_SSL_CONFIG, &use_ssl, sizeof(use_ssl));
			/* 重连传入取消标志时使用非阻塞轮询，避免 stop/seek 卡在 4G connect。 */
			ret = _connect_socket_wait(tcp_socket,
				(struct sockaddr *)(&remote_ip), sizeof(struct sockaddr), cancelled);
			if (cancelled && http_recv_is_cancelled(cancelled)) {
				goto ERR_BLOCK;
			}
			if (ret < 0) {
				LISA_PLY_LOGE(TAG, "4G SSL connect failed");
				delete_ip(host);
				if (dns_from == DNS_RESOLVE_F_CACHE) {
					dns_from = DNS_RESOLVE_F_NONE;
					memset(&remote_ip, 0, sizeof(struct sockaddr));
					closesocket(tcp_socket);
					LISA_PLY_LOGW(TAG, "use dns cache connect fail, delete cache and retry");
					goto CONN_FAIL_DNS_CACHE_RETRY;
				}
				goto ERR_BLOCK;
			}
			LISA_PLY_LOGD(TAG, "ssl %d connected (hardware SSL)", tcp_socket);
		} else {
			/* Standard platform: Use mbedtls for SSL */
			LISA_PLY_LOGD(TAG, "ssl %d connect...", tcp_socket);
			ret = ze_transport_ssl_connect_cancelable(ssl, tcp_socket, &remote_ip,
				sizeof(struct sockaddr), "desktop", cancelled, HTTP_CONNECT_TIMEOUT_MS);
			if (cancelled && http_recv_is_cancelled(cancelled)) {
				ze_transport_ssl_close(ssl, tcp_socket);
				goto ERR_BLOCK;
			}
			if (ret != 0) goto ERR_BLOCK;
			// set timeout for negotiate and recv
			ze_transport_ssl_set_recvtimeout(ssl, HTTPS_RECV_TIMEOUT);
			// negotiate
			LISA_PLY_LOGD(TAG, "ssl %d negotiate start", tcp_socket);
			ret = ze_transport_ssl_negotiate_cancelable(ssl, tcp_socket, "desktop",
				cancelled, HTTP_CONNECT_TIMEOUT_MS);
			if (cancelled && http_recv_is_cancelled(cancelled)) {
				ze_transport_ssl_close(ssl, tcp_socket);
				goto ERR_BLOCK;
			}
			if (ret != 0) {
				ze_transport_ssl_close(ssl, tcp_socket);
				delete_ip(host);
				if (dns_from == DNS_RESOLVE_F_CACHE) {
					// 重置参数
					dns_from = DNS_RESOLVE_F_NONE;
					memset(&remote_ip, 0, sizeof(struct sockaddr));
					// 释放socket
					closesocket(tcp_socket);
					LISA_PLY_LOGW(TAG, "use dns cache connect fail, delete cache and retry");
					goto CONN_FAIL_DNS_CACHE_RETRY;
				}
				LISA_PLY_LOGE(TAG, "connect %d socket failed", tcp_socket);
				goto ERR_BLOCK;
			}
			LISA_PLY_LOGD(TAG, "ssl %d negotiate end", tcp_socket);
		}
	} else {
#endif
		struct timeval tv = {0};
		_ms_to_timeval(HTTP_RECV_POLL_TIMEOUT_MS, &tv);

		/* Standard platform: Set non-blocking mode for connection timeout */
	#ifdef PLAYER_SUPPORT_SET_CONNECT_TIMEOUT
		// 先设置为非阻塞模式
		int non_blocked = 0;
	#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
		ret = skt_set_nonblocking(tcp_socket, non_blocked);
	#else
		ret = ioctlsocket(tcp_socket, FIONBIO, &non_blocked);
	#endif
		if (ret < 0) {
			LISA_PLY_LOGE(TAG, "set %d socket non block mode fail %d", tcp_socket, ret);
			goto ERR_BLOCK;
		}
	#endif
		setsockopt(tcp_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		_ms_to_timeval(HTTP_RECV_RETRY_WINDOW_MS, &tv);
		setsockopt(tcp_socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		ret = _connect_socket_wait(tcp_socket, (struct sockaddr *)(&remote_ip),
					sizeof(struct sockaddr), cancelled);
		if (ret < 0) {
			LISA_PLY_LOGE(TAG, "connect %d socket timeout %d", tcp_socket, ret);
			delete_ip(host);
			goto ERR_BLOCK;
		}
	#ifdef PLAYER_SUPPORT_SET_CONNECT_TIMEOUT
		non_blocked = 0;
	#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
		ret = skt_set_nonblocking(tcp_socket, non_blocked);
	#else
		ret = ioctlsocket(tcp_socket, FIONBIO, &non_blocked);
	#endif
		if (ret < 0) {
			LISA_PLY_LOGE(TAG, "set %d socket block mode fail %d", tcp_socket, ret);
			goto ERR_BLOCK;
		}
	#else
		if (ret != 0) {
			LISA_PLY_LOGE(TAG, "connect %d socket fail %d", tcp_socket, ret);
			goto ERR_BLOCK;
		}
	#endif
#ifdef PLAYER_SSL
	}
#endif

	lisaplayer_http_connected_hook();

	return tcp_socket;
ERR_BLOCK:

	closesocket(tcp_socket);
ERR_SOCKET:
	return -1;
}

static void _set_audio_abortive_close(int tcp_socket)
{
#if defined(ARCS_PLATFORM) && defined(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_ABORTIVE_CLOSE) && \
	CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_ABORTIVE_CLOSE
	/* Called by the transport owner during close, not by the UI cancel path. */
	const struct linger abortive = {1, 0};
	if (setsockopt(tcp_socket, SOL_SOCKET, SO_LINGER, &abortive, sizeof(abortive)) != 0) {
		LISA_PLY_LOGW(TAG, "audio abortive close setup failed: %d", errno);
	}
#else
	(void)tcp_socket;
#endif
}

#ifdef PLAYER_SSL
static void _close_socket(int tcp_socket, ze_transport_ssl_t *ssl, bool use_ssl)
{
	LISA_PLY_LOGD(TAG, "close in");
	if (tcp_socket < 0) return;
	/* Standard platform: Close SSL context first, then socket */
	if (use_ssl) {
		ze_transport_ssl_close(ssl, tcp_socket);
	}
	_set_audio_abortive_close(tcp_socket);
	closesocket(tcp_socket);

	LISA_PLY_LOGD(TAG, "close out");
}
#else
static void _close_socket(int tcp_socket, bool use_ssl)
{
	LISA_PLY_LOGD(TAG, "close in");
	if (tcp_socket < 0) return;
	_set_audio_abortive_close(tcp_socket);
	closesocket(tcp_socket);
	LISA_PLY_LOGD(TAG, "close out");
}
#endif

static bool _check_html(char *resp)
{
	if (resp[0] == HTML_TAG || resp[0] == JSON_TAG) {
		return true;
	}
	return false;
}

static bool _check_audio(char *resp)
{
	return false;
}

static int _add_header(HTTPRequestHeaders_t *req_header, char *headers, uint32_t length)
{
	if (!headers || length <= 0) return 0;
	int ret = 0;
	char *http_headers = headers;
	char *header_name = NULL;
	char *header_value = NULL;
	char *headers_end = http_headers + length;
	char *ptr = NULL;
	uint32_t header_name_len = 0;
	uint32_t header_val_len = 0;

	do {
		header_name = http_headers;
		if ((ptr = strstr(http_headers, ":")) != NULL) {
			header_name_len = ptr - header_name;
		} else {
			LISA_PLY_LOGE(TAG, "check header error");
			ret = -1;
			break;
		}
		http_headers = ptr + 1;
		header_value = http_headers;
		if ((ptr = strstr(http_headers, "&")) != NULL) {
			header_val_len = ptr - header_value;
		} else {
			header_val_len = headers_end - header_value;
		}
		if (ptr != NULL)
			http_headers = ptr + 1;
		else
			http_headers = NULL;

		HTTPStatus_t status = HTTPClient_AddHeader(
				req_header, header_name, header_name_len, header_value, header_val_len);
		if (status != HTTPSuccess) {
			LISA_PLY_LOGE(TAG, "add header error name %.*s value %.*s", header_name_len,
					header_name, header_val_len, header_value);
			return -1;
		}
		if (http_headers == NULL) break;

	} while (1);

	return ret;
}

static int _http_client_connect(NetContext *c, const char *url, const char *header, int header_len)
{
	if (!c || !url) return -1;
	HTTPStatus_t http_status = HTTPSuccess;
	c->last_http_status = HTTPSuccess;
	const char *address = NULL;
	const char *out_path = NULL;
	uint16_t port = 0;
	size_t host_len;
	size_t path_len;
	http_status = _get_url_address(url, strlen(url), &address, &host_len, &port, &out_path, &path_len);
	if (http_status != HTTPSuccess) {
		LISA_PLY_LOGE(TAG, "get url address failed\n");
		return AVERROR_OPEN_FAIL;
	}
	c->port = port;

	// get host
	char *host = NET_MALLOC(host_len + 1);
	if (!host) {
		LISA_PLY_LOGE(TAG, "http connect failed because malloc host failed\n");
		return AVERROR_OPEN_FAIL;
	}
	memcpy(host, address, host_len);
	host[host_len] = '\0';

	// get path
	char *path = NET_MALLOC(path_len + 1);
	if (!path) {
		LISA_PLY_LOGE(TAG, "http connect failed because malloc path failed\n");
		NET_FREE(host);
		return AVERROR_OPEN_FAIL;
	}
	memcpy(path, out_path, path_len);
	path[path_len] = '\0';

	LISA_PLY_LOGD(TAG, "host: %s, port: %d, path: %s", host, port, path);

	// get ip
	bool use_ssl = false;

	c->use_ssl = use_ssl;
	NetworkContext_t *net_context = NET_CALLOC(1, sizeof(NetworkContext_t));
	if (!net_context) {
		LISA_PLY_LOGE(TAG, "malloc net_context failed\n");
		goto ERR_SOCKET;
	}
#ifdef PLAYER_SSL
	int tcp_socket = _connect_socket((const char *)host, port, use_ssl,
			&(net_context->ssl), NULL);
#else
	int tcp_socket = _connect_socket((const char *)host, port, use_ssl, NULL);
#endif
	if (tcp_socket < 0) {
		c->last_http_status = HTTPNetworkError;
		// 原始链接是HTTP, 则直接用HTTP重试
		if (strncmp(url, "http:", 5) == 0) {
			use_ssl = false;
			c->use_ssl = use_ssl;
			LISA_PLY_LOGI(TAG, "connect socket retry by http");
			tcp_socket = _connect_socket((const char *)host, port, use_ssl,
					&(net_context->ssl), NULL);
			if (tcp_socket < 0) {
				c->last_http_status = HTTPNetworkError;
				LISA_PLY_LOGE(TAG, "connect socket fail by http");
				goto ERR_SOCKET;
			}
		} else {
#ifdef PLAYER_SSL
			use_ssl = true;
			c->use_ssl = use_ssl;
			LISA_PLY_LOGI(TAG, "connect socket retry by ssl");
			tcp_socket = _connect_socket((const char *)host, port, use_ssl,
					&(net_context->ssl), NULL);
			if (tcp_socket < 0) {
				LISA_PLY_LOGE(TAG, "connect socket fail by ssl");
				goto ERR_SOCKET;
			}
#endif
		}
	}
	net_context->mocked = tcp_socket;
	http_recv_clear_cancel(&net_context->end_retry);
	net_context->read_retry_count = _http_get_read_retry_count(c->read_retry_count);

	// add headers and reqestinfo
	HTTPRequestHeaders_t req_header = {0};
	req_header.pBuffer = (uint8_t *)c->header_buffer;
	req_header.bufferLen = HEADER_MAX_LEN;
	HTTPRequestInfo_t *req_info = NET_CALLOC(1, sizeof(HTTPRequestInfo_t));
	if (!req_info) {
		LISA_PLY_LOGE(TAG, "malloc req info failed\n");
		goto ERR_MALLOC_REQ;
	}

	req_info->pMethod = HTTP_METHOD_GET;
	req_info->methodLen = sizeof(HTTP_METHOD_GET) - 1U;
	req_info->pPath = path;
	req_info->pathLen = path_len;
	req_info->pHost = host;
	req_info->hostLen = host_len;
	req_info->reqFlags |= HTTP_REQUEST_KEEP_ALIVE_FLAG;
	c->req_info = req_info;

	http_status = HTTPClient_InitializeRequestHeaders(&req_header, req_info);
	if (http_status != HTTPSuccess) {
		LISA_PLY_LOGE(TAG, "init header failed error \n");
		goto ERR_MALLOC_TRANS;
	}

	if (_add_header(&req_header, (char *)header, header_len) != 0) {
		LISA_PLY_LOGE(TAG, "add header error");
		goto ERR_MALLOC_TRANS;
	}

	// send header request get content len
	TransportInterface_t *trans_info = NET_CALLOC(1, sizeof(TransportInterface_t));
	if (!trans_info) {
		LISA_PLY_LOGE(TAG, "malloc transport interface failed\n");
		goto ERR_MALLOC_TRANS;
	}

	trans_info->pNetworkContext = net_context;
#ifdef PLAYER_SSL
	if (use_ssl) {
		trans_info->recv = _ssl_recv;
		trans_info->send = _ssl_send;
	} else {
#endif
		trans_info->recv = _recv;
		trans_info->send = _send;
#ifdef PLAYER_SSL
	}
#endif
	c->trans_info = trans_info;
	HTTPResponse_t *response = NET_CALLOC(1, sizeof(HTTPResponse_t));
	if (!response) {
		LISA_PLY_LOGE(TAG, "malloc response failed\n");
		goto ERR_MALLOC_RESP;
	}

	response->pBuffer = (uint8_t *)NET_CALLOC(1, HEADER_MAX_LEN);
	if (!response->pBuffer) {
		LISA_PLY_LOGE(TAG, "malloc response buf failed\n");
		goto ERR_MALLOC_RESP_BUF;
	}

	response->bufferLen = HEADER_MAX_LEN;

	// http header request
	LISA_PLY_LOGD(TAG, "http send...");
	http_status = HTTPClient_Send(trans_info, &req_header, NULL, 0, response,
			HTTP_SEND_STREAMING_RESPONSE_FLAG);
	if (http_status != HTTPSuccess) {
		c->last_http_status = http_status;
		LISA_PLY_LOGE(TAG, "http send failed stage=initial status=%d socket=%d",
				(int)http_status, tcp_socket);
		goto ERR_ADD_HEADER;
	}

CHECK_RESP:
	if (response->statusCode == 301 || response->statusCode == 302) {
		LISA_PLY_LOGI(TAG, "redirect url %d", response->statusCode);
		char *location = NULL;
		int len = 0;
		http_status = HTTPClient_ReadHeader(response, HEADER_TRANSFER_LOCATION,
				HEADER_TRANSFER_LOCATION_LEN, (const char **)&location, (size_t *)&len);
		if (http_status == HTTPSuccess) {
			_close_socket(tcp_socket, &(net_context->ssl), use_ssl);
			tcp_socket = -1;

			http_status = _get_url_address(location, len, &address, &host_len, &port, &out_path, &path_len);
			if (http_status != HTTPSuccess) {
				LISA_PLY_LOGE(TAG, "get url address failed\n");
				goto ERR_ADD_HEADER;
			}
			c->port = port;

			// get host
			lisa_mem_free(host);
			host = NULL;
			host = NET_MALLOC(host_len + 1);
			if (!host) {
				LISA_PLY_LOGE(TAG, "http connect failed because malloc host failed\n");
				goto ERR_ADD_HEADER;
			}
			memcpy(host, address, host_len);
			host[host_len] = '\0';

			// get path
			if (path) {
				lisa_mem_free(path);
				path = NULL;
			}
			path = NET_MALLOC(path_len + 1);
			if (!path) {
				LISA_PLY_LOGE(TAG, "http connect failed because malloc path failed\n");
				goto ERR_ADD_HEADER;
			}
			memcpy(path, out_path, path_len);
			path[path_len] = '\0';

			req_info->pPath = path;
			req_info->pathLen = path_len;
			req_info->pHost = host;
			req_info->hostLen = host_len;

			LISA_PLY_LOGI(TAG, "new location, host: %s, path: %s", host, path);

			// check use ssl
			if (strncmp(location, "https", 5) == 0) {
				use_ssl = true;
			} else {
				use_ssl = false;
			}
			c->use_ssl = use_ssl;
			// connect retry
			goto CONNECT_RETRY;
		} else if (http_status == HTTPInvalidResponse) {
			LISA_PLY_LOGE(TAG, "status code 301 get Location failed: %d", http_status);
			goto ERR_ADD_HEADER;
		}
	}
	// parser http response
	LISA_PLY_LOGD(TAG, "content len: %d, body len: %d", response->contentLength, response->bodyLen);

	lisaplayer_http_recv1frame_hook(response->bodyLen);

	if (response->contentLength <= 0) {
		c->seekable = false;
		c->filesize = -1;
		net_context->trickle_guard_enable = true;
		net_context->trickle_low_ms = 0U;
		net_context->trickle_low_windows = 0U;
		net_context->trickle_aborted = false;
		char *transfer = NULL;
		int len = 0;
		http_status = HTTPClient_ReadHeader(response, HEADER_TRANSFER_ENCODING,
				HEADER_TRANSFER_ENCODING_LEN, (const char **)&transfer, (size_t *)&len);
		if (http_status == HTTPSuccess) {
			response->chunked = 1;
		} else if (http_status == HTTPInvalidResponse) {
			LISA_PLY_LOGE(TAG, "read %s header error: %d", HEADER_TRANSFER_ENCODING, http_status);
			goto ERR_ADD_HEADER;
		}
	} else {
		c->filesize = response->contentLength;
		net_context->trickle_guard_enable = false;
		net_context->trickle_low_ms = 0U;
		net_context->trickle_low_windows = 0U;
		net_context->trickle_aborted = false;
		char *header_range = NULL;
		int len = 0;
		http_status = HTTPClient_ReadHeader(response, HEADER_TRANSFER_RANGE,
				HEADER_TRANSFER_RANGE_LEN, (const char **)&header_range, (size_t *)&len);
		c->seekable = true;
	}

#ifdef PLAYER_SSL
	if (response->pBody == NULL)
	{
		LISA_PLY_LOGE(TAG, "response body invalid, content len: %d, eof: %d !!!",
							response->contentLength,
							response->eof);
		goto ERR_ADD_HEADER;
	}

	// LISA_PLY_LOGD(TAG, "response body: %s", response->pBody);

	if (_check_html((char *)response->pBody) && !_check_audio((char *)response->pBody)) {
		if (use_ssl == true) {
			LISA_PLY_LOGE(TAG, "not audio");
			goto ERR_ADD_HEADER;
		}
		// 强制使用https
		use_ssl = true;
		// 原始连接如果是https重试，如果是http不处理
		LISA_PLY_LOGI(TAG, "check audio retry");
		c->use_ssl = true;
		_close_socket(tcp_socket, &(net_context->ssl), use_ssl);
		tcp_socket = -1;

CONNECT_RETRY:
		tcp_socket = _connect_socket((const char *)host, port, use_ssl,
				&(net_context->ssl), NULL);
		if (tcp_socket < 0) {
			LISA_PLY_LOGE(TAG, "connect socket failed\n");
			goto ERR_ADD_HEADER;
		}

		LISA_PLY_LOGD(TAG, "connect retry socket %d", tcp_socket);
		trans_info->pNetworkContext->mocked = tcp_socket;

		http_status = HTTPClient_InitializeRequestHeaders(&req_header, req_info);
		if (http_status != HTTPSuccess) {
			LISA_PLY_LOGE(TAG, "init header failed error \n");
			goto ERR_ADD_HEADER;
		}
		if (_add_header(&req_header, (char *)header, header_len) != 0) {
			LISA_PLY_LOGE(TAG, "add header error");
			goto ERR_ADD_HEADER;
		}

		if (use_ssl) {
			LISA_PLY_LOGD(TAG, "https send...");
			trans_info->recv = _ssl_recv;
			trans_info->send = _ssl_send;
		} else {
			LISA_PLY_LOGD(TAG, "http send...");
			trans_info->recv = _recv;
			trans_info->send = _send;
		}

		response->eof = 0;
		http_status = HTTPClient_Send(trans_info, &req_header, NULL, 0, response,
				HTTP_SEND_STREAMING_RESPONSE_FLAG);
		if (http_status != HTTPSuccess) {
			c->last_http_status = http_status;
			LISA_PLY_LOGE(TAG, "http send failed stage=retry status=%d socket=%d",
					(int)http_status, tcp_socket);
			goto ERR_ADD_HEADER;
		}
		goto CHECK_RESP;
	}
#endif
	c->response = response;

	return 0;

ERR_ADD_HEADER:
	NET_FREE(response->pBuffer);
ERR_MALLOC_RESP_BUF:
	NET_FREE(response);
	c->response = NULL;
ERR_MALLOC_RESP:
	NET_FREE(trans_info);
	c->trans_info = NULL;
ERR_MALLOC_TRANS:
	NET_FREE(req_info);
	c->req_info = NULL;
ERR_MALLOC_REQ:
#ifdef PLAYER_SSL
	_close_socket(tcp_socket, &(net_context->ssl), use_ssl);
#else
	_close_socket(tcp_socket, use_ssl);
#endif
ERR_SOCKET:
	if (net_context) {
		NET_FREE(net_context);
	}
	NET_FREE(path);
	NET_FREE(host);
	return -1;
}

static int _http_client_close(NetContext *c)
{
	if (c->trans_info && c->trans_info->pNetworkContext) {
		http_probe_speed_summary(c->trans_info->pNetworkContext);
		if (c->trans_info->pNetworkContext->mocked >= 0) {
#ifdef PLAYER_SSL
			_close_socket(c->trans_info->pNetworkContext->mocked,
					&(c->trans_info->pNetworkContext->ssl), c->use_ssl);
#else
			_close_socket(c->trans_info->pNetworkContext->mocked, c->use_ssl);
#endif
			c->trans_info->pNetworkContext->mocked = -1;
		}
	}
	return 0;
}

static int _http_client_destory(NetContext *c)
{
	if (c->response) {
		if (c->response->pBuffer) {
			NET_FREE(c->response->pBuffer);
			c->response->pBuffer = NULL;
		}
		NET_FREE(c->response);
		c->response = NULL;
	}
	if (c->trans_info) {
		if (c->trans_info->pNetworkContext) {
			NET_FREE(c->trans_info->pNetworkContext);
			c->trans_info->pNetworkContext = NULL;
		}
		NET_FREE(c->trans_info);
		c->trans_info = NULL;
	}
	if (c->req_info) {
		if (c->req_info->pPath) {
			NET_FREE((void *)(c->req_info->pPath));
			c->req_info->pPath = NULL;
		}
		if (c->req_info->pHost) {
			NET_FREE((void *)(c->req_info->pHost));
			c->req_info->pHost = NULL;
		}
		NET_FREE(c->req_info);
		c->req_info = NULL;
	}
	c->filesize = 0;
	c->pos = 0;
	c->use_ssl = false;
	return 0;
}

static int _http_client_read(NetContext *c, int size)
{
	if (!c->trans_info) return -1;
	if (c->response->eof) return 0;
	c->response->bufferLen = size;
	HTTPStatus_t http_status = HTTPClient_Recv(c->trans_info, c->response);
	if (http_status != HTTPSuccess) {
		return -1;
	}
	return c->response->bufferLen;
}

static int _http_open_retry(NetContext *c, int64_t pos) {
	if (!c || !c->trans_info || !c->trans_info->pNetworkContext ||
		!c->req_info || !c->response ||
		http_recv_is_cancelled(&c->trans_info->pNetworkContext->end_retry)) {
		LISA_PLY_LOGW(TAG, "retry fail stage=state pos=%lld", (long long)pos);
		return -1;
	}

	_http_client_close(c);
	/*
	 * 不要在重连入口清除 end_retry。stop/seek 可能刚刚设置取消标志，
	 * 若这里把它清零，后续 connect/send 会重新进入不可取消的重连流程。
	 */
	if (http_recv_is_cancelled(&c->trans_info->pNetworkContext->end_retry)) {
		LISA_PLY_LOGW(TAG, "retry fail stage=cancel pos=%lld", (long long)pos);
		return -1;
	}
	c->response->eof = 0;
	c->resp_read_len = 0;
	// connect socket
	int tcp_socket =
#ifdef PLAYER_SSL
			_connect_socket(c->req_info->pHost, c->port, c->use_ssl,
				&(c->trans_info->pNetworkContext->ssl),
				&c->trans_info->pNetworkContext->end_retry);
#else
		_connect_socket(c->req_info->pHost, c->port, c->use_ssl,
			&c->trans_info->pNetworkContext->end_retry);
#endif
	if (tcp_socket < 0) {
		LISA_PLY_LOGW(TAG, "retry fail stage=connect pos=%lld", (long long)pos);
		return -1;
	}
	c->trans_info->pNetworkContext->mocked = tcp_socket;
	if (http_recv_is_cancelled(&c->trans_info->pNetworkContext->end_retry)) {
		_http_client_close(c);
		LISA_PLY_LOGW(TAG, "retry fail stage=cancel pos=%lld", (long long)pos);
		return -1;
	}
	c->trans_info->pNetworkContext->read_retry_count = _http_get_read_retry_count(c->read_retry_count);

	// add header
	HTTPRequestHeaders_t req_header = {0};
	req_header.pBuffer = (uint8_t *)c->header_buffer;
	req_header.bufferLen = HEADER_MAX_LEN;
	HTTPStatus_t http_status = HTTPSuccess;
	http_status = HTTPClient_InitializeRequestHeaders(&req_header, c->req_info);
	if (http_status != HTTPSuccess) {
		LISA_PLY_LOGW(TAG, "retry fail stage=header_init pos=%lld status=%d",
				(long long)pos, http_status);
		return -1;
	}
	http_status = HTTPClient_AddRangeHeader(&req_header, pos, c->filesize - 1);
	if (http_status != HTTPSuccess) {
		LISA_PLY_LOGW(TAG, "retry fail stage=range pos=%lld status=%d",
				(long long)pos, http_status);
		return -1;
	}

	if (_add_header(&req_header, c->headers, c->header_len) != 0) {
		LISA_PLY_LOGE(TAG, "add header error");
		LISA_PLY_LOGW(TAG, "retry fail stage=header_add pos=%lld", (long long)pos);
		return -1;
	}

	c->response->bufferLen = HEADER_MAX_LEN;
	// send request
	if (http_recv_is_cancelled(&c->trans_info->pNetworkContext->end_retry)) {
		_http_client_close(c);
		LISA_PLY_LOGW(TAG, "retry fail stage=cancel pos=%lld", (long long)pos);
		return -1;
	}
	http_status = HTTPClient_Send(c->trans_info, &req_header, NULL, 0, c->response,
			HTTP_SEND_STREAMING_RESPONSE_FLAG);
	if (http_status != HTTPSuccess) {
		/* 请求发送失败时丢弃当前 socket，下一次重连必须从干净连接开始。 */
		_http_client_close(c);
		LISA_PLY_LOGW(TAG, "retry fail stage=send pos=%lld status=%d",
				(long long)pos, http_status);
		return -1;
	}
	if (http_recv_is_cancelled(&c->trans_info->pNetworkContext->end_retry)) {
		_http_client_close(c);
		LISA_PLY_LOGW(TAG, "retry fail stage=cancel pos=%lld", (long long)pos);
		return -1;
	}
	c->pos = pos;
	return 0;
}

static int _http_client_seek(NetContext *c, int64_t pos, int whence)
{
	if (!c || !c->response || !c->trans_info ||
		!c->trans_info->pNetworkContext) return -1;
	if (c->response->bodyLen > 0) {
		const int64_t end_pos = c->pos - 1 + c->response->bodyLen;
		const int64_t start_pos = c->pos - c->resp_read_len;
		if (pos <= end_pos && pos >= start_pos) {
			c->resp_read_len = pos - start_pos;
			c->response->bodyLen = end_pos + 1 - pos;
			c->pos = pos;
			return pos;
		}
	} else {
		int64_t read_pos = c->pos;
		int64_t start_pos = read_pos - c->response->bufferLen;
		start_pos = start_pos < 0 ? 0 : start_pos;
		const int64_t end_pos = c->pos - 1;
		if (pos <= end_pos && pos >= start_pos) {
			if (pos - start_pos >= 0) {
				if (c->response->headersLen <= 0) {
					memmove(c->response->pBuffer, c->response->pBuffer + pos - start_pos,
							end_pos + 1 - pos);
					c->response->pBody = c->response->pBuffer;
				} else {
					c->response->pBody = c->response->pBody + pos;
				}
				c->response->bodyLen = end_pos + 1 - pos;
				c->resp_read_len = 0;
			}
			c->pos = pos;
			return pos;
		}
	}
	if (c->filesize <= 0 || !c->seekable) {
		LISA_PLY_LOGW(TAG, "seek reject pos=%lld size=%ld can=%d",
				(long long)pos, c->filesize, c->seekable);
		return -1;
	}
	/* pre_close 会取消底层传输；显式 seek 要建立新的 Range 请求，重连前清除取消状态。 */
	http_recv_clear_cancel(&c->trans_info->pNetworkContext->end_retry);
	if (_http_open_retry(c, pos) < 0) {
		LISA_PLY_LOGW(TAG, "seek reopen fail pos=%lld cancel=%d",
				(long long)pos,
				http_recv_is_cancelled(&c->trans_info->pNetworkContext->end_retry));
		return -1;
	}

	return pos;
}

static int http_open(URLContext *h, const char *url, int flags)
{
	NetContext *c = h->priv_data;
	int ret = AVERROR_OPEN_FAIL;
	unsigned int attempt;

	(void)flags;
	if (h->http_read_retry_count > 0) {
		c->read_retry_count = h->http_read_retry_count;
	} else if (c->read_retry_count == 0) {
		c->read_retry_count = READ_RETRY_CNT;
	}
	if (!c->header_buffer) {
		c->header_buffer = NET_MALLOC(HEADER_MAX_LEN);
		if (!c->header_buffer) {
			return AVERROR_OPEN_FAIL;
		}
	} else {
		return AVERROR_OPEN_FAIL;
	}
	if (h->param && h->param_len > 0) {
		c->headers = NET_MALLOC(h->param_len + 1);
		memcpy(c->headers, h->param, h->param_len);
		c->headers[h->param_len] = '\0';
		c->header_len = h->param_len;
	}
	for (attempt = 0U; attempt < HTTP_OPEN_MAX_ATTEMPTS; attempt++) {
		ret = _http_client_connect(c, url, c->headers, c->header_len);
		if (ret == 0) {
			c->pos = 0;
			c->resp_read_len = 0;
			return AVERROR_OK;
		}

		if (c->last_http_status != HTTPNetworkError ||
			attempt + 1U >= HTTP_OPEN_MAX_ATTEMPTS) {
			break;
		}

		/* A wake-time route/DNS transition can lose the first response. Drop
		 * the cached address and retry with a newly connected socket. */
		LISA_PLY_LOGW(TAG, "http open network error; retry %u/%u after %u ms",
				(unsigned)(attempt + 1U), (unsigned)HTTP_OPEN_MAX_ATTEMPTS,
				(unsigned)HTTP_OPEN_RETRY_DELAY_MS);
		dns_clear_cache();
		lisa_thread_mdelay(HTTP_OPEN_RETRY_DELAY_MS);
	}

	return AVERROR_OPEN_FAIL;
}

static int http_open_retry(URLContext *h, int64_t pos)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	return _http_open_retry(c, pos);
}

static int http_read(URLContext *h, unsigned char *buf, int size)
{
	NetContext *c = h->priv_data;
	if (!c->response) return -1;
	if (c->response->eof) {
		if (c->response->bodyLen > 0) {
			LISA_PLY_LOGI(TAG, "http reach end %d %d by eof", size, c->response->bodyLen);
			int read_len = 0;
			if (size < c->response->bodyLen) {
				memcpy(buf, (c->response->pBody + c->resp_read_len), size);
				c->response->bodyLen -= size;
				c->resp_read_len += size;
				read_len += size;
				c->pos += read_len;
				return read_len;
			} else {
				memcpy(buf, (c->response->pBody + c->resp_read_len), c->response->bodyLen);
				c->resp_read_len += c->response->bodyLen;
				read_len += c->response->bodyLen;
				c->response->bodyLen = 0;
				c->pos += read_len;
				return read_len;
			}
		}
		return 0;
	}
	if (c->filesize > 0) {
		size = MIN(size, c->filesize - c->pos);
		if (size <= 0) return 0;
	}
	int read_len = 0;
	if (size <= c->response->bodyLen) {
		memcpy(buf, (c->response->pBody + c->resp_read_len), size);
		c->response->bodyLen -= size;
		c->resp_read_len += size;
		read_len += size;
	} else if (c->response->bodyLen > 0) {
		c->response->headersLen = 0;
		memcpy(buf, c->response->pBody + c->resp_read_len, c->response->bodyLen);
		read_len += c->response->bodyLen;
		c->resp_read_len = 0;
		const int left_body_len = c->response->bodyLen;
		const int read_total_len = size - left_body_len;
		c->response->bodyLen = 0;
		int current_size = 0;
		int left_size = read_total_len;
		while (current_size < read_total_len) {
			int read_buffer_size = MIN(left_size, HEADER_MAX_LEN);
			int result = _http_client_read(c, read_buffer_size);
			if (result > 0) {
				const int min_len = MIN(result, read_buffer_size);
				memcpy(buf + left_body_len + current_size, c->response->pBuffer, min_len);
				current_size += min_len;
				left_size -= min_len;
				read_len += min_len;
			} else {
				LISA_PLY_LOGD(TAG, "[%d] http read end %d, eof: %d",
				                __LINE__, result, c->response->eof);
				/* Preserve bytes already copied from this response.  Returning the
				 * later socket error would make http_retry reopen from the old
				 * offset and either drop or duplicate the partial payload. */
				if (read_len > 0) {
					if (read_len > HEADER_MAX_LEN) {
						memcpy(c->response->pBuffer, buf + (read_len - HEADER_MAX_LEN), HEADER_MAX_LEN);
						c->response->bufferLen = HEADER_MAX_LEN;
					} else if (c->response->bodyLen == 0) {
						memcpy(c->response->pBuffer, buf, read_len);
						c->response->bufferLen = read_len;
					}
					c->pos += read_len;
					return read_len;
				}
				return result;
			}
			if (result < read_buffer_size) {
				LISA_PLY_LOGD(TAG, "[%d] result: %d, read_buffer_size: %d, eof: %d",
					                __LINE__, result, read_buffer_size, c->response->eof);
				break;
			} else if (result > read_buffer_size) {
				LISA_PLY_LOGD(TAG, "[%d] result: %d, read_buffer_size: %d, eof: %d",
					                __LINE__, result, read_buffer_size, c->response->eof);
				c->response->pBody = c->response->pBuffer;
				c->response->bodyLen = result - read_buffer_size;
				c->resp_read_len = current_size;
				break;
			}
		}
		if (read_len > HEADER_MAX_LEN) {
			memcpy(c->response->pBuffer, buf + (read_len - HEADER_MAX_LEN), HEADER_MAX_LEN);
			c->response->bufferLen = HEADER_MAX_LEN;
		} else if (read_len > 0 && c->response->bodyLen == 0) {
			memcpy(c->response->pBuffer, buf, read_len);
			c->response->bufferLen = read_len;
		}

	} else {
		c->response->headersLen = 0;
		int current_size = 0;
		int left_size = size;
		while (current_size < size) {
			int read_buffer_size = MIN(left_size, HEADER_MAX_LEN);
			int result = _http_client_read(c, read_buffer_size);
			const int min_len = MIN(result, read_buffer_size);
			if (result > 0) {
				memcpy(buf + current_size, c->response->pBuffer, min_len);
				current_size += min_len;
				left_size -= min_len;
				read_len += min_len;
			} else {
				LISA_PLY_LOGD(TAG, "[%d] http read end %d, eof: %d",
				                __LINE__, result, c->response->eof);
				if (read_len > 0) {
					if (read_len > HEADER_MAX_LEN) {
						memcpy(c->response->pBuffer, buf + (read_len - HEADER_MAX_LEN), HEADER_MAX_LEN);
						c->response->bufferLen = HEADER_MAX_LEN;
					} else if (c->response->bodyLen == 0) {
						memcpy(c->response->pBuffer, buf, read_len);
						c->response->bufferLen = read_len;
					}
					c->pos += read_len;
					return read_len;
				}
				return result;
			}
			if (result < read_buffer_size) {
				LISA_PLY_LOGD(TAG, "[%d] result: %d, read_buffer_size: %d, eof: %d",
					                __LINE__, result, read_buffer_size, c->response->eof);
				break;
			} else if (result > read_buffer_size) {
				LISA_PLY_LOGD(TAG, "[%d] result: %d, read_buffer_size: %d, eof: %d",
					               __LINE__, result, read_buffer_size, c->response->eof);
				c->response->bodyLen = result - read_buffer_size;
				c->resp_read_len = current_size;
				c->response->pBody = c->response->pBuffer;
				break;
			}
		}
		if (read_len > HEADER_MAX_LEN) {
			memcpy(c->response->pBuffer, buf + (read_len - HEADER_MAX_LEN), HEADER_MAX_LEN);
			c->response->bufferLen = HEADER_MAX_LEN;
		} else if (read_len > 0 && c->response->bodyLen == 0) {
			memcpy(c->response->pBuffer, buf, read_len);
			c->response->bufferLen = read_len;
		}
	}
	c->pos += read_len;
	return read_len;
}

static int64_t http_seek(URLContext *h, int64_t pos, int whence)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	return _http_client_seek(c, pos, whence);
}

static int network_get_handle(URLContext *h)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	return c->socket;
}

static long network_get_size(URLContext *h)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	return c->filesize;
}

static long network_get_pos(URLContext *h)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	return c->pos;
}

static int network_seekable(URLContext *h)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	return c->seekable;
}

static int http_close(URLContext *h)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;
	_http_client_close(c);
	_http_client_destory(c);
	if (c->header_buffer) {
		NET_FREE(c->header_buffer);
		c->header_buffer = NULL;
	}
	if (c->headers) {
		NET_FREE(c->headers);
		c->headers = NULL;
	}
	c->header_len = 0;
	return 0;
}

static int http_pre_close(URLContext *h)
{
	NetContext *c = h->priv_data;
	if (!c) return -1;

	if (c->trans_info && c->trans_info->pNetworkContext) {
		NetworkContext_t *network = c->trans_info->pNetworkContext;
		http_recv_request_cancel(&network->end_retry);
	}
	return 0;
}

const URLProtocol ff_http_protocol = {
		.name = "http",
		.url_open = http_open,
		.url_read = http_read,
		.url_seek = http_seek,
		.url_close = http_close,
		.url_pre_close = http_pre_close,
		.url_open_retry = http_open_retry,
		.url_read_pause = NULL,
		.url_get_file_handle = network_get_handle,
		.url_get_file_size = network_get_size,
		.url_get_file_pos = network_get_pos,
		.url_seekable = network_seekable,
		.priv_data_size = sizeof(NetContext),
};

NetContext *buildNetContext()
{
	NetContext *net_cxt = (NetContext *)NET_CALLOC(1, sizeof(NetContext));
	if (net_cxt) {
		net_cxt->read_retry_count = READ_RETRY_CNT;
	}
	return net_cxt;
}

// #define NETWORK_TEST
#ifdef NETWORK_TEST
#define TSET_TIME (10)
// #define NO_SSL
#define HTTP_TEST_CHUNK
#define HTTP_TEST_NORMAL
#define HTTP_TEST_SEEK
#define TEST_URL_CHUNKED "http://www.httpwatch.com/httpgallery/chunked/chunkedimage.aspx"
#ifdef NO_SSL
#define TEST_URL "http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/test/X3128.log"
#else
#define TEST_URL "https://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/test/X3128.log"
#endif

void main()
{
#ifdef HTTP_TEST_CHUNK
	for (int i = 0; i < TSET_TIME; i++) {
		URLContext url_context = {0};
		NetContext net_cxt = {0};
		url_context.filename = TEST_URL;
		url_context.priv_data = (void *)&(net_cxt);
		url_context.prot = &ff_http_protocol;
		int ret = ff_http_protocol.url_open(&url_context, TEST_URL_CHUNKED, 0);
		LISA_PLY_LOGE(TAG, "ret %d net_cxt filesize  = %ld\n", ret, net_cxt.filesize);
		size_t file_size = net_cxt.filesize;
		size_t read_total_len = 0;
		FILE *fp = fopen("./test.jpeg", "wb");

		while (1) {
			char buffer[4096];
			const int need_read_len = 4096;
			int read_ret = ff_http_protocol.url_read(&url_context, buffer, need_read_len);
			if (read_ret <= 0) break;
			read_total_len += read_ret;

			fwrite(buffer, 1, read_ret, fp);
		}
		fclose(fp);
		ff_http_protocol.url_close(&url_context);
		usleep(200 * 1000);
	}
#endif

#ifdef HTTP_TEST_NORMAL
	for (int i = 0; i < TSET_TIME; i++) {
		URLContext url_context = {0};
		NetContext net_cxt = {0};
		url_context.filename = TEST_URL;
		url_context.priv_data = (void *)&(net_cxt);
		url_context.prot = &ff_http_protocol;
		int ret = ff_http_protocol.url_open(&url_context, TEST_URL, 0);
		LISA_PLY_LOGE(TAG, "ret %d net_cxt filesize  = %ld\n", ret, net_cxt.filesize);
		size_t file_size = net_cxt.filesize;
		size_t read_total_len = 0;
		FILE *fp = fopen("./test.log", "wb");

		while (read_total_len < file_size) {
			char buffer[4096];
			const int need_read_len = MIN(4096, (file_size - read_total_len));
			int read_ret = ff_http_protocol.url_read(&url_context, buffer, need_read_len);
			if (read_ret != need_read_len) {
				LISA_PLY_LOGE(TAG, "read error read_ret %d\n", read_ret);
				break;
			} else {
				read_total_len += need_read_len;
			}
			fwrite(buffer, 1, need_read_len, fp);
		}
		fclose(fp);
		ff_http_protocol.url_close(&url_context);
		usleep(200 * 1000);
	}
#endif

#ifdef HTTP_TEST_SEEK
	for (int i = 0; i < TSET_TIME; i++) {
		URLContext url_context = {0};
		NetContext net_cxt = {0};
		url_context.filename = TEST_URL;
		url_context.priv_data = (void *)&(net_cxt);
		url_context.prot = &ff_http_protocol;
		int ret = ff_http_protocol.url_open(&url_context, TEST_URL, 0);
		LISA_PLY_LOGE(TAG, "ret %d net_cxt filesize  = %ld\n", ret, net_cxt.filesize);
		size_t file_size = MIN(net_cxt.filesize, 102400);
		size_t read_total_len = 0;
		FILE *fp = fopen("./testseek1.txt", "wb");

		char seek_buf[2048];
		ff_http_protocol.url_read(&url_context, seek_buf, 2048);

		fwrite(seek_buf, 1, 2048, fp);

		memset(seek_buf, 0, 2048);
		ff_http_protocol.url_seek(&url_context, 0, net_cxt.filesize - 1);
		ff_http_protocol.url_read(&url_context, seek_buf, 2048);
		read_total_len = 2048;
		while (read_total_len < file_size) {
			char buffer[4096];
			const int need_read_len = MIN(4096, (file_size - read_total_len));
			int read_ret = ff_http_protocol.url_read(&url_context, buffer, need_read_len);
			if (read_ret != need_read_len) {
				LISA_PLY_LOGE(TAG, "read error read_ret %d\n", read_ret);
				break;
			} else {
				read_total_len += need_read_len;
			}
			fwrite(buffer, 1, need_read_len, fp);
		}
		fclose(fp);

		long pos = ff_http_protocol.url_seek(&url_context, 102400, net_cxt.filesize - 1);
		LISA_PLY_LOGE(TAG, "pos = %ld\n", pos);
		file_size = net_cxt.filesize;
		read_total_len = pos;
		FILE *fp2 = fopen("./testseek1.txt", "ab+");

		while (read_total_len < file_size) {
			char buffer[4096];
			const int need_read_len = MIN(4096, (file_size - read_total_len));
			int read_ret = ff_http_protocol.url_read(&url_context, buffer, need_read_len);
			if (read_ret != need_read_len) {
				LISA_PLY_LOGE(TAG, "read error read_ret %d\n", read_ret);
				break;
			} else {
				read_total_len += need_read_len;
			}
			fwrite(buffer, 1, need_read_len, fp2);
		}
		fclose(fp2);
		FILE *fp3 = fopen("./testseek2.txt", "wb+");

		ff_http_protocol.url_seek(&url_context, net_cxt.filesize - 2048, SEEK_END);
		int seek_read_len = ff_http_protocol.url_read(&url_context, seek_buf, 2048);
		LISA_PLY_LOGE(TAG, "seek read ret = %d\n", seek_read_len);
		fwrite(seek_buf, 1, 2048, fp3);
		fclose(fp3);

		FILE *fp4 = fopen("./testseek3.txt", "wb+");
		char test_buffer3[8192];
		ff_http_protocol.url_seek(&url_context, net_cxt.filesize - 8192, SEEK_END);
		int seek_read_len2 = ff_http_protocol.url_read(&url_context, test_buffer3, 8192);
		LISA_PLY_LOGE(TAG, "seek_read_len2 = %d\n", seek_read_len2);
		fwrite(test_buffer3, 1, 8192, fp4);
		fclose(fp4);

		ff_http_protocol.url_close(&url_context);
		usleep(200 * 1000);
	}
#endif
}
#endif
#endif
