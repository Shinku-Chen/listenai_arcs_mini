#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>
#include <stdbool.h>
#include "lisa_player.h"
#include "lisa_mem.h"
#include "lisa_typedef.h"
#include "lisa_semaphore.h"

// 程序退出信号量
static lisa_semaphore_t *s_exit_sem = NULL;
// 强制退出
static bool s_force_exit = false;
// 播放器句柄
static void *s_player;
// 第二个播放器句柄
static void *s_player_2;
// 播放URL
static char *s_url = NULL;
// 第二个播放URL
static char *s_url_2 = NULL;
// 播放音量
static uint8_t s_vol = 100;
// 播放次数
static uint32_t s_num = 1;
// Log等级
static uint32_t s_loglev = 4;
// 声卡节点
static char *s_card = NULL;

#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
// 存放 Decode 出来的数据
static char *s_dec_path = NULL;
FILE *s_dec_fp = NULL;
#endif

#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
typedef void (*player_data_hook)(const char *const data, uint32_t size);
extern PlayerErr lisa_player_hook_data(PLAYER_HANDLE h, player_data_hook hook, int type);
#endif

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

#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
static void _player_hook_data(const char *const data, uint32_t size)
{
	if (s_dec_fp) {
		fwrite(data, 1, size, s_dec_fp);
	}
}
#endif

int demo_player_cb(PlayerEvt state, int arg1, int arg2, int id)
{
	printf("player evt: %s, arg1: %d, arg2: %d, id: %d\n", PRINT_PLAYER_EVT(state), arg1, arg2, id);
	switch (state) {
		case PLAYER_EVT_PREPARED: {
			lisa_player_play(s_player);
		} break;
		case PLAYER_EVT_ERROR:
		case PLAYER_EVT_PLAYBACK_COMPLETE: {
		#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
			if (s_dec_fp) {
				fflush(s_dec_fp);
				fclose(s_dec_fp);
				s_dec_fp = NULL;
			}
		#endif
			s_num--;
			if (s_exit_sem) {
				lisa_semaphore_give(s_exit_sem);
			}
		} break;
		default:
			break;
	}
	return 0;
}

int demo_player_cb_2(PlayerEvt state, int arg1, int arg2, int id)
{
	printf("player 2 evt: %s, arg1: %d, arg2: %d, id: %d\n", PRINT_PLAYER_EVT(state), arg1, arg2, id);
	switch (state) {
		case PLAYER_EVT_PREPARED: {
			lisa_player_play(s_player_2);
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
		s_force_exit = true;
		if (s_exit_sem) lisa_semaphore_give(s_exit_sem);
	}
}

int parse_argv(int argc, char *argv[])
{
	for (int i = 0; i < argc; i++) {
		printf("%d:%s\n", i, argv[i]);
		if (strncmp(argv[i], "--url=", 6) == 0) {
			s_url = lisa_mem_alloc(strlen(argv[i] + 6) + 1);
			strcpy(s_url, argv[i] + 6);
			printf("play url: %s\n", s_url);
		} else if (strncmp(argv[i], "--vol=", 6) == 0) {
			int user_vol = atoi(argv[i] + 6);
			if (user_vol >= 0 && user_vol <= 100) {
				s_vol = user_vol;
				printf("play volume: %d\n", user_vol);
			} else {
				printf("user volume invalid %d, default: %d\n", user_vol, s_vol);
			}
		} else if (strncmp(argv[i], "--num=", 6) == 0) {
			int user_num = atoi(argv[i] + 6);
			if (user_num > 0) {
				s_num = user_num;
				printf("play times: %d\n", s_num);
			} else {
				printf("user playback times invalid %d, default: %d\n", user_num, s_num);
			}
		} else if (strncmp(argv[i], "--lev=", 6) == 0) {
			int user_loglev = atoi(argv[i] + 6);
			if (user_loglev >= 0 && user_loglev <= 5) {
				s_loglev = user_loglev;
				printf("player log level: %d\n", s_loglev);
			} else {
				printf("user player log level invalid %d, default: %d\n", user_loglev, s_loglev);
			}
		} else if (strncmp(argv[i], "--card=", 7) == 0) {
			s_card = lisa_mem_alloc(strlen(argv[i] + 7) + 1);
			strcpy(s_card, argv[i] + 7);
			printf("play card name: %s\n", s_card);
		} else if (strncmp(argv[i], "--url2=", 7) == 0) {
			s_url_2 = lisa_mem_alloc(strlen(argv[i] + 7) + 1);
			strcpy(s_url_2, argv[i] + 7);
			printf("play url 2: %s\n", s_url_2);
		} else if (strncmp(argv[i], "--version", 9) == 0 || strncmp(argv[i], "-v", 2) == 0) {
			printf("Lisa Player Version: %s\n", lisa_player_get_version());
			return 1;
	#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
		} else if (strncmp(argv[i], "--save=", 7) == 0) {
			s_dec_path = lisa_mem_alloc(strlen(argv[i] + 7) + 1);
			strcpy(s_dec_path, argv[i] + 7);
			printf("decode audio save path: %s\n", s_dec_path);
	#endif
		}
	}

	return 0;
}

int main(int argc, char *argv[])
{
	// 解析参数
	if (parse_argv(argc, argv) != 0) {
		return 0;
	}

	// 没有播放链接
	if (!s_url) {
		printf("No URL specified\n");
		printf("player-demo --url=xxx --vol=100 --num=1\n");
		printf("            --url audio url\n");
		printf("            --vol volume, default: 100\n");
		printf("            --num number of cycles, default: 1\n");
		printf("            --lev player log level, default: 4\n");
		printf("            --card card name, default: default\n");
		printf("            --url2 second audio url\n");
	#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
		printf("            --save save decode audio path\n");
	#endif
		printf("            --version show player version\n");
		return 0;
	}

	// 拦截信号
	signal(SIGINT, handle_signal);
	signal(SIGTERM, handle_signal);
	// 程序退出信号量
	s_exit_sem = lisa_semaphore_create(2);
	if (!s_exit_sem) {
		printf("Create semaphore fail\n");
		return 0;
	}
	// 设置Player Debug日志
	lisa_player_set_loglev(s_loglev);
	// 创建播放器
	if (s_card != NULL) {
		s_player = lisa_player_create_by_card("demo-player", 3, s_card);
	}  else {
		s_player = lisa_player_create("demo-player", 3);
	}

#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
	if (s_dec_path != NULL) {
		lisa_player_hook_data(s_player, _player_hook_data, 2);
		s_dec_fp = fopen(s_dec_path, "wb");
		if (!s_dec_fp) {
			printf("open %s path with \"wb\" fail\n", s_dec_path);
		}
	}
#endif
	// 设置回调函数
	lisa_player_set_callback(s_player, demo_player_cb);
	// 设置URL, 在Callback Prepared后调用Play开始播放
	lisa_player_seturl(s_player, s_url);
	lisa_player_set_vol(s_player, s_vol);

	if (s_url_2 != NULL) {
		s_player_2 = lisa_player_create_by_card("demo-player-2", 4, "default");
		lisa_player_set_callback(s_player_2, demo_player_cb_2);
		lisa_player_seturl(s_player_2, s_url_2);
		lisa_player_set_vol(s_player_2, s_vol * 2);
	}

	// 等待程序退出
	while(true) {
		lisa_semaphore_take(s_exit_sem, LISA_OS_WAIT_FOREVER);
		if (s_force_exit) {
			break;
		} else if (s_num > 0) {
			if (s_url) {
				printf("%d play complete, ready next\n", s_num + 1);
				lisa_player_reset(s_player);
				lisa_player_seturl(s_player, s_url);
			}
		} else {
			printf("all play complete\n");
			break;
		}
	}
	lisa_semaphore_delete(s_exit_sem);

	// 释放资源
	printf("\n>>>>>>>>>> Clean Resource\n\n");
	lisa_player_destory(s_player);
	if (s_player_2) lisa_player_destory(s_player_2);
	if (s_url) lisa_mem_free(s_url);
	if (s_url_2) lisa_mem_free(s_url_2);
	if (s_card) lisa_mem_free(s_card);
#if defined(R328_PLATFORM) || defined(R528_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
	if (s_dec_path) lisa_mem_free(s_dec_path);
#endif

	printf("\n>>>>>>>>>> Clean End\n");
	return 0;
}