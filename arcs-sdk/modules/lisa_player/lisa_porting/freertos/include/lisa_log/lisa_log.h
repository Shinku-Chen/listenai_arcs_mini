#ifndef __LISA_RTT_LOG__
#define __LISA_RTT_LOG__

// #include <stdio2.h>
#include <stdint.h>
#include <shell.h>
#include <FreeRTOS.h>
#include <task.h>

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
int lisa_log_set_level(uint8_t level);

/**
 * @brief 获取LOG等级
 * @return log level
 */
uint8_t lisa_log_get_level();

#define LISA_LOGV(tag, format, ...)                          \
	do {                                                     \
		if (lisa_log_get_level() >= LOG_LEVEL_VERBOSE) {     \
			listenai_print(tag, "V", format, ##__VA_ARGS__); \
		}                                                    \
	} while (0)

#define LISA_LOGD(tag, format, ...)                          \
	do {                                                     \
		if (lisa_log_get_level() >= LOG_LEVEL_DEBUG) {       \
			listenai_print(tag, "D", format, ##__VA_ARGS__); \
		}                                                    \
	} while (0)

#define LISA_DBG_STR_MAX_LEN (450)
#define LISA_LOGD_STR(tag, data, len, format, ...)                               \
	do {                                                                         \
		if (lisa_log_get_level() >= LOG_LEVEL_DEBUG) {                           \
			TaskHandle_t task = xTaskGetCurrentTaskHandle();                     \
			char *name = pcTaskGetTaskName(task);                                \
			printk("[D][%s # " tag "] " format, name, ##__VA_ARGS__);             \
			int index_1 = len / LISA_DBG_STR_MAX_LEN;                            \
			int index_2 = len % LISA_DBG_STR_MAX_LEN;                            \
			int cycle = index_1 + ((index_2 == 0) ? 0 : 1);                      \
			int last_len = (index_1 == 1 && index_2 == 0) ? len : index_2;       \
			char *print_string = lisa_mem_alloc(LISA_DBG_STR_MAX_LEN + 1);       \
			int copy_len = 0;                                                    \
			for (int i = 0; i < cycle; i++) {                                    \
				copy_len = (i == (cycle - 1)) ? last_len : LISA_DBG_STR_MAX_LEN; \
				memcpy(print_string, data + i * LISA_DBG_STR_MAX_LEN, copy_len); \
				print_string[copy_len] = '\0';                                   \
				printk("%s", print_string);                                      \
			}                                                                    \
			printk("\n");                                                        \
			lisa_mem_free(print_string);                                         \
		}                                                                        \
	} while (0)

#define LISA_LOGI(tag, format, ...)                          \
	do {                                                     \
		if (lisa_log_get_level() >= LOG_LEVEL_INFO) {        \
			listenai_print(tag, "I", format, ##__VA_ARGS__); \
		}                                                    \
	} while (0)

#define LISA_LOGW(tag, format, ...)                          \
	do {                                                     \
		if (lisa_log_get_level() >= LOG_LEVEL_WARN) {        \
			listenai_print(tag, "W", format, ##__VA_ARGS__); \
		}                                                    \
	} while (0)

#define LISA_LOGE(tag, format, ...)                          \
	do {                                                     \
		if (lisa_log_get_level() >= LOG_LEVEL_ERROR) {       \
			listenai_print(tag, "E", format, ##__VA_ARGS__); \
		}                                                    \
	} while (0)

#define LISA_LOG(tag, format, ...)                                            \
	do {                                                                      \
		listenai_print(tag, "I", COR_FG_YELLOW format CORDEF, ##__VA_ARGS__); \
	} while (0)

#define LISA_LOGB(tag, buf, len, format, ...)               \
	do {                                                    \
		printk("[I][" tag "] " format ": ", ##__VA_ARGS__); \
		for (int i = 0; i < len; i++) {                     \
			printk("%d ", buf[i]);                          \
		}                                                   \
		printk("\n");                                       \
	} while (0)

#define listenai_print(tag, level_info, format, ...)                                \
	do {                                                                            \
		TaskHandle_t task = xTaskGetCurrentTaskHandle();                            \
		char *name = pcTaskGetTaskName(task);                                       \
		printk("[%s][%s # " tag "] " format "\n", level_info, name, ##__VA_ARGS__); \
	} while (0)

#endif  // __LISA_RTT_LOG__
