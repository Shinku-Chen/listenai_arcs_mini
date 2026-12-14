#include "volume.h"
#include "amplifier.h"
#include <string.h>

#ifdef PLATFORM_AP
#include "venus_ap.h"
#endif

static int8_t normalize_amp(const struct VolumeContext *const ctx, int8_t amp)
{
	if (amp >= ctx->amp_min && amp <= ctx->amp_max) {
		return amp;
	} else if (amp < ctx->amp_min) {
		return ctx->amp_min;
	} else /* if (amp > ctx->amp_max) */ {
		return ctx->amp_max;
	}
}

static int8_t set_vol(struct VolumeContext *const ctx, int8_t amp)
{
	amp = normalize_amp(ctx, amp);
	if (ctx->amp_cur != amp) {
		ctx->amp_cur = amp;
		float multiplier = lisa_volume_calc_multiplier(amp);
		if (multiplier > 1.0) {
			ctx->multiplier = 1.0;
		} else if (multiplier < 0.0) {
			ctx->multiplier = 0.0;
		} else {
			ctx->multiplier = multiplier;
		}
	}
	return amp;
}

static int8_t inc_vol(struct VolumeContext *const ctx)
{
	int8_t amp = ctx->amp_cur + ctx->amp_step;
	return set_vol(ctx, amp);
}

static int8_t dec_vol(struct VolumeContext *const ctx)
{
	int8_t amp = ctx->amp_cur - ctx->amp_step;
	return set_vol(ctx, amp);
}

static int8_t get_vol(const struct VolumeContext *const ctx)
{
	return ctx->amp_cur + 100;
}

static int8_t mute(struct VolumeContext *const ctx, int8_t is_mute)
{
	ctx->is_mute = is_mute;
	return 0;
}

#ifdef CSK6_PLATFORM
_FAST_FUNC_RO
#endif
static void process_16bits(
		const struct VolumeContext *const ctx, int16_t *const pcm_in, uint16_t sample_cnt)
{
	if (!ctx->is_mute) {
		amplifier_16bits(pcm_in, sample_cnt, pcm_in, ctx->multiplier);
	} else {
		memset(pcm_in, 0, sample_cnt << 1);
	}
}

/* should not use this constant directly, just copy */
const VolumeContext volume_control_templet = {
		.amp_min = -100,
		.amp_max = 0,
		.amp_step = 2,
		.amp_cur = -20,
		.is_mute = 0,
		.multiplier = 0.726543, /* according to amp_cur */
		.inc_vol = inc_vol,
		.dec_vol = dec_vol,
		.set_vol = set_vol,
		.get_vol = get_vol,
		.mute = mute,
		.process = process_16bits,
};
