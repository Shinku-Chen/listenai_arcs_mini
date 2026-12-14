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
// 循环播放计数
static uint32_t g_loop_count = 0;
// 播放事件
static PlayerEvt g_evt;
// 播放线程
static lisa_thread_t *g_thread;
// Seek线程
static lisa_thread_t *g_seek_thread;
// Seek信号量
static lisa_semaphore_t *g_seek_sem = NULL;
// 退出程序信号量
static lisa_semaphore_t *g_sem = NULL;
// 退出测试标记
bool g_exit_test = false;

#define DEMO_URL_1 "https://audio.leting.io/ca326c78fc34de27134a7436c5f69338.mp3"
#define DEMO_URL_2                                                             \
	"https://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/" \
	"%E9%9D%92%E8%97%8F%E9%AB%98%E5%8E%9F.mp3"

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

void _seek_test_td_func(void *arg)
{
	lisa_thread_mdelay(1 * 1000);

	uint32_t dur = lisa_player_get_duration(g_player);
	printf("player duration: %d ms\n", dur);

	uint32_t pos = 0;
	uint32_t next_pos = 0;
	for (int i = 0; i < 180; i++) {
		if (g_evt == PLAYER_EVT_ERROR || g_evt == PLAYER_EVT_PLAYBACK_COMPLETE) break;
		// 当前播放位置
		pos = lisa_player_get_pos(g_player);
		printf("player position %d-1: pos %d ms, dur %d ms\n", i, pos, dur);

		// 延迟1000 ms后的位置
		lisa_thread_mdelay(1000);
		pos = lisa_player_get_pos(g_player);
		printf("player position %d-2: pos %d ms, dur %d ms\n", i, pos, dur);

		// Seek 1S
		next_pos = pos + 1000;
		if(next_pos < dur) {
			lisa_player_seek(g_player, next_pos);
			// 等待Seek Complete
			lisa_semaphore_take(g_seek_sem, LISA_OS_WAIT_FOREVER);

			if (g_exit_test) {
				lisa_semaphore_give(g_sem);
				printf("exit seek loop test\n");
				break;
			}
		} else {
			printf("next seek pos %d ms > duration %d ms\n", next_pos, dur);
		}
	}
}

void _seek_play_test_td_func(void *arg)
{
	g_loop_count++;

	lisa_thread_mdelay(3 * 1000);

	const char *url = (g_loop_count % 2 == 0) ? DEMO_URL_1 : DEMO_URL_2;
	printf("\nplayer seek play %d: %s\n\n", g_loop_count, url);
	lisa_player_seturl(g_player, url);
}

int demo_player_cb(PlayerEvt evt, int arg1, int arg2, int id)
{
	printf("player evt: %s, arg1: %d, arg2: %d\n", PRINT_PLAYER_EVT(evt), arg1, arg2);
	g_evt = evt;
	switch (evt) {
		case PLAYER_EVT_PREPARED: {
			lisa_player_play(g_player);

			lisa_thread_attr_t attr;
			attr.name = (uint8_t *)("seek-test");
			attr.priority = 6;
			attr.stack_size = 2 * 1024;
			g_seek_thread = lisa_thread_create(&attr, _seek_test_td_func, NULL);
		} break;
		case PLAYER_EVT_SEEK_COMPLETE: {
			lisa_semaphore_give(g_seek_sem);
		} break;
		case PLAYER_EVT_ERROR:
		case PLAYER_EVT_PLAYBACK_COMPLETE: {
			if (g_seek_thread) {
				lisa_semaphore_give(g_seek_sem);
				lisa_thread_delete(g_seek_thread);
				g_seek_thread = NULL;
			}
			if (g_thread) {
				lisa_thread_delete(g_thread);
				g_thread = NULL;
			}
			lisa_thread_attr_t attr;
			attr.name = (uint8_t *)("seek-play-test");
			attr.priority = 6;
			attr.stack_size = 2 * 1024;
			g_seek_thread = lisa_thread_create(&attr, _seek_play_test_td_func, NULL);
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
	// Seek信号量
	g_seek_sem = lisa_semaphore_create(2);
	if (!g_seek_sem) {
		printf("Create seek semaphore fail\n");
		lisa_semaphore_delete(g_sem);
		return 0;
	}
	// 设置Player Debug日志
	lisa_player_set_loglev(1);
	// 创建播放器
	g_player = lisa_player_create("demo-player", 0);
	// 设置回调函数
	lisa_player_set_callback(g_player, demo_player_cb);
	// 设置URL, 在Callback Prepared后调用Play开始播放
	lisa_player_seturl(g_player, DEMO_URL_1);

	// 等待程序退出
	printf("Wait exit ......\n");
	lisa_semaphore_take(g_sem, LISA_OS_WAIT_FOREVER);
	g_exit_test = true;
	printf("Exit now ......\n");

	// 退出循环测试
	lisa_semaphore_give(g_seek_sem);
	lisa_semaphore_delete(g_seek_sem);
	g_seek_sem = NULL;

	// 删除信号量
	lisa_semaphore_take(g_sem, LISA_OS_WAIT_FOREVER);
	lisa_semaphore_delete(g_sem);
	g_sem = NULL;

	// 释放资源
	printf("\n>>>>>>>>>> Clean Resource\n\n");
	if (g_seek_thread) lisa_thread_delete(g_seek_thread);
	if (g_thread) lisa_thread_delete(g_thread);
	lisa_player_destory(g_player);
	printf("\n>>>>>>>>>> Clean End\n");
	return 0;
}
