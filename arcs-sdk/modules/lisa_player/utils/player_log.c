#include "player_log.h"

// 默认输出日志等级
static uint32_t lisa_ply_log_level =
	LISA_PLY_LOG_COMPILE_LEVEL < LISA_PLY_LOG_LEVEL_DEBUG ?
	LISA_PLY_LOG_COMPILE_LEVEL : LISA_PLY_LOG_LEVEL_DEBUG;

int lisa_player_log_set_level(int level)
{
	if (level > LISA_PLY_LOG_COMPILE_LEVEL) {
		lisa_ply_log_level = LISA_PLY_LOG_COMPILE_LEVEL;
	} else if (level < LISA_PLY_LOG_LEVEL_NONE) {
		lisa_ply_log_level = LISA_PLY_LOG_LEVEL_NONE;
	} else {
		lisa_ply_log_level = level;
	}
	return 0;
}

uint8_t lisa_player_log_get_level(void)
{
	return lisa_ply_log_level;
}
