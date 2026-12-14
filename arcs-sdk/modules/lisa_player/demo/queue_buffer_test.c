#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>

#include <player_log.h>
#include <lisa_mem.h>
#include <lisa_thread.h>
#include "queue_buffer.h"

#include "mempool_util.h"

static lisa_thread_t *s_prod_td;
static lisa_thread_t *s_cons_td;
static queue_buffer_t *s_que_buf;

static bool s_run_prod = true;
static bool s_run_cons = true;
static uint8_t *addr = NULL;

#define TEST_QUE_MEM_SIZE (16 * 1024)
#define TAG "main"

void _production_func(void *arg)
{
	uint8_t test_data[60] = {0};

	uint32_t test_index = 1;

	while (s_run_prod && test_index < 64) {
		memset(test_data, 0, 64);
		for (int i = 0; i < test_index; i++) {
			if (i > 35) {
				test_data[i] = 'a' + (i - 36);
			} else if (i > 9) {
				test_data[i] = 'A' + (i - 10);
			} else {
				test_data[i] = '0' + i;
			}
		}
		LISA_PLY_LOGD(TAG, ">>>>>>>>>> buf: %d \"%s\"", test_index, test_data);
		queue_buf_put(s_que_buf, test_data, test_index++);
		lisa_thread_yield();
	}
}

void _consumption_func(void *arg)
{
	que_buf_get_param_t param;
	param.user_buf_size = 4096;
	param.user_buf = lisa_mem_alloc(param.user_buf_size);
	param.user_realloc = lisa_mem_realloc;

	while (s_run_cons) {
		uint8_t *data = NULL;
		int16_t len;
		queue_buf_get(s_que_buf, &len, &param);
		if (data) {
			LISA_PLY_LOGD(TAG, "<<<<<<<<<< buf: %d \"%s\"", len, data);
		}
		lisa_thread_mdelay(10);
	}

	if (param.user_buf) {
		lisa_mem_free(param.user_buf);
	}
}

int main(int argc, char *argv[])
{
	mempool_init(20 * 1024);

	addr = mempool_malloc(TEST_QUE_MEM_SIZE * sizeof(uint8_t));
	LISA_PLY_LOGI(TAG, "malloc addr %p", addr);
	que_buf_func func = {
		.m_malloc = mempool_malloc,
		.m_free = mempool_free,
	};
	s_que_buf = queue_buf_create("test", addr, TEST_QUE_MEM_SIZE, 2, func);

	lisa_thread_attr_t attr;
	attr.name = (uint8_t *)("test_1");
	attr.priority = 5;
	attr.stack_size = 2 * 1024;
	s_prod_td = lisa_thread_create(&attr, _production_func, NULL);

	lisa_thread_attr_t attr_2;
	attr.name = (uint8_t *)("test_2");
	attr.priority = 5;
	attr.stack_size = 2 * 1024;
	s_cons_td = lisa_thread_create(&attr_2, _consumption_func, NULL);

	while (s_run_prod || s_run_cons) {
		lisa_thread_mdelay(1 * 1000);
	}

	queue_buf_destory(s_que_buf);
	lisa_thread_delete(s_prod_td);
	lisa_thread_delete(s_cons_td);
	free(addr);
	mempool_uninit();
	return 0;
}