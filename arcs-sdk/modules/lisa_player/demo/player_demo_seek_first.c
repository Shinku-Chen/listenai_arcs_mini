#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>

#include "lisa_player.h"

#include <lisa_thread.h>
#include <lisa_time.h>
#include <lisa_semaphore.h>
#include <lisa_typedef.h>

// 播放器句柄
static void *g_player;
// 退出程序信号量
static lisa_semaphore_t *g_sem = NULL;
// 退出测试标记
bool g_exit_test = false;

#define DEMO_URL "https://audio.leting.io/ca326c78fc34de27134a7436c5f69338.mp3"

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

int demo_player_cb(PlayerEvt evt, int arg1, int arg2, int id)
{
	printf("player evt: %s, arg1: %d, arg2: %d\n", PRINT_PLAYER_EVT(evt), arg1, arg2);
	switch (evt) {
		case PLAYER_EVT_PREPARED: {
			lisa_player_seek(g_player, 1 * 1000);
		} break;
		case PLAYER_EVT_SEEKING: {
			printf("player seeking, arg1: %d, arg2: %d\n", arg1, arg2);
		} break;
		case PLAYER_EVT_SEEK_COMPLETE: {
			lisa_player_play(g_player);
		} break;
		case PLAYER_EVT_ERROR:
		case PLAYER_EVT_PLAYBACK_COMPLETE: {
			printf("\n>>>>>>>>>> Play complete, exit application\n\n");
			if (g_sem) lisa_semaphore_give(g_sem);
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
		if (g_sem) lisa_semaphore_give(g_sem);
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
	// 设置URL, 在Callback Prepared后调用Play开始播放
	lisa_player_seturl(g_player, DEMO_URL);

	// 等待程序退出
	printf("Wait exit ......\n");
	lisa_semaphore_take(g_sem, LISA_OS_WAIT_FOREVER);
	g_exit_test = true;
	printf("Exit now ......\n");

	// 删除信号量
	lisa_semaphore_delete(g_sem);
	g_sem = NULL;

	// 释放资源
	printf("\n>>>>>>>>>> Clean Resource\n\n");
	lisa_player_destory(g_player);
	printf("\n>>>>>>>>>> Clean End\n");
	return 0;
}
