#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "avformat/avformat.h"
#include "lisa_demux.h"
#include "lisa_player.h"

flow_ret demux_proc_data(void *h);
flow_ret demux_proc_data_seek(void *h, uint32_t ms);

#define CHECK(condition)                                                        \
	do {                                                                      \
		if (!(condition)) {                                                \
			fprintf(stderr, "%s:%d: check failed: %s\n",               \
					__FILE__, __LINE__, #condition);                \
			return 1;                                                     \
		}                                                                 \
	} while (0)

static int s_error_markers;
static int s_error_callbacks;
static int s_last_error;
static uint32_t s_seek_at_callback;
static int s_seek_result;

static int32_t seek_ok(URLContext *const h, uint32_t ms, data_callback cb, void *arg)
{
	(void)h; (void)ms; (void)cb; (void)arg;
	return s_seek_result;
}

static int record_seek(flow_type type, flow_evt evt, int arg1, void *arg)
{
	(void)type; (void)arg1;
	if (evt == FLOW_EVT_AUDIO_SEEK_COMPLETE)
		s_seek_at_callback = ((lisa_demux_t *)arg)->m_seek;
	return 0;
}

static int test_seek_reports_actual_landing_before_completion(void)
{
	DemuxContext context = {.name = "hls", .demux_seek = seek_ok};
	lisa_demux_t handle;
	memset(&handle, 0, sizeof(handle));
	handle.m_demux_ctx = &context;
	handle.m_cb = record_seek;
	handle.m_arg = &handle;
	s_seek_result = 460001;
	CHECK(demux_proc_data_seek(&handle, 465500) == FLOW_RET_OK);
	CHECK(handle.m_seek == 460000 && s_seek_at_callback == 460000);
	s_seek_result = 1; // First segment really starts at zero.
	CHECK(demux_proc_data_seek(&handle, 9000) == FLOW_RET_OK);
	CHECK(handle.m_seek == 0 && s_seek_at_callback == 0);
	s_seek_result = 0; // Legacy archives and exact seeks retain their target.
	CHECK(demux_proc_data_seek(&handle, 465500) == FLOW_RET_OK);
	CHECK(handle.m_seek == 465500 && s_seek_at_callback == 465500);
	context.name = "mp3";
	s_seek_result = 1; // Do not reinterpret positive errors from other formats.
	CHECK(demux_proc_data_seek(&handle, 9000) == FLOW_RET_PAUSE);
	CHECK(handle.m_seek == 465500);
	context.name = "hls";
	s_seek_result = PLAYER_DEMUX_ERR_SEEK;
	CHECK(demux_proc_data_seek(&handle, 9000) == FLOW_RET_PAUSE);
	CHECK(handle.m_seek == 465500);
	return 0;
}

uint8_t lisa_player_log_get_level(void)
{
	return 0U;
}

static int32_t fail_demux_data(URLContext *const h, data_callback cb, void *arg)
{
	(void)h;
	(void)cb;
	(void)arg;
	return PLAYER_DEMUX_ERR_READ;
}

static int record_input(void *base, const uint8_t *data, int len)
{
	(void)base;
	(void)data;
	if (len == FLOW_DEMUX_ERROR_DATA_LEN) {
		s_error_markers++;
	}
	return 0;
}

static int record_event(flow_type type, flow_evt evt, int arg1, void *arg)
{
	(void)arg;
	if (type == FLOW_DEMUX && evt == FLOW_EVT_AUDIO_ERR) {
		s_error_callbacks++;
		s_last_error = arg1;
	}
	return 0;
}

static void init_handle(lisa_demux_t *handle, const DemuxContext *context,
		bool drop_data)
{
	memset(handle, 0, sizeof(*handle));
	handle->m_demux_ctx = context;
	handle->m_drop_data = drop_data;
	handle->m_cb = record_event;
	handle->base.vt.data_func.input_data = record_input;
	s_error_markers = 0;
	s_error_callbacks = 0;
	s_last_error = 0;
}

static int test_seek_stale_read_error_is_ignored(void)
{
	const DemuxContext context = {
		.name = "test",
		.demux_data = fail_demux_data,
	};
	lisa_demux_t handle;

	init_handle(&handle, &context, true);

	CHECK(demux_proc_data(&handle) == FLOW_RET_OK);
	CHECK(s_error_markers == 0);
	CHECK(s_error_callbacks == 0);
	return 0;
}

static int test_normal_read_error_remains_fatal(void)
{
	const DemuxContext context = {
		.name = "test",
		.demux_data = fail_demux_data,
	};
	lisa_demux_t handle;

	init_handle(&handle, &context, false);

	CHECK(demux_proc_data(&handle) == FLOW_RET_ERR);
	CHECK(s_error_markers == 1);
	CHECK(s_error_callbacks == 1);
	CHECK(s_last_error == PLAYER_DEMUX_ERR_READ);
	return 0;
}

static int test_seek_query_after_reset(void)
{
	CHECK(lisa_demux_get_seek(NULL) == 0);
	lisa_demux_t handle;
	memset(&handle, 0, sizeof(handle));
	CHECK(lisa_demux_get_seek(&handle) == 0);
	handle.m_seek = 123456;
	CHECK(lisa_demux_get_seek(&handle) == 123456);
	return 0;
}

int main(void)
{
	if (test_seek_query_after_reset() != 0 ||
		test_seek_reports_actual_landing_before_completion() != 0 ||
		test_seek_stale_read_error_is_ignored() != 0 ||
		test_normal_read_error_remains_fatal() != 0) {
		return 1;
	}
	puts("lisa_demux Seek error host tests passed");
	return 0;
}
