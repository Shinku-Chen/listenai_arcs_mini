#ifndef _AUDIO_PLAYER_UTILS_PCM_MIXER_H_
#define _AUDIO_PLAYER_UTILS_PCM_MIXER_H_

#include <stdint.h>

int8_t pcm_mixer_2ch(const int16_t *const ch1, const int16_t *const ch2, int16_t *const ch_mixed,
		const uint32_t sample_count);
int8_t pcm_mixer_stereo(
		const int16_t *const ch, int16_t *const ch_mixed, const uint32_t sample_count);
int8_t pcm_mixer_mono_to_stereo(
		const int16_t *const mono, int16_t *const stereo, const uint32_t sample_count);

#endif
