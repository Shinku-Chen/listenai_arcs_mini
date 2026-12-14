#ifndef __LISA_COMMON_ERR__
#define __LISA_COMMON_ERR__

#include <stdint.h>
#include <stdbool.h>

typedef int32_t lisa_err_t;

#define LISA_OK (int32_t)(0)
#define LISA_FAIL (int32_t)(-1)

#define LISA_APP_ASSERT(exp, fmt, ...)                                                             \
	while (!(exp)) {                                                                               \
		LISA_LOGE("[APP_assert]", "file:%s line:%d fun:%s:" fmt, __FILE__, __LINE__, __FUNCTION__, \
				##__VA_ARGS__);                                                                    \
		break;                                                                                     \
	}
#define LISA_ISR_ASSERT(exp, fmt, ...)                                                             \
	while (!(exp)) {                                                                               \
		LISA_LOGE("[ISR_assert]", "file:%s line:%d fun:%s:" fmt, __FILE__, __LINE__, __FUNCTION__, \
				##__VA_ARGS__);                                                                    \
		break;                                                                                     \
	}

#endif  // __LISA_COMMON_ERR__
