/*
 * Copyright (c) 2025, LISTENAI
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __LISA_PLAYER_ADAPTER_H__
#define __LISA_PLAYER_ADAPTER_H__

#include "app_player.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 设置 PCM 输出回调
 * @param cb 回调函数，NULL 则使用默认 lisa_audio 输出
 */
void app_player_adapter_set_pcm_output(app_player_pcm_output_cb_t cb);

/**
 * @brief 设置 PCM 流不连续回调
 * @param cb 回调函数，NULL 表示无需额外重置输出
 */
void app_player_adapter_set_pcm_discontinuity(
    app_player_pcm_discontinuity_cb_t cb);

/**
 * @brief 在 Seek 或切换音频流时平滑结束旧输出并丢弃下游 PCM 队列
 * @param fade_out_ms 淡出时长（毫秒）
 * @return 0: 成功, 其他值: 失败
 */
int audio_play_reset_for_seek(uint32_t fade_out_ms);

/**
 * @brief 设置停止型输出清空回调（淡出后丢弃下游 PCM，不保留 Seek 门控）
 * @param cb 回调函数，NULL 表示不做额外处理
 */
void app_player_adapter_set_pcm_stop_flush(
    app_player_pcm_discontinuity_cb_t cb);

/**
 * @brief 暂停时淡出并清空下游输出队列；下一次输出从静音淡入
 * @param fade_out_ms 淡出时长（毫秒）
 * @return 0: 成功或未注册回调, 其他值: 失败
 */
int audio_play_flush_for_stop(uint32_t fade_out_ms);

/**
 * @brief 发送 PCM 数据到音频输出
 * @param data PCM 数据指针
 * @param size 数据大小（字节）
 */
void audio_play_send_pcm(char *data, int size);

#ifdef __cplusplus
}
#endif

#endif /* __LISA_PLAYER_ADAPTER_H__ */
