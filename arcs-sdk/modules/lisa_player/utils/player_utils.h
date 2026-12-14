#ifndef _AUDIO_PLAYER_UTILS_UTILS_H_
#define _AUDIO_PLAYER_UTILS_UTILS_H_

#include <stdint.h>
#include <stdio.h>

int32_t BytesToInt(const uint8_t *const pData, int32_t len);

int64_t BytesToInt64(const uint8_t *const pData, int32_t len);

uint8_t *BytesToStr(uint8_t *const byte_str, const uint8_t *const pData, int32_t len);

void *player_memmem(const void *l, int32_t l_len, const void *s, int32_t s_len);

#endif