#include <lisa_semaphore.h>
#include <lisa_mem.h>
#include <lisa_log.h>
#include <semaphore.h>
#include <lisa_typedef.h>
#include <time.h>

#define TAG "lisa_semaphore"
/**
 * @brief 信号量创建
 * 
 * @param count 
 * @return lisa_semaphore_t* 
 */
lisa_semaphore_t *lisa_semaphore_create(uint32_t count)
{
	sem_t *sem = NULL;
	lisa_semaphore_t *lisa_sem = NULL;
	sem = (sem_t *)lisa_mem_alloc(sizeof(sem_t));
	int status = sem_init(sem, 0, 0);
	if (status == 0) {
		lisa_sem = (lisa_semaphore_t *)lisa_mem_alloc(sizeof(lisa_semaphore_t));
		lisa_sem->handle = (lisa_semaphorehandle_t)sem;
	} else {
		LISA_LOGE(TAG, "lisa_semaphore_create error!!!");
	}
	return lisa_sem;
}

/**
 * @brief 信号量获取
 * 
 * @param sem 
 * @param block_time 
 * @return lisa_err_t 
 */
lisa_err_t lisa_semaphore_take(lisa_semaphore_t *sem, int32_t block_time)
{
	if (sem == NULL || sem->handle == NULL) {
		LISA_LOGE(TAG, "lisa_semaphore_take err");
		return LISA_FAIL;
	}
	int status;
	if (block_time == LISA_OS_WAIT_FOREVER) {
		status = sem_wait((sem_t *)sem->handle);
	} else {
		struct timespec lock_time;
		clock_gettime(CLOCK_REALTIME, &lock_time);
		int sec = (block_time - (block_time % 1000)) / 1000;
		long int n_sec = (block_time - (sec * 1000)) * 1000000;
		lock_time.tv_sec += sec;
		lock_time.tv_nsec += n_sec;
		
		lock_time.tv_sec += lock_time.tv_nsec / 1000000000;
    	lock_time.tv_nsec = lock_time.tv_nsec % 1000000000;
		sem_timedwait((sem_t *)sem->handle, &lock_time);
		status = 0;
	}
	if (status == LISA_OK) {
		return LISA_OK;
	}
	LISA_LOGE(TAG, "lisa_semaphore_take error!!!\n");
	return LISA_OK;
}

/**
 * @brief 信号量释放
 * 
 * @param sem 
 * @return lisa_err_t 
 */
lisa_err_t lisa_semaphore_give(lisa_semaphore_t *sem)
{
	if (sem == NULL || sem->handle == NULL) {
		LISA_LOGE(TAG, "lisa_semaphore_give err");
		return LISA_FAIL;
	}
	int status = sem_post((sem_t *)sem->handle);
	if (status == LISA_OK) {
		return LISA_OK;
	}
	LISA_LOGE(TAG, "lisa_semaphore_give error!!!\n");
	return LISA_OK;
}

/**
 * @brief 信号量销毁
 * 
 * @param sem 
 * @return lisa_err_t 
 */
lisa_err_t lisa_semaphore_delete(lisa_semaphore_t *sem)
{
	if (sem != NULL) {
		if (sem->handle != NULL) {
			sem_destroy((sem_t *)sem->handle);
			lisa_mem_free(sem->handle);
		}
		lisa_mem_free(sem);
	}
	return LISA_OK;
}
