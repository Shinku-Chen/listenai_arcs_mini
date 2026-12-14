#include <lisa_mutex.h>
#include <lisa_mem.h>
#include <lisa_log.h>
#include <pthread.h>
#include <lisa_typedef.h>

#define TAG "lisa_mutex"

/**
 * @brief 创建互斥锁
 * 
 * @return lisa_mutex_t* 
 */
lisa_mutex_t *lisa_mutex_create(void)
{
	pthread_mutex_t *mutex = NULL;
	lisa_mutex_t *lisa_mutex = NULL;
	mutex = (pthread_mutex_t *)lisa_mem_calloc(1, sizeof(pthread_mutex_t));
	int status = pthread_mutex_init(mutex, NULL);
	if (status != LISA_FAIL) {
		lisa_mutex = (lisa_mutex_t *)lisa_mem_alloc(sizeof(lisa_mutex_t));
		lisa_mutex->handle = (lisa_mutexhandle_t)mutex;
	} else {
		LISA_LOGE(TAG, "lisa_mutex_create error %d !!!\n", status);
	}
	return lisa_mutex;
}

/**
 * @brief 互斥锁加锁
 * 
 * @param mutex 
 * @param block_time 
 * @return lisa_err_t 
 */
lisa_err_t lisa_mutex_lock(lisa_mutex_t *mutex, int32_t block_time)
{
	if (mutex == NULL || mutex->handle == NULL) {
		LISA_LOGE(TAG, "lisa_mutex_lock error!!!\n");
		return LISA_FAIL;
	}

	int status;
	if (block_time == LISA_OS_WAIT_FOREVER) {
		status = pthread_mutex_lock((pthread_mutex_t *)mutex->handle);
	} else {
		struct timespec lock_time;
		clock_gettime(CLOCK_REALTIME, &lock_time);
		int sec = (block_time - (block_time % 1000)) / 1000;
		long int n_sec = (block_time - (sec * 1000)) * 1000000;
		lock_time.tv_sec += sec;
		lock_time.tv_nsec += n_sec;
		
		lock_time.tv_sec += lock_time.tv_nsec / 1000000000;
    	lock_time.tv_nsec = lock_time.tv_nsec % 1000000000;
		status = pthread_mutex_timedlock((pthread_mutex_t *)mutex->handle, &lock_time);
	}
	if (status == LISA_OK) {
		return LISA_OK;
	}
	LISA_LOGE(TAG, "lisa_mutex_lock error!!!\n");
	return LISA_FAIL;
}

/**
 * @brief 互斥锁解锁
 * 
 * @param mutex 
 * @return lisa_err_t 
 */
lisa_err_t lisa_mutex_unlock(lisa_mutex_t *mutex)
{
	if (mutex == NULL || mutex->handle == NULL) {
		LISA_LOGE(TAG, "lisa_mutex_unlock error!!!\n");
		return LISA_FAIL;
	}
	int status = pthread_mutex_unlock((pthread_mutex_t *)mutex->handle);
	if (status == 0) {
		return LISA_OK;
	}
	LISA_LOGE(TAG, "lisa_mutex_unlock error!!!\n");
	return LISA_FAIL;
}

/**
 * @brief 销毁互斥锁
 * 
 * @param mutex 
 * @return lisa_err_t 
 */
lisa_err_t lisa_mutex_delete(lisa_mutex_t *mutex)
{
	if (mutex != NULL) {
		if (mutex->handle != NULL) {
			pthread_mutex_destroy((pthread_mutex_t *)mutex->handle);
			lisa_mem_free(mutex->handle);
		}
		lisa_mem_free(mutex);
	}
	return LISA_OK;
}
