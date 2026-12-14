#ifndef __LISA_PLAYER_LOG_H__
#define __LISA_PLAYER_LOG_H__

#include <stdio.h>
#include <stdint.h>

#define LISA_PLY_LOG_LEVEL_NONE (0)
#define LISA_PLY_LOG_LEVEL_ERROR (1)
#define LISA_PLY_LOG_LEVEL_WARN (2)
#define LISA_PLY_LOG_LEVEL_INFO (3)
#define LISA_PLY_LOG_LEVEL_DEBUG (4)
#define LISA_PLY_LOG_LEVEL_VERBOSE (5)

/* Preserve the legacy ceiling for builds without an explicit configuration. */
#ifndef LISA_PLY_LOG_COMPILE_LEVEL
#ifdef CONFIG_SDK_MODULE_LISA_PLAYER_LOG_LEVEL
#define LISA_PLY_LOG_COMPILE_LEVEL CONFIG_SDK_MODULE_LISA_PLAYER_LOG_LEVEL
#else
#define LISA_PLY_LOG_COMPILE_LEVEL LISA_PLY_LOG_LEVEL_VERBOSE
#endif
#endif

#if LISA_PLY_LOG_COMPILE_LEVEL < LISA_PLY_LOG_LEVEL_NONE || \
    LISA_PLY_LOG_COMPILE_LEVEL > LISA_PLY_LOG_LEVEL_VERBOSE
#error "Invalid lisa player compile-time log level"
#endif

#if defined(CSK6_PLATFORM) || defined(ARCS_PLATFORM)
extern int printk(const char *__restrict fmt, ...);
#define PLY_PRINT(fmt, ...) printk(fmt, ##__VA_ARGS__)
#elif defined(R528_PLATFORM)
#include <syslog.h>
#define PLY_PRINT(fmt, ...) syslog(7, fmt, ##__VA_ARGS__)
#else
#define PLY_PRINT(fmt, ...) printf(fmt, ##__VA_ARGS__)
#endif

/**
 * @brief 设置 Player LOG 等级
 * @param level log等级，限制在 NONE 到 LISA_PLY_LOG_COMPILE_LEVEL 之间
 * @return 0 设置成功
 * @return -1 设置失败
 */
int lisa_player_log_set_level(int level);

/**
 * @brief 获取 Player LOG 等级
 * @return log level
 */
uint8_t lisa_player_log_get_level(void);

#if LISA_PLY_LOG_COMPILE_LEVEL >= LISA_PLY_LOG_LEVEL_VERBOSE
#define LISA_PLY_LOGV(tag, format, ...)                                  \
	do {                                                                 \
		if (lisa_player_log_get_level() >= LISA_PLY_LOG_LEVEL_VERBOSE) { \
			PLY_PRINT("[V][" tag "] " format "\n", ##__VA_ARGS__);       \
		}                                                                \
	} while (0)
#else
#define LISA_PLY_LOGV(tag, format, ...) ((void)0)
#endif

#if LISA_PLY_LOG_COMPILE_LEVEL >= LISA_PLY_LOG_LEVEL_DEBUG
#define LISA_PLY_LOGD(tag, format, ...)                                \
	do {                                                               \
		if (lisa_player_log_get_level() >= LISA_PLY_LOG_LEVEL_DEBUG) { \
			PLY_PRINT("[D][" tag "] " format "\n", ##__VA_ARGS__);     \
		}                                                              \
	} while (0)
#else
#define LISA_PLY_LOGD(tag, format, ...) ((void)0)
#endif

#if LISA_PLY_LOG_COMPILE_LEVEL >= LISA_PLY_LOG_LEVEL_INFO
#define LISA_PLY_LOGI(tag, format, ...)                               \
	do {                                                              \
		if (lisa_player_log_get_level() >= LISA_PLY_LOG_LEVEL_INFO) { \
			PLY_PRINT("[I][" tag "] " format "\n", ##__VA_ARGS__);    \
		}                                                             \
	} while (0)
#else
#define LISA_PLY_LOGI(tag, format, ...) ((void)0)
#endif

#if LISA_PLY_LOG_COMPILE_LEVEL >= LISA_PLY_LOG_LEVEL_WARN
#define LISA_PLY_LOGW(tag, format, ...)                               \
	do {                                                              \
		if (lisa_player_log_get_level() >= LISA_PLY_LOG_LEVEL_WARN) { \
			PLY_PRINT("[W][" tag "] " format "\n", ##__VA_ARGS__);    \
		}                                                             \
	} while (0)
#else
#define LISA_PLY_LOGW(tag, format, ...) ((void)0)
#endif

#if LISA_PLY_LOG_COMPILE_LEVEL >= LISA_PLY_LOG_LEVEL_ERROR
#define LISA_PLY_LOGE(tag, format, ...)                                \
	do {                                                               \
		if (lisa_player_log_get_level() >= LISA_PLY_LOG_LEVEL_ERROR) { \
			PLY_PRINT("[E][" tag "] " format "\n", ##__VA_ARGS__);     \
		}                                                              \
	} while (0)
#else
#define LISA_PLY_LOGE(tag, format, ...) ((void)0)
#endif

#define LISA_PLY_LOG(tag, format, ...)                         \
	do {                                                       \
		PLY_PRINT("[A][" tag "] " format "\n", ##__VA_ARGS__); \
	} while (0)

#endif
