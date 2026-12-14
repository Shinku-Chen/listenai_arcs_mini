#include <stdint.h>
#include <stdio.h>

#include "../arcs_track_fade.h"

#define CHECK(condition)                                                        \
	do {                                                                      \
		if (!(condition)) {                                                \
			fprintf(stderr, "%s:%d: check failed: %s\n",               \
					__FILE__, __LINE__, #condition);                \
			return 1;                                                     \
		}                                                                 \
	} while (0)

static int test_fade_sample_count(void)
{
	CHECK(arcs_track_fade_samples(16000U, 10U) == 160U);
	CHECK(arcs_track_fade_samples(44100U, 10U) == 441U);
	CHECK(arcs_track_fade_samples(16000U, 0U) == 0U);
	return 0;
}

static int test_seek_prebuffer_caps_configured_threshold_at_two_frames(void)
{
	CHECK(arcs_track_seek_prebuffer_bytes(3584U, 1024U) == 1024U);
	CHECK(arcs_track_seek_prebuffer_bytes(512U, 1024U) == 512U);
	return 0;
}

static int test_linear_fade_only_touches_requested_samples(void)
{
	int16_t pcm[165];
	const int16_t source = 16000;

	for (uint32_t i = 0U; i < 165U; i++) {
		pcm[i] = source;
	}

	CHECK(arcs_track_apply_fade_in(pcm, 165U, 160U, 0U) == 160U);
	for (uint32_t i = 0U; i < 160U; i++) {
		int16_t expected = (int16_t)(((int32_t)source * (int32_t)(i + 1U)) /
						(int32_t)160U);
		CHECK(pcm[i] == expected);
	}
	for (uint32_t i = 160U; i < 165U; i++) {
		CHECK(pcm[i] == source);
	}
	return 0;
}

static int test_linear_fade_continues_across_frames(void)
{
	int16_t pcm[4] = {1000, 1000, 1000, 1000};

	CHECK(arcs_track_apply_fade_in(pcm, 4U, 4U, 2U) == 2U);
	CHECK(pcm[0] == 750);
	CHECK(pcm[1] == 1000);
	CHECK(pcm[2] == 1000);
	CHECK(pcm[3] == 1000);
	return 0;
}

int main(void)
{
	if (test_fade_sample_count() != 0 ||
		test_seek_prebuffer_caps_configured_threshold_at_two_frames() != 0 ||
		test_linear_fade_only_touches_requested_samples() != 0 ||
		test_linear_fade_continues_across_frames() != 0) {
		return 1;
	}
	puts("arcs_track_fade host tests passed");
	return 0;
}
