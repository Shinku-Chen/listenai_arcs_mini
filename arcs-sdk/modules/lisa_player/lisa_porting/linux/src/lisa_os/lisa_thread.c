#include <lisa_mem.h>
#include <lisa_log.h>
#include <lisa_thread.h>
#include <pthread.h>
#include <unistd.h>
#include <limits.h>

#define TAG "lisa_thread"

/**
 * @brief 线程创建
 * 
 * @param attr 
 * @param entry 
 * @param arg 
 * @return lisa_thread_t* 
 */
lisa_thread_t *lisa_thread_create(const lisa_thread_attr_t *attr, void (*entry)(void *), void *arg)
{
	pthread_t *thread = NULL;
	lisa_thread_t *lisa_thread = NULL;
	pthread_attr_t thread_attr;
	int status;

	/*
	 * 先分配并初始化返回句柄，再创建 pthread。旧实现在线程启动后才
	 * 分配 lisa_thread_t；一旦句柄分配失败，调用方会误以为没有线程，
	 * 进而释放线程仍在使用的资源，形成 UAF。
	 */
	lisa_thread = (lisa_thread_t *)lisa_mem_alloc(sizeof(lisa_thread_t));
	thread = (pthread_t *)lisa_mem_alloc(sizeof(pthread_t));
	if (!lisa_thread || !thread) {
		if (thread) lisa_mem_free(thread);
		if (lisa_thread) lisa_mem_free(lisa_thread);
		LISA_LOGE(TAG, "thread handle alloc failed");
		return NULL;
	}
	lisa_thread->handle = (lisa_threadhandle_t)thread;

	status = pthread_attr_init(&thread_attr);
	if (status != 0) {
		LISA_LOGE(TAG, "pthread attr init failed: %d", status);
		lisa_mem_free(thread);
		lisa_mem_free(lisa_thread);
		return NULL;
	}
	/*
	 * Linux 的 PTHREAD_STACK_MIN 通常为 16 KiB，而播放器默认配置为 8 KiB。
	 * 先将过小配置抬到平台下限；若平台仍因对齐或上限拒绝，保留属性默认栈，
	 * 不让一次无效配置直接禁用预取线程。
	 */
	size_t stack_size = attr->stack_size;
#ifdef PTHREAD_STACK_MIN
	if (stack_size < PTHREAD_STACK_MIN)
		stack_size = PTHREAD_STACK_MIN;
#endif
	status = pthread_attr_setstacksize(&thread_attr, stack_size);
	if (status != 0) {
		LISA_LOGW(TAG, "pthread stack size invalid: %d, use default", status);
	}
	status = pthread_create(thread, &thread_attr, (void *(*)(void *))entry, arg);
	pthread_attr_destroy(&thread_attr);
	if (status != 0) {
		LISA_LOGE(TAG, "pthread create failed: %d", status);
		lisa_mem_free(thread);
		lisa_mem_free(lisa_thread);
		return NULL;
	}
	return lisa_thread;
}

/**
 * @brief 线程销毁
 * 
 * @param thread 
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_delete(lisa_thread_t *thread)
{
	lisa_err_t result = LISA_FAIL;
	if (thread != NULL) {
		if (thread->handle != NULL) {
			pthread_t *pthread = (pthread_t*)thread->handle;
			pthread_join(*pthread, NULL);
			lisa_mem_free(thread->handle);
		}
		lisa_mem_free(thread);
	}
	return result;
}
/**
 * @brief 线程休眠 单位：秒
 * 
 * @param seconds 
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_delay(uint32_t seconds)
{
	sleep(seconds);
	return 0;
}
/**
 * @brief 线程休眠 单位：毫秒
 * 
 * @param ms 
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_mdelay(uint32_t ms)
{
	usleep(ms * 1000);
	return 0;
}

lisa_err_t lisa_thread_yield(void)
{
	// 休眠1ms
	usleep(1 * 1000);
	return LISA_OK;
}
