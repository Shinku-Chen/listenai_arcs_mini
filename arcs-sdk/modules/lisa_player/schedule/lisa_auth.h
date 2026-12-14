/**
 * @brief       鉴权
 * @version     0.1
 * @date        2023-02-14
 * 
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */

#ifndef __LISTENAI_AUTH_H__
#define __LISTENAI_AUTH_H__

void lisa_player_auth_init();

void lisa_player_auth_uninit();

/**
 * @brief   检查是否允许播放
 * @return  true    可以播放
 * @return  false   不可以播放
 */
bool lisa_player_auth_can_play();

/**
 * @brief   生成随机字符串
 * @param   random_str      随机字符串, 长度 LISA_PLAYER_RANDOM_STRING_LEN
 * @return  0: 成功; -1: 失败 
 */
int lisa_player_auth_gen(char *random_str);

/**
 * @brief   校验密文
 * @param   ciphertext          密文
 * @param   ciphertext_size     密文长度
 * @return  0: 校验成功; -1: 校验失败
 */
int lisa_player_auth_check(const char *const constciphertext, uint32_t ciphertext_size);

#endif