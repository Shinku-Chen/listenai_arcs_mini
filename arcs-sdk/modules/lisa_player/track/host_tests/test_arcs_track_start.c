#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "../arcs_track_start.h"

#define CHECK(condition)                                                                  \
	do {                                                                                  \
		if (!(condition)) {                                                               \
			fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
			return 1;                                                                     \
		}                                                                                 \
	} while (0)

static int test_long_stream_keeps_configured_prebuffer(void)
{
	CHECK(!arcs_track_should_start(28800U, 65024U, false));
	CHECK(arcs_track_should_start(65024U, 65024U, false));
	return 0;
}

static int test_finished_short_stream_starts_with_pending_pcm(void)
{
	/* 0.3 s, 48 kHz, mono, 16-bit PCM is 28,800 bytes. */
	CHECK(arcs_track_should_start(28800U, 65024U, true));
	CHECK(arcs_track_should_start(1U, 65024U, true));
	return 0;
}

static int test_finished_empty_stream_does_not_start(void)
{
	CHECK(!arcs_track_should_start(0U, 65024U, true));
	return 0;
}

int main(void)
{
	if (test_long_stream_keeps_configured_prebuffer() != 0 ||
			test_finished_short_stream_starts_with_pending_pcm() != 0 ||
			test_finished_empty_stream_does_not_start() != 0) {
		return 1;
	}
	puts("arcs_track start host tests passed");
	return 0;
}
