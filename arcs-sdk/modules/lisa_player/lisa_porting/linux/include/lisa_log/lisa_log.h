#ifndef __LISA_RTT_LOG__
#define __LISA_RTT_LOG__

#include <stdio.h>
#include <stdint.h>

#define LOG_LEVEL_NONE (0)
#define LOG_LEVEL_ERROR (1)
#define LOG_LEVEL_WARN (2)
#define LOG_LEVEL_INFO (3)
#define LOG_LEVEL_DEBUG (4)
#define LOG_LEVEL_VERBOSE (5)

/**
 * @brief 设置LOG等级
 * @param level log等级 (LOG_LEVEL_NONE ~ LOG_LEVEL_VERBOSE)
 * @return 0 设置成功
 * @return -1 设置失败
 */
int lisa_log_set_level(int level);

/**
 * @brief 获取LOG等级
 * @return log level
 */
uint8_t lisa_log_get_level();

#define LISA_LOGV(tag, format, ...)                             \
	do {                                                        \
		if (lisa_log_get_level() >= LOG_LEVEL_VERBOSE) {        \
			printf("[V][" tag "] " format "\n", ##__VA_ARGS__); \
		}                                                       \
	} while (0)

#define LISA_LOGD(tag, format, ...)                             \
	do {                                                        \
		if (lisa_log_get_level() >= LOG_LEVEL_DEBUG) {          \
			printf("[D][" tag "] " format "\n", ##__VA_ARGS__); \
		}                                                       \
	} while (0)

#define LISA_LOGT(tag, format, ...)                                                \
	do {                                                                           \
		if (lisa_log_get_level() >= LOG_LEVEL_DEBUG) {                             \
			printf("[%d][D][" tag "] " format "\n", OS_GetTicks(), ##__VA_ARGS__); \
		}                                                                          \
	} while (0)
#define LISA_LOGI(tag, format, ...)                             \
	do {                                                        \
		if (lisa_log_get_level() >= LOG_LEVEL_INFO) {           \
			printf("[I][" tag "] " format "\n", ##__VA_ARGS__); \
		}                                                       \
	} while (0)

#define LISA_LOGW(tag, format, ...)                             \
	do {                                                        \
		if (lisa_log_get_level() >= LOG_LEVEL_WARN) {           \
			printf("[W][" tag "] " format "\n", ##__VA_ARGS__); \
		}                                                       \
	} while (0)

#define LISA_LOGE(tag, format, ...)                             \
	do {                                                        \
		if (lisa_log_get_level() >= LOG_LEVEL_ERROR) {          \
			printf("[E][" tag "] " format "\n", ##__VA_ARGS__); \
		}                                                       \
	} while (0)

#endif  // __LISA_RTT_LOG__
