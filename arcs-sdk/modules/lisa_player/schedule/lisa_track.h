/**
 * @brief Player Track
 * @version 0.1
 * @date 2022-05-24
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */
#ifndef __LISTENAI_PLAYER_TRACK_H__
#define __LISTENAI_PLAYER_TRACK_H__

#include <stdbool.h>
#include "lisa_mutex.h"
#include "lisa_semaphore.h"
#include "track/audio_track.h"

typedef struct ls_track_mgr_s {
    // 声卡设备
    char m_card_name[LS_TRACK_CARD_NAME_MAX_LEN];
	// Audio Track句柄
	audio_track_t *m_track;
	// 实例数
	uint8_t m_inst_count;
	// ID生成锁
	lisa_mutex_t *m_lock;
	// ID操作锁
	lisa_semaphore_t *m_id_lock;
	// 设备配置
	dev_config_t m_dev_cfg;
	// 设备开关/标记
	bool m_dev_ready;
	// 可操作的Owner ID
	volatile uint8_t m_owner_id;
	// 音量上下文
	struct VolumeContext *m_vol_ctx;
	// 重采样句柄
	struct ResampleContext *m_resample_ctx;
	// 标记重采样初始化完成
	bool m_resample_init;
	// 重采样记录采样率
	uint32_t m_resample_rate;
	// 重采样的数据长度比例
	uint8_t m_resample_multi;
	// 需要丢掉的最大数据
	int32_t m_max_throw_size;
} ls_track_t;

#define TRACK_OWNER_ID uint32_t

/**
 * @brief   初始化Lisa Track
 * @param   card_name   声卡名称
 * @return  0 	初始化成功
 * @return  -1 	初始化失败
 */
ls_track_t *lisa_track_create(const char *const card_name);

/**
 * @brief   销毁Lisa Track
 * @param   handle      句柄
 */
void lisa_track_destory(ls_track_t *handle);

/**
 * @brief   获取设备配置
 * @param   handle      句柄
 * @return  设备配置
 */
struct dev_config_s *lisa_track_get_dev_cfg(ls_track_t *handle);

/**
 * @brief   设置音量
 * @param   handle      句柄
 * @param   vol	音量
 * @return  0 	设置成功
 * @return  -1 	设置失败
 */
int lisa_track_set_vol(ls_track_t *handle, int vol);

/* Register before creating players. A non-NULL callback opts the default
 * shared Track into raw PCM output; the sink must apply the published gain.
 * The callback must remain valid, must not block or call player APIs. */
typedef void (*lisa_track_output_gain_cb_t)(float gain);
void lisa_track_set_output_gain_callback(lisa_track_output_gain_cb_t callback);

/**
 * @brief   生成Owner ID, 单个播放器生成一次
 * @param   handle      句柄
 * @return  TRACK_OWNER_ID
 */
TRACK_OWNER_ID lisa_track_gen_id(ls_track_t *handle);

/**
 * @brief   释放占有的ID
 * @param   handle      句柄
 * @param   id          Owner ID
 * @return  0           释放完成
 * @return  -1          释放失败
 */
int lisa_track_free_id(ls_track_t *handle, TRACK_OWNER_ID id);

/**
 * @brief   请求Owner ID
 * @param   handle      句柄
 * @param   id          Owner ID
 * @return  TRACK_OWNER_ID
 */
int lisa_track_take_owner(ls_track_t *handle, TRACK_OWNER_ID id);

/**
 * @brief   释放Owner ID
 * @param   handle      句柄
 * @param   id          Owner ID
 * @return  TRACK_OWNER_ID
 */
int lisa_track_give_owner(ls_track_t *handle, TRACK_OWNER_ID id);

/**
 * @brief   写数据
 * @param   handle      句柄
 * @param   id		    Owner ID
 * @param   data		数据指针
 * @param   len		    数据长度
 * @return  >= 0		写数据长度
 * @return  < 0		    写失败
 */
int lisa_track_write(ls_track_t *handle, TRACK_OWNER_ID id, const uint8_t *data, int len);

/** 捕获平台输出代次，用于拒绝 Seek 前已取出的在途 PCM。 */
uint32_t lisa_track_get_generation(ls_track_t *handle);

/** 仅当 generation 仍为当前代次时写入；不支持代次的平台保持原行为。 */
int lisa_track_write_generation(ls_track_t *handle, TRACK_OWNER_ID id,
		const uint8_t *data, int len, uint32_t generation);

/**
 * @brief 丢弃当前 owner 尚未播放的 PCM；平台不支持时保持 no-op
 */
int lisa_track_flush(ls_track_t *handle, TRACK_OWNER_ID id);

/**
 * @brief 	更新此次播放的 Track 最大缓存大小
 * @param   handle      句柄
 * @param	size		大小
 * @return  0	设置成功
 * @return  -1	设置失败
 */
int lisa_track_set_track_play_buf_size(ls_track_t *handle, uint32_t size);

/**
 * @brief  设置丢弃音频最大大小
 * @param  handle           参数说明
 * @param  time             丢弃时间
 */
void lisa_track_set_max_throw_size(ls_track_t *handle, uint32_t time);

#endif
