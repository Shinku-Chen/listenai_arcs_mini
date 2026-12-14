#include "player_utils.h"
#include <string.h>

//大端序
int32_t BytesToInt(const uint8_t *const pData, int32_t len)
{
	int iRes = 0;
	int iOffset = 0;
	for (int i = len - 1; i >= 0; i--) {
		iRes += pData[i] << (iOffset << 3);
		iOffset++;
	}
	return iRes;
}

//大端序
int64_t BytesToInt64(const uint8_t *const pData, int32_t len)
{
	int64_t iRes = 0;
	int64_t iOffset = 0;
	for (int i = len - 1; i >= 0; i--) {
		iRes += pData[i] << (iOffset << 3);
		iOffset++;
	}
	return iRes;
}

uint8_t *BytesToStr(uint8_t *const byte_str, const uint8_t *const pData, int32_t len)
{
	memcpy(byte_str, pData, len);
	return byte_str;
}

void *player_memmem(const void *l, int32_t l_len, const void *s, int32_t s_len)
{
	uint8_t *cur, *last;
	const uint8_t *cl = (const uint8_t *)l;
	const uint8_t *cs = (const uint8_t *)s;

	/* we need something to compare */
	if (l_len == 0 || s_len == 0) return NULL;

	/* "s" must be smaller or equal to "l" */
	if (l_len < s_len) return NULL;

	/* special case where s_len == 1 */
	if (s_len == 1) return memchr(l, (int)*cs, l_len);

	/* the last position where its possible to find "s" in "l" */
	last = (uint8_t *)cl + l_len - s_len;

	for (cur = (uint8_t *)cl; cur <= last; cur++) {
		if (cur[0] == cs[0] && memcmp(cur, cs, s_len) == 0) return cur;
	}

	return NULL;
}
