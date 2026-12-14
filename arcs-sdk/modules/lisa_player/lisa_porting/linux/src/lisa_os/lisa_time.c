#include <stdlib.h>
#include <stdio.h>
#include <lisa_time.h>
#include <time.h>

/**
 * @brief 获取系统ticks数
 * 
 * @return uint64_t 
 */
uint64_t lisa_os_get_tick_ms(void)
{
	struct timespec lock_time;
	/* tick 用单调时钟，避免系统校时影响超时和耗时计算。 */
	clock_gettime(CLOCK_MONOTONIC, &lock_time);

	return (uint64_t)(lock_time.tv_sec * 1000 + lock_time.tv_nsec / 1000000);
}
/**
 * @brief 获取系统时间
 * 
 * @return uint32_t 
 */
uint32_t lisa_os_get_time(void)
{
	struct timespec lock_time;
	clock_gettime(CLOCK_REALTIME, &lock_time);

	return (uint32_t)(lock_time.tv_sec);
}

/**
 * @brief 随机数生成器
 * 
 * @return uint32_t 
 */
uint32_t lisa_rand32(void)
{
	struct timespec lock_time;
	clock_gettime(CLOCK_REALTIME, &lock_time);
	srand(lock_time.tv_nsec);
	return rand();
}
