#include <string.h>
#include <lisa_mem.h>
#include <lisa_log.h>
#include <lisa_queue.h>
#include <Queue.h>
#include <lisa_typedef.h>

#define TAG "lisa_queue"

/**
 * @brief 队列创建
 * 
 * @param count 
 * @param queue_name 
 * @param item_size 
 * @return lisa_queue_t* 
 */
lisa_queue_t *lisa_queue_create(uint32_t count, uint8_t *queue_name, uint32_t item_size)
{
	lisa_queue_t *lisa_queue = NULL;
	queue_t *queue = lisa_mem_alloc(sizeof(queue_t));
	int ret = queue_init(queue, count, item_size);
	if (ret != 0) {
		lisa_mutex_t* mutex = lisa_mutex_create();
		lisa_semaphore_t* sema = lisa_semaphore_create(2);
		lisa_queue = (lisa_queue_t *)lisa_mem_alloc(sizeof(lisa_queue_t));
		lisa_queue->handle = (lisa_queuehandle_t)queue;
		lisa_queue->queue_sema = sema;
		lisa_queue->queue_mutex = mutex;
	} else {
		LISA_LOGE(TAG, "lisa_queue_create error!!!");
	}
	return lisa_queue;
}

/**
 * @brief 队列入队
 * 
 * @param queue 
 * @param item 
 * @param item_size 
 * @param wait 
 * @return lisa_err_t 
 */
lisa_err_t lisa_queue_push(lisa_queue_t *queue, void *item, uint32_t item_size, int32_t wait)
{
	if (queue == NULL || queue->handle == NULL) {
		return LISA_FAIL;
	}
	lisa_mutex_lock(queue->queue_mutex, LISA_OS_WAIT_FOREVER);
	bool is_empty = queue_empty(queue->handle);
	int ret = queue_enqueue(queue->handle, item, item_size);
	if (is_empty && ret) {
		lisa_semaphore_give(queue->queue_sema);
	}
	lisa_mutex_unlock(queue->queue_mutex);
	if (ret == 0) {
		return LISA_FAIL;
	}
	return LISA_OK;
}

/**
 * @brief 队列出队
 * 
 * @param queue 
 * @param item 
 * @param item_size 
 * @param wait 
 * @return lisa_err_t 
 */
lisa_err_t lisa_queue_pop(lisa_queue_t *queue, void *item, uint32_t item_size, int32_t wait)
{
	if (queue == NULL || queue->handle == NULL || !queue->queue_mutex) {
		return LISA_FAIL;
	}
	lisa_mutex_lock(queue->queue_mutex, LISA_OS_WAIT_FOREVER);
	bool is_empty = queue_empty(queue->handle);
	lisa_mutex_unlock(queue->queue_mutex);
	if (is_empty) lisa_semaphore_take(queue->queue_sema, wait);
	
	lisa_mutex_lock(queue->queue_mutex, LISA_OS_WAIT_FOREVER);
	int ret = queue_dequeue(queue->handle, item, item_size);
	lisa_mutex_unlock(queue->queue_mutex);

	if (ret == 0) {
		return LISA_FAIL;
	}
	return LISA_OK;
}

lisa_err_t lisa_queue_expand(lisa_queue_t *queue, uint32_t expand_count, uint32_t item_size)
{
	if (queue == NULL || queue->handle == NULL) {
		return LISA_FAIL;
	}
	lisa_mutex_lock(queue->queue_mutex, LISA_OS_WAIT_FOREVER);
	int ret = queue_expend(queue->handle, expand_count, item_size);
	lisa_mutex_unlock(queue->queue_mutex);
	if (ret == 0) {
		return LISA_FAIL;
	}
	return LISA_OK;
}

bool lisa_queue_full(lisa_queue_t *queue)
{
	if (queue == NULL || queue->handle == NULL) {
		return true;
	}
	lisa_mutex_lock(queue->queue_mutex, LISA_OS_WAIT_FOREVER);
	int is_full = queue_full(queue->handle);
	lisa_mutex_unlock(queue->queue_mutex);

	return is_full;
}

/**
 * @brief 队列销毁
 * 
 * @param queue 
 * @return lisa_err_t 
 */
lisa_err_t lisa_queue_delete(lisa_queue_t *queue)
{
	lisa_err_t result = LISA_FAIL;
	if (queue != NULL) {
		if (queue->handle != NULL) {
			lisa_mutex_unlock(queue->queue_mutex);
			lisa_mutex_delete(queue->queue_mutex);
			lisa_semaphore_give(queue->queue_sema);
			lisa_semaphore_delete(queue->queue_sema);
			queue_free((queue_t*)queue->handle);
			lisa_mem_free(queue->handle);
		}
		lisa_mem_free(queue);
	}
	return result;
}

/**
 * @brief 队列等待
 * 
 * @param queue 
 * @return uint32_t 
 */
uint32_t lisa_queue_waiting(lisa_queue_t *queue)
{
	if (queue == NULL || queue->handle == NULL) {
		return LISA_FAIL;
	}
	
	return queue_wait(queue->handle);
}

/**
 * @brief 队列清空
 * 
 * @param queue 
 * @return lisa_err_t 
 */
lisa_err_t lisa_queue_clear(lisa_queue_t *queue)
{
	if (queue == NULL || queue->handle == NULL) {
		return LISA_FAIL;
	}
	lisa_mutex_lock(queue->queue_mutex, LISA_OS_WAIT_FOREVER);
	queue_clear(queue->handle);
	lisa_mutex_unlock(queue->queue_mutex);
	return LISA_OK;
}

uint32_t lisa_queue_size(lisa_queue_t *queue)
{
	if (queue == NULL || queue->handle == NULL) {
		return 0;
	}
	return queue_size(queue->handle);
}