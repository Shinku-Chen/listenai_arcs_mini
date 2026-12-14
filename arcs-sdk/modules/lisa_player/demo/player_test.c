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
#include "mempool_util.h"

// 是否检测内存池变化
// #define DEMO_CHECK_MEMPOOL

// #define USE_PCM_PLAY_DEMO

static lisa_semaphore_t *g_sem = NULL;
static lisa_semaphore_t *g_thread_sem = NULL;
static void *g_player;
static bool g_td_run = false;
static bool g_td_launch = false;
static lisa_thread_t *g_thread;
static lisa_thread_t *g_pcm_thread;

#ifdef DEMO_CHECK_MEMPOOL
static bool g_mem_td_run = false;
static lisa_thread_t *g_mem_thread;
static lisa_semaphore_t *g_mem_thread_sem = NULL;
#endif
// #define DEMO_URL_1 "local_test.mp3"
// #define DEMO_URL_1 "https://audio.leting.io/ca326c78fc34de27134a7436c5f69338.mp3"
// #define DEMO_URL_1                                                            \
// 	"http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/" \
// 	"%E9%9D%92%E8%97%8F%E9%AB%98%E5%8E%9F.mp3"
// #define DEMO_URL_1 \
// #define DEMO_URL_1 "chinese.mp3"
// #define DEMO_URL_1 "chinese.wav"
// #define DEMO_URL_1 "https://audio.leting.io/ca326c78fc34de27134a7436c5f69338.mp3"
// #define DEMO_URL_1 "http://live.ximalaya.com/radio-first-page-app/live/1065/64.m3u8?transcode=ts"
// #define DEMO_URL_1 "64.m3u8"
// #define DEMO_URL_1 "/uaibot/sounds/welcome.mp3"
// #define DEMO_URL_1                                                            \
// 	"http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/" \
// 	"%E9%9D%92%E8%97%8F%E9%AB%98%E5%8E%9F.mp3"
#define DEMO_URL_1 \
	"http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/" \
	"%E9%9D%92%E8%97%8F%E9%AB%98%E5%8E%9F.mp3"
// #define DEMO_URL_1 \
// 	"http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/test_audio_1.wav"
// #define DEMO_URL_1                                                            \
// 	"http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/" \
// #define DEMO_URL_1 "test_audio.wav"
#define DEMO_URL_2                                                            \
	"http://listenai-firmware-delivery.oss-cn-beijing.aliyuncs.com/haier-ac/" \
	"%E9%9D%92%E8%97%8F%E9%AB%98%E5%8E%9F.mp3"
// #define DEMO_URL_1 "VBR_music.mp3"
// #define DEMO_URL_1 "test_audio.mp3"
// #define DEMO_URL_1 "chinese.mp3"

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
#ifdef USE_PCM_PLAY_DEMO
char *fileBuf = NULL;
int fileLen = 0;

int load_file(char *name)
{
	FILE *fp = fopen(name, "rb");
	if (fp) {
		fseek(fp, 0L, SEEK_END);
		fileLen = ftell(fp);
		fseek(fp, 0L, SEEK_SET);
		printf("file length = %d\n", fileLen);
		fileBuf = (char *)calloc(1, fileLen);
		int len = fread(fileBuf, 1, fileLen, fp);
		if (len == 0) {
			free(fileBuf);
			fclose(fp);
			printf("fread failed\n");
			return -1;
		}
		fclose(fp);
		return 0;
	}
	return -1;
}
#endif

void _main_td_func(void *arg)
{
	lisa_thread_mdelay(1 * 1000);

	uint32_t dur = lisa_player_get_duration(g_player);
	uint32_t pos = lisa_player_get_pos(g_player);
	printf("player duration 1: %dms, pos %dms\n", dur, pos);

	lisa_player_seek(g_player, 8000);
	lisa_thread_mdelay(1 * 1000);
	if (!g_td_run) goto THREAD_EXIT;

	dur = lisa_player_get_duration(g_player);
	pos = lisa_player_get_pos(g_player);
	printf("player duration 2: %dms, pos %dms\n", dur, pos);

	lisa_thread_mdelay(3 * 1000);
	if (!g_td_run) goto THREAD_EXIT;
	// 模拟暂停
	lisa_player_pause(g_player);

	lisa_thread_mdelay(3 * 1000);
	if (!g_td_run) goto THREAD_EXIT;
	// 模拟恢复
	lisa_player_resume(g_player);

	lisa_thread_mdelay(3 * 1000);
	if (!g_td_run) goto THREAD_EXIT;
	// 模拟停止
	lisa_player_stop(g_player);

	lisa_thread_mdelay(3 * 1000);
	if (!g_td_run) goto THREAD_EXIT;
	// 模拟重置
	lisa_player_reset(g_player);

	lisa_thread_mdelay(3 * 1000);
	if (!g_td_run) goto THREAD_EXIT;

	lisa_player_seturl(g_player, DEMO_URL_2);

	dur = lisa_player_get_duration(g_player);
	pos = lisa_player_get_pos(g_player);
	printf("player duration 3: %dms, pos %dms\n", dur, pos);

THREAD_EXIT:
	printf("exit thread");
	if (g_thread_sem) lisa_semaphore_give(g_thread_sem);
	g_td_run = false;
}

int demo_player_cb(PlayerEvt state, int arg1, int arg2, int id)
{
	printf("player evt: %s, arg1: %d, arg2: %d, id: %d\n", PRINT_PLAYER_EVT(state), arg1, arg2, id);
	switch (state) {
		case PLAYER_EVT_PREPARED: {
			lisa_player_play(g_player);
			// lisa_player_pause(g_player);

			// if(!g_td_launch) {
			// 	lisa_thread_attr_t attr;
			// 	attr.name = (uint8_t *)("main-demo");
			// 	attr.priority = 6;
			// 	attr.stack_size = 2 * 1024;
			// 	g_td_run = true;
			// 	g_thread = lisa_thread_create(&attr, _main_td_func, NULL);
			// 	g_td_launch = true;
			// }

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

#ifdef DEMO_CHECK_MEMPOOL
static void _mem_td_func(void *arg)
{
	while (g_mem_td_run) {
		mempool_usage();
		lisa_thread_mdelay(1 * 1000);
	}

	mempool_usage();
	lisa_semaphore_give(g_mem_thread_sem);
}

static void _start_mem_check()
{
	g_mem_thread_sem = lisa_semaphore_create(1);

	lisa_thread_attr_t attr;
	attr.name = (uint8_t *)("mem-check");
	attr.priority = 6;
	attr.stack_size = 1 * 1024;

	g_mem_td_run = true;
	g_mem_thread = lisa_thread_create(&attr, _mem_td_func, NULL);
}

static void _stop_mem_check()
{
	g_mem_td_run = false;
	lisa_semaphore_take(g_mem_thread_sem, LISA_OS_WAIT_FOREVER);

	lisa_semaphore_delete(g_mem_thread_sem);
	lisa_thread_delete(g_mem_thread);
}
#else
static void _start_mem_check() {}
static void _stop_mem_check() {}
#endif

bool pcm_is_stop = false;
void _pcm_player_stop(void *arg)
{
	printf("lisa_player_stop_sync sleep start\n");
	lisa_thread_mdelay(3000);
	printf("lisa_player_stop_sync sleep end\n");
	pcm_is_stop = true;
	printf("lisa_player_stop_sync start\n");
	lisa_player_stop_sync(g_player);
	printf("lisa_player_stop_sync out\n");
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
	// 线程退出信号量
	g_thread_sem = lisa_semaphore_create(2);
	if (!g_thread_sem) {
		printf("Create thread semaphore fail\n");
		lisa_semaphore_delete(g_sem);
		return 0;
	}
	// 设置Player Debug日志
	lisa_player_set_loglev(4);
	// 创建播放器
	g_player = lisa_player_create("demo-player", 3);
	// 检测Mempool使用情况
	_start_mem_check();
	// 设置回调函数
	lisa_player_set_callback(g_player, demo_player_cb);
// 设置URL, 在Callback Prepared后调用Play开始播放
#ifndef USE_PCM_PLAY_DEMO
	lisa_player_seturl(g_player, DEMO_URL_1);
	lisa_player_set_vol(g_player, 100);

	// lisa_thread_mdelay(5 * 1000);
	// // lisa_player_pause(g_player);
	// uint32_t dur = lisa_player_get_duration(g_player);
	// uint32_t pos = lisa_player_get_pos(g_player);
	// printf("player duration 1: %dms, pos %dms\n", dur, pos);

	// lisa_thread_mdelay(5 * 1000);
	// lisa_player_seek(g_player, 80000);
	// // lisa_thread_mdelay(5 * 1000);
	// // lisa_player_resume(g_player);
	// // lisa_thread_mdelay(1 * 1000);
	// dur = lisa_player_get_duration(g_player);
	// pos = lisa_player_get_pos(g_player);
	// printf("player duration 2: %dms, pos %dms\n", dur, pos);

#else
	AudioFormat format;
	format.bits = 16;
	format.channel = 1;
	format.samplerate = 16000;
	lisa_player_start_pcm_mode(g_player, format);
	lisa_player_set_vol(g_player, 100);
	// lisa_thread_mdelay(3000);
	// lisa_player_set_playback_format(g_player, format);

	lisa_thread_attr_t attr;
	attr.name = (uint8_t *)("main-demo");
	attr.priority = 6;
	attr.stack_size = 2 * 1024;
	g_thread = lisa_thread_create(&attr, _pcm_player_stop, NULL);
	pcm_is_stop = false;
	load_file("hh.pcm");
	int rc;
	int playsize = 320;
	bool is_eos = false;
	for (int i = 0; i < fileLen; i += playsize) {
		int nPlaySize = playsize;
		if ((i + playsize) >= fileLen) {
			nPlaySize = fileLen - i;
			is_eos = true;
		}
		if (pcm_is_stop) {
			printf("pcm_is_stop !!!!!\n");
			break;
		}
		
		if (is_eos) {
			printf("lisa_player_write_pcm_data_eos : %d \n", nPlaySize);
			rc = lisa_player_write_pcm_data(g_player, fileBuf + i, nPlaySize);
			rc = lisa_player_write_pcm_data_eos(g_player, NULL, 0);
			if (rc != 0) {
				break;
			}
		} else {
			// printf("lisa_player_write_pcm_data : %d \n", nPlaySize);
			rc = lisa_player_write_pcm_data(g_player, fileBuf + i, nPlaySize);
			if (rc != 0) {
				break;
			}
		}
	}

	lisa_thread_mdelay(3000);
	// lisa_player_start_pcm_mode(g_player, format);
	// is_eos = false;
	// for (int i = 0; i < fileLen; i += playsize) {
	// 	int nPlaySize = playsize;
	// 	if ((i + playsize) >= fileLen) {
	// 		nPlaySize = fileLen - i;
	// 		is_eos = true;
	// 	}
	// 	if (is_eos) {
	// 		printf("lisa_player_write_pcm_data_eos : %d \n", nPlaySize);
	// 		rc = lisa_player_write_pcm_data(g_player, fileBuf + i, nPlaySize);
	// 		rc = lisa_player_write_pcm_data_eos(g_player, NULL, 0);
	// 		if (rc != 0) {
	// 			break;
	// 		}
	// 	} else {
	// 		// printf("lisa_player_write_pcm_data : %d \n", nPlaySize);
	// 		rc = lisa_player_write_pcm_data(g_player, fileBuf + i, nPlaySize);
	// 		if (rc != 0) {
	// 			break;
	// 		}
	// 	}
	// }
#endif

	// 等待程序退出
	printf("Wait exit ......\n");
	lisa_semaphore_take(g_sem, LISA_OS_WAIT_FOREVER);
	lisa_semaphore_delete(g_sem);
	g_sem = NULL;
	printf("Exit now ......\n");

	// 等待线程退出
	if (g_td_run) {
		g_td_run = false;
		lisa_semaphore_take(g_thread_sem, LISA_OS_WAIT_FOREVER);
	}
	lisa_semaphore_delete(g_sem);
	// 释放资源
	printf("\n>>>>>>>>>> Clean Resource\n\n");
	if (g_thread) lisa_thread_delete(g_thread);
	lisa_player_destory(g_player);

	_stop_mem_check();
	printf("\n>>>>>>>>>> Clean End\n");
	return 0;
}
