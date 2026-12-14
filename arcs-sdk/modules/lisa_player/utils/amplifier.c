#include "amplifier.h"
#include <math.h>

#ifdef PLATFORM_AP
#include "venus_ap.h"
#endif

#ifndef INT16_MAX
#define INT16_MAX (32767)
#endif
#ifndef INT16_MIN
#define INT16_MIN (-32768)
#endif

#define PI (3.14159265)

/**
 * 计算采样点的转换幅值
 * @param	db		范围为[-100, 0]
 * @return	转换幅值, 范围为: [0.0, 1.0]
 */
__attribute__((weak)) float lisa_volume_calc_multiplier(int8_t db)
{
	int db_convert = db + 100;
	float d = db_convert * 0.45 * PI / 180;
	double multiplier = tan(d);

	// 此处 float 打印不出来你信不信？
	// LISA_PLY_LOGI(TAG, "inner, db: %d, multiplier: %lf, %lf",
	// 					db_convert, d, (float)multiplier);
	return multiplier;

}

#ifdef CSK6_PLATFORM
_FAST_FUNC_RO
#endif
void amplifier_16bits(const int16_t *const pcm_in,
						uint16_t sample_cnt,
						int16_t *const pcm_out,
						float multiplier)
{
	int32_t pcm_val;
	uint16_t i;
	for (i = 0; i < sample_cnt; i++) {
		pcm_val = pcm_in[i] * multiplier;
		if (pcm_val <= INT16_MAX && pcm_val >= INT16_MIN) {
			pcm_out[i] = pcm_val;
		} else if (pcm_val > INT16_MAX) {
			pcm_out[i] = INT16_MAX;
		} else /* if (pcm_val < INT16_MIN) */ {
			pcm_out[i] = INT16_MIN;
		}
	}
}