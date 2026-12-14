#include <lisa_log.h>

// 默认输出日志等级
static uint8_t log_level = (LOG_LEVEL_DEBUG);

int lisa_log_set_level(uint8_t level)
{
	if (level > LOG_LEVEL_VERBOSE) {
		log_level = LOG_LEVEL_VERBOSE;
	} else if (level < LOG_LEVEL_NONE) {
		log_level = LOG_LEVEL_NONE;
	} else {
		log_level = level;
	}
	return 0;
}

inline uint8_t lisa_log_get_level()
{
	return log_level;
}