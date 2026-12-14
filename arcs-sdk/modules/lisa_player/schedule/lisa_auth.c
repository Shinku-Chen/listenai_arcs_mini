#include <time.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "lisa_mem.h"
#include "lisa_auth.h"
#include "lisa_err.h"
#include "lisa_time.h"
#include "lisa_mutex.h"
#include "lisa_timer.h"
#include "lisa_thread.h"
#include "player_log.h"

#define TAG "auth"

#define LISA_PLAYER_AUTH_CHECK_TIME (30 * 60 * 1000)
#define LISA_PLAYER_AUTH_HASH_LEN (32)
#define LISA_PLAYER_RANDOM_BUFFER_LEN (16)

typedef struct lisa_auth_s
{
    // 鉴权是否OK
    bool m_auth_ok;
    // 是否可以播放
    bool m_can_play;
    // 初始化次数
    int m_inst_count;
    // 检查鉴权是否OK定时器
    lisa_timer_t *m_timer;
    // 随机字符串
    char random_str[LISA_PLAYER_RANDOM_BUFFER_LEN * 2 + 1];
} lisa_auth_t;

static lisa_auth_t *s_auth = NULL;

#if !defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)
static void __auth_timer_check_cb(void *arg)
{
    if (s_auth) {
        if (!s_auth->m_auth_ok) {
            s_auth->m_can_play = false;
            printf("!!!!!!!! LISA PLAYER AUTH FAIL !!!!!!!!\n");
        }
    }
}
#endif

void lisa_player_auth_init()
{
    if (s_auth) {
        s_auth->m_inst_count++;
        return;
    }

    s_auth = lisa_mem_calloc(1, sizeof(lisa_auth_t));
    if (!s_auth) {
        LISA_PLY_LOGE(TAG, "create auth inst fail");
        goto PLY_AUTH_FAIL;
    }
    // CSK6 默认已鉴权
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
    s_auth->m_auth_ok = true;
#else
    s_auth->m_auth_ok = false;
#endif
    s_auth->m_can_play = true;

    // CSK6 默认无鉴权, 不需要启动定时器
#if !defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)
    s_auth->m_timer = lisa_timer_create(LISA_OS_TIMER_ONCE,
                                        __auth_timer_check_cb,
                                        (void *)s_auth,
                                        LISA_PLAYER_AUTH_CHECK_TIME);
    if (!s_auth->m_timer) {
        LISA_PLY_LOGE(TAG, "create auth timer fail");
        goto PLY_AUTH_FAIL;
    }

    lisa_err_t err = lisa_timer_start(s_auth->m_timer);
    if (err != LISA_OK) {
        LISA_PLY_LOGE(TAG, "auth timer start fail");
        goto PLY_AUTH_FAIL;
    }
#endif

    s_auth->m_inst_count = 1;
    return;

PLY_AUTH_FAIL:
    if (s_auth) {
        if (s_auth->m_timer) {
            lisa_timer_delete(s_auth->m_timer);
        }

        lisa_mem_free(s_auth);
        s_auth = NULL;
    }
}

void lisa_player_auth_uninit()
{
    if (s_auth) {
        if (s_auth->m_inst_count > 1) {
            s_auth->m_inst_count--;
            return;
        }

        LISA_PLY_LOGD(TAG, "auth uninit s");
    #if !defined(CSK6_PLATFORM) && !defined(ARCS_PLATFORM)
        if (s_auth->m_timer) {
            lisa_timer_delete(s_auth->m_timer);
        }
    #endif

        lisa_mem_free(s_auth);
        s_auth = NULL;
        LISA_PLY_LOGD(TAG, "auth uninit e");
    }
}

bool lisa_player_auth_can_play()
{
    if (s_auth) {
        return s_auth->m_can_play;
    }
    return false;
}

static int __auth_abs(int num)
{
	return (num < 0) ? -num : num;
}

static unsigned int __auth_arc4random3(void)
{
	unsigned int res = (uint32_t)lisa_os_get_tick_ms();
	static unsigned int seed = 0xDEADB00B;
	seed = ((seed & 0x007F00FF) << 7) ^
		   ((seed & 0x0F80FF00) >> 8) ^  // be sure to stir those low bits
		   (res << 13) ^ (res >> 9);  // using the clock too!

	return seed;
}

static void __auth_fill_random_num(unsigned char *buf, int len)
{
	if (!buf) return;
	int left = len;

	while (left >= sizeof(uint32_t)) {
		unsigned int n = __auth_arc4random3();
		memcpy(buf, &n, sizeof(uint32_t));
		buf += sizeof(uint32_t);
		left -= sizeof(uint32_t);
	}

	if (left > 0) {
		unsigned int n = __auth_arc4random3();
		memcpy(buf, &n, left);
	}
}

int lisa_player_auth_gen(char *random_str)
{
	if (random_str == NULL) return -1;

	unsigned char random_buf[LISA_PLAYER_RANDOM_BUFFER_LEN] = {0};
	__auth_fill_random_num(random_buf, LISA_PLAYER_RANDOM_BUFFER_LEN);

	for (int i = 0; i < LISA_PLAYER_RANDOM_BUFFER_LEN; i++) {
		sprintf((random_str + (i * 2)), "%02X", random_buf[i]);
	}

	if (s_auth) strcpy(s_auth->random_str, random_str);

	return 0;
}

static char *__player_auth_hash(const char *const input)
{
	if (input == NULL) return NULL;

	size_t const in_len = strlen(input);
	if (in_len <= 0) return NULL;

	// Alphabet
	const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
	const int alphabet_len = sizeof(alphabet) / sizeof(char) - 1;

    // LISTENAI_PLAYER
	const char vars[] = {0x4c, 0x49, 0x53, 0x54, 0x45, 0x4e, 0x41, 0x49, 0x5f, 0x50, 0x4c, 0x41, 0x59, 0x45, 0x52};
	const int varsLen = sizeof(vars) / sizeof(char);

	char *digest = (char *)lisa_mem_calloc(1, (LISA_PLAYER_AUTH_HASH_LEN + 1) * sizeof(char));

	for (int i = 0; i < LISA_PLAYER_AUTH_HASH_LEN; i++) {
		for (int j = 0; j < LISA_PLAYER_AUTH_HASH_LEN; j++) {
			digest[i] ^= vars[__auth_abs(input[j % in_len] % varsLen)];
		}
		digest[i] ^= input[i % in_len] + vars[i % varsLen];
	}

	// transform
	for (int i = 0; i < LISA_PLAYER_AUTH_HASH_LEN; i++) {
		digest[i] = alphabet[__auth_abs(digest[i]) % alphabet_len];
	}

	return digest;
}

int lisa_player_auth_check(const char *const ciphertext, uint32_t ciphertext_size)
{
#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
    return 0;
#endif
	if (ciphertext == NULL || ciphertext_size == 0) return -1;

    if (s_auth == NULL) {
        LISA_PLY_LOGE(TAG, "Auth instance is null");
        return -1;
    }

    if (s_auth->random_str[0] == '\0') {
        LISA_PLY_LOGE(TAG, "Auth check fail, random is empty!");
        return -1;
    }

    int ret = -1;
    char *inner_ciphertext = __player_auth_hash(s_auth->random_str);

    if (inner_ciphertext) {
        if (strcmp(inner_ciphertext, ciphertext) == 0) {
            LISA_PLY_LOGI(TAG, "Auth check success");
            ret = 0;
            s_auth->m_auth_ok = true;
        } else {
            LISA_PLY_LOGE(TAG, "Auth check fail");
        }

        lisa_mem_free(inner_ciphertext);
    }
    return ret;
}
