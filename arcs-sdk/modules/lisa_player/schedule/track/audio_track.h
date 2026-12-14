/**
 * @brief Audio Track
 * @version 0.1
 * @date 2022-05-11
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_AUDIO_TRACK_H_
#define __LISTENAI_AUDIO_TRACK_H_

#include <stdint.h>
#include <stdio.h>

#define LS_TRACK_CARD_NAME_MAX_LEN (32)

typedef struct dev_config_s
{
	char card_name[LS_TRACK_CARD_NAME_MAX_LEN];
	uint32_t sample_rate;
	uint8_t channel;
	uint8_t quality;
} dev_config_t;

typedef struct dev_running_config_s
{
	uint32_t ready_play_max_size;
} dev_running_config_t;

typedef struct audio_track_s {
	/**
	 * @brief 初始化
	 * @param h 句柄
	 * @param out_cfg 设备配置
	 * @return 0 成功
	 * @return -1 失败
	 */
	int (*init)(struct audio_track_s *h, dev_config_t *out_cfg);
	/**
	 * @brief 逆初始化
	 * @param h 句柄
	 * @return 0 成功
	 * @return -1 失败
	 */
	int (*uninit)(struct audio_track_s *h);
	/**
	 * @brief 写PCM数据
	 * @param h 句柄
	 * @param pcm 数据
	 * @param len 长度
	 * @return > 0 写数据长度
	 * @return -1 写数据失败
	 */
	int (*write)(struct audio_track_s *h, const uint8_t *pcm, int len);
	/**
	 * @brief 获取输出代次，并按指定代次写入（均为可选）
	 */
	uint32_t (*get_generation)(struct audio_track_s *h);
	int (*write_generation)(struct audio_track_s *h, const uint8_t *pcm,
			int len, uint32_t generation);
	/**
	 * @brief 开始播放
	 */
	int (*start)(struct audio_track_s *h);
	/**
	 * @brief 停止播放
	 */
	int (*stop)(struct audio_track_s *h);
	/**
	 * @brief 丢弃尚未播放的 PCM 并重新进入预缓冲状态（可选）
	 */
	int (*flush)(struct audio_track_s *h);
	/**
	 * @brief 更新运行中的配置
	 * @param h 句柄
	 * @param config 运行配置
	 */
	int (*update_running_cfg)(struct audio_track_s *h, dev_running_config_t *config);
} audio_track_t;

#endif
