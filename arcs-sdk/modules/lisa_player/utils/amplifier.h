#ifndef __LISA_PLAYER_UTILS_AMPLIFIER_H__
#define __LISA_PLAYER_UTILS_AMPLIFIER_H__

#include <stdint.h>

/**
 * 计算采样点的转换幅值
 * @param	db		范围为[-100, 0]
 * @return	转换幅值, 范围为: [0.0, 1.0]
 */
__attribute__((weak)) float lisa_volume_calc_multiplier(int8_t db);

void amplifier_16bits(const int16_t *const pcm_in,
						uint16_t sample_cnt,
						int16_t *const pcm_out,
						float multiplier);

#endif