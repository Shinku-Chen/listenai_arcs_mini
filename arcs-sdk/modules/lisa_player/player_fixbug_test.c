#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>
#include <math.h>

#include "lisa_player.h"

#include <lisa_thread.h>
#include <lisa_time.h>
#include <lisa_semaphore.h>
#include <lisa_typedef.h>

// 播放器句柄
static void *g_player;
// 循环播放计数
static uint32_t g_loop_count = 0;
// 播放线程
static lisa_thread_t *g_thread;
// 退出程序信号量
static lisa_semaphore_t *g_sem = NULL;
// 结束循环播放
static bool g_end_loop = false;
// 结束循环空函数
static bool g_looping = false;

#define DEMO_URL "/mnt/UDISK/setVol.mp3"

#define PRINT_PLAYER_EVT(evt)                                             \
	((evt == PLAYER_EVT_ERROR)                      ? "error"             \
			: (evt == PLAYER_EVT_PREPARED)          ? "prepared"          \
			: (evt == PLAYER_EVT_PLAYING)           ? "playing"           \
			: (evt == PLAYER_EVT_PAUSED)            ? "paused"            \
			: (evt == PLAYER_EVT_STOPED)            ? "stoped"            \
			: (evt == PLAYER_EVT_NEARLY_COMPLETE)   ? "nearly_complete"   \
			: (evt == PLAYER_EVT_PLAYBACK_COMPLETE) ? "playback_complete" \
			: (evt == PLAYER_EVT_SEEKING)           ? "seeking"           \
			: (evt == PLAYER_EVT_SEEK_COMPLETE)     ? "seek_complete"     \
													: "other")

void _loop_func(void *arg)
{
	int index = *((int *)arg);
	free(arg);

	uint32_t rand = 0;
	double result = 0;
	while(g_looping)
	{
		rand = lisa_rand32();
		result = sqrt(rand + 111.11f);
		// printf("%dth thread, sqrt(%f) = %f\n", index, rand + 111.11f, result);
	}
}

static lisa_thread_t * create_while_thread(int index)
{
	uint8_t tname[16] = {'\0'};
	sprintf(tname, "loop_%d", index);
	lisa_thread_attr_t attr;
	attr.name = tname;
	attr.priority = 10;
	attr.stack_size = 1024;

	int *param = malloc(sizeof(int));
	*param = index;

	return lisa_thread_create(&attr, _loop_func, param);
}

static void destory_while_thread(lisa_thread_t *thread)
{
	lisa_thread_mdelay(10);

	lisa_thread_delete(thread);
}

#define TEST_THREAD_NUM (370)
void _loop_test_td_func(void *arg)
{
	g_looping = true;

	lisa_thread_t* threads[TEST_THREAD_NUM] = {NULL};
	for (int i = 0; i < TEST_THREAD_NUM; i++)
	{
		threads[i] = create_while_thread(i + 1);
		printf("create %dth thread %p\n", i + 1, threads[i]);
	}

	while (!g_end_loop) {
		g_loop_count++;
		printf("\nplayer loop test %d: %s\n\n", g_loop_count, DEMO_URL);
		lisa_player_seturl(g_player, DEMO_URL);

		lisa_thread_mdelay(8 * 1000);
		lisa_player_stop_sync(g_player);
	}

	g_looping = false;
	for (int i = 0; i < TEST_THREAD_NUM; i++)
	{
		destory_while_thread(threads[i]);
	}

	if (g_sem) {
		lisa_semaphore_give(g_sem);
	}
}

int demo_player_cb(PlayerEvt evt, int arg1, int arg2, int id)
{
	printf("player evt: %s, arg1: %d, arg2: %d\n", PRINT_PLAYER_EVT(evt), arg1, arg2);
	switch (evt) {
		case PLAYER_EVT_PREPARED: {
			lisa_player_play(g_player);
		} break;
		case PLAYER_EVT_ERROR:
		case PLAYER_EVT_PLAYBACK_COMPLETE: {
		} break;
		default:
			break;
	}
	return 0;
}

// 处理信号
static void handle_signal(int sig)
{
	if (sig == SIGINT || sig == SIGTERM) {
		printf("\n>>>>>>>>>> Received signal %d, exit application\n\n", sig);
		g_end_loop = true;
	}
}
// 是否检测Ctrl+C
static bool g_has_signal = true;
void parse_argv(int argc, char *argv[])
{
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "nos") == 0) {
			g_has_signal = false;
		}
	}
}

int main(int argc, char *argv[])
{
	// 解析参数
	parse_argv(argc, argv);
	// 拦截信号
	if (g_has_signal) {
		printf("Need to intercept signal\n");
		signal(SIGINT, handle_signal);
		signal(SIGTERM, handle_signal);
	} else {
		printf("No need to intercept signal\n");
	}
	// 程序退出信号量
	g_sem = lisa_semaphore_create(2);
	if (!g_sem) {
		printf("Create semaphore fail\n");
		return 0;
	}
	// 设置Player Debug日志
	lisa_player_set_loglev(4);
	// 创建播放器
	g_player = lisa_player_create("demo-player", 0);
	// 设置回调函数
	lisa_player_set_callback(g_player, demo_player_cb);

	lisa_thread_attr_t attr;
	attr.name = (uint8_t *)("loop-play-test");
	attr.priority = 6;
	attr.stack_size = 2 * 1024;
	g_thread = lisa_thread_create(&attr, _loop_test_td_func, NULL);

	// 等待程序退出
	printf("Wait exit ......\n");
	lisa_semaphore_take(g_sem, LISA_OS_WAIT_FOREVER);
	lisa_semaphore_delete(g_sem);
	g_sem = NULL;
	printf("Exit now ......\n");
	// 释放资源
	printf("\n>>>>>>>>>> Clean Resource\n\n");
	if (g_thread) lisa_thread_delete(g_thread);
	lisa_player_destory(g_player);
	printf("\n>>>>>>>>>> Clean End\n");
	return 0;
}