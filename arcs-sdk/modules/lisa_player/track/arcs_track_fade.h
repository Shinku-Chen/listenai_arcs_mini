#ifndef ARCS_TRACK_FADE_H
#define ARCS_TRACK_FADE_H

#include <stddef.h>
#include <stdint.h>

static inline uint32_t arcs_track_fade_samples(uint32_t sample_rate,
		uint32_t fade_ms)
{
	return (uint32_t)(((uint64_t)sample_rate * fade_ms) / 1000U);
}

static inline uint32_t arcs_track_seek_prebuffer_bytes(
		uint32_t configured_bytes, uint32_t limit_bytes)
{
	/* Seek 后的起播门限不超过 limit_bytes，避免大 ring buffer 重新引入数秒静音。 */
	return configured_bytes < limit_bytes ? configured_bytes : limit_bytes;
}

static inline uint32_t arcs_track_apply_fade_in(int16_t *samples,
		uint32_t sample_count, uint32_t fade_samples,
		uint32_t samples_done)
{
	uint32_t count;

	if (samples == NULL || sample_count == 0U || fade_samples == 0U ||
		samples_done >= fade_samples) {
		return 0U;
	}

	count = fade_samples - samples_done;
	if (count > sample_count) {
		count = sample_count;
	}
	for (uint32_t i = 0U; i < count; i++) {
		uint32_t gain = samples_done + i + 1U;
		samples[i] = (int16_t)(((int64_t)samples[i] * gain) /
					(int64_t)fade_samples);
	}
	return count;
}

#endif /* ARCS_TRACK_FADE_H */
