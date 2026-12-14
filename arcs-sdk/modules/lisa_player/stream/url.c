#include "url.h"
#include <string.h>
#include <stdlib.h>
#include "mem.h"

#if (!defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)) || defined(LISA_PLAYER_FILE_FATFS) || (defined(ARCS_PLATFORM) && defined(LISA_PLAYER_FILE_POSIX))
#include "file.h"
#endif

#include "stream.h"

#if (ONLY_OFFLINE == 0)
#include "http.h"
#include "http_retry.h"
#endif

#include <lisa_mem.h>

extern const URLProtocol ff_file_protocol;
extern const URLProtocol ff_mem_protocol;
#if (ONLY_OFFLINE == 0)
extern const URLProtocol ff_http_retry_protocol;
#endif
extern const URLProtocol ff_stream_protocol;

static const URLProtocol *getURLProtocol(const char *url)
{
	if (!url || url[0] == '\0') return NULL;

	if (strncmp(url, "mem://addr=", 11) == 0) {
		return &ff_mem_protocol;
#if (ONLY_OFFLINE == 0)
	} else if (strncmp(url, "https://", 8) == 0 || (strncmp(url, "http://", 7) == 0)) {
		return &ff_http_retry_protocol;
#endif
	} else if (strncmp(url, "stream://", 9) == 0) {
		return &ff_stream_protocol;
	} else {
	#if defined(ARCS_PLATFORM) && defined (LISA_PLAYER_FILE_POSIX)
		return &ff_file_protocol;
	#elif (defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)) && !defined (LISA_PLAYER_FILE_FATFS)
		return NULL;
	#else
		return &ff_file_protocol;
	#endif
	}
	return NULL;
}

URLContext *buildURLContext(const char *url, const char *param, int len)
{
	URLContext *context = (URLContext *)lisa_mem_calloc(1, sizeof(URLContext));
	if (!context) return NULL;
	const URLProtocol *protocol = getURLProtocol(url);
	if (protocol == NULL) {
		lisa_mem_free(context);
		return NULL;
	} else {
		context->prot = protocol;
	}

	const uint16_t url_len = strlen(url);
	context->filename = (char *)lisa_mem_alloc(url_len + 1);
	memcpy(context->filename, url, url_len + 1);

	if (protocol == &ff_mem_protocol) {
		context->priv_data = buildMemContext();
#if (ONLY_OFFLINE == 0)
	} else if (protocol == &ff_http_retry_protocol) {
		context->priv_data = buildHttpContext();
		if (param && len > 0) {
			context->param = (char *)lisa_mem_alloc(len + 1);
			memcpy(context->param, param, len);
			context->param[len] = '\0';
			context->param_len = len;
		}
#endif
#if (!defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)) || defined(LISA_PLAYER_FILE_FATFS) || (defined(ARCS_PLATFORM) && defined(LISA_PLAYER_FILE_POSIX))
	} else if (protocol == &ff_file_protocol) {
		context->priv_data = buildFileContext();
#endif
	} else if (protocol == &ff_stream_protocol) {
		context->priv_data = buildStreamContext();
	} else {
		context->priv_data = NULL;
	}

	return context;
}

void destoryURLContext(URLContext *h)
{
	if (h) {
		if (h->filename) lisa_mem_free(h->filename);
		if (h->format) lisa_mem_free(h->format);
		if (h->priv_data) lisa_mem_free(h->priv_data);
		if (h->param) lisa_mem_free(h->param);
		lisa_mem_free(h);
	}
}
