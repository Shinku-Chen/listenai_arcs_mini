#include <stdio.h>
#include <string.h>
#include <player_log.h>
#include <lisa_mem.h>
#include <lisa_typedef.h>
#include "queue_buffer.h"
#include "ring_buffer.h"

#define TAG "que-buf"

#ifdef LISA_PLAYER_PCM_GAP_DIAG
#include <lisa_time.h>
/* 取空等待超过该时长才告警，过滤掉正常的线程交接抖动。 */
#define QUEUE_BUF_EMPTY_WAIT_WARN_MS (20U)
#endif

// 单个Queue item对应的最小估算字节数，用于根据总buffer估算最大item数量。
#ifndef QUEUE_ITEM_SIZE
#define QUEUE_ITEM_SIZE (1 << 6)
#endif

// Queue Buffer容量步增大小
#define QUEUE_BUF_CAPACITY_UP_STEP (5)

static uint32_t queue_buf_calc_item_size(uint32_t buf_size)
{
	(void)buf_size;
	return QUEUE_ITEM_SIZE;
}

uint32_t queue_buf_calc_capacity(uint32_t buf_size)
{
	uint32_t item_size = queue_buf_calc_item_size(buf_size);
	if (item_size == 0) {
		return 0;
	}
	return buf_size / item_size;
}

queue_buffer_t *queue_buf_create(
		char *name, uint8_t *buf_addr, uint32_t buf_size, uint32_t base_capacity, que_buf_func func)
{
	LISA_PLY_LOGD(TAG, "create queue buffer, addr %p, buf size %u, base count %u", buf_addr, buf_size,
			base_capacity);
	queue_buffer_t *handle;
	char que_name[32] = {0};

	if (!buf_addr) return NULL;

	uint32_t item_size = queue_buf_calc_item_size(buf_size);

	// 校验大小
	if (buf_size % item_size != 0) {
		LISA_PLY_LOGE(TAG, "buf_addr size must be %d multiples.", item_size);
		return NULL;
	}
	if (!ring_is_power_of_2(buf_size)) {
		LISA_PLY_LOGE(TAG, "buffer size must be power of 2.");
		return NULL;
	}

	// 创建Handle
	handle = (queue_buffer_t *)lisa_mem_calloc(1, sizeof(queue_buffer_t));
	if (!handle) {
		LISA_PLY_LOGE(TAG, "malloc que buf fail");
		return NULL;
	}
	LISA_PLY_LOGD(TAG, "handle %p", handle);

	const int name_len = strlen(name);
	handle->name = (char *)lisa_mem_alloc(sizeof(char) * (name_len + 1));
	if (!(handle->name)) {
		LISA_PLY_LOGE(TAG, "malloc name fail");
		goto QUE_CREATE_ERR_NAME;
	}
	memcpy(handle->name, name, name_len);
	handle->name[name_len] = '\0';

	handle->m_mem_func = func;

	// 创建数据Buffer
	handle->m_buf = ring_buffer_init(buf_addr, buf_size);
	if (!(handle->m_buf)) {
		LISA_PLY_LOGE(TAG, "init ring buf fail");
		goto QUE_CREATE_ERR_RING_BUF;
	}

	handle->m_buf_size = buf_size;
	handle->m_max_capacity = queue_buf_calc_capacity(buf_size);

	handle->m_capacity = base_capacity;
	if (handle->m_capacity > handle->m_max_capacity) {
		LISA_PLY_LOGW(TAG, "max capacity %d < usr define capacity %d", handle->m_max_capacity,
				handle->m_capacity);
		handle->m_capacity = handle->m_max_capacity;
	}

	// 构建初始数据数组
	sprintf(que_name, "%s_que_buf", name);
	handle->m_len_que = lisa_queue_create(handle->m_capacity, (uint8_t *)que_name, sizeof(int16_t));
	if (!(handle->m_len_que)) {
		LISA_PLY_LOGE(TAG, "create len queue fail");
		goto QUE_CREATE_ERR_QUE;
	}

	// 创建锁
	handle->m_lock = lisa_mutex_create();
	if (!(handle->m_lock)) {
		LISA_PLY_LOGE(TAG, "create mutex fail");
		goto QUE_CREATE_ERR_LOCK;
	}

	handle->m_put_lock = lisa_mutex_create();
	if (!(handle->m_put_lock)) {
		LISA_PLY_LOGE(TAG, "create put mutex fail");
		goto QUE_CREATE_ERR_PUT_LOCK;
	}

	handle->m_put_sem = lisa_semaphore_create(1);
	if (!(handle->m_put_sem)) {
		LISA_PLY_LOGE(TAG, "create put semaphore fail");
		goto QUE_CREATE_ERR_PUT_SEM;
	}

	handle->m_put_buf_sem = lisa_semaphore_create(1);
	if (!(handle->m_put_buf_sem)) {
		LISA_PLY_LOGE(TAG, "create put buf semaphore fail");
		goto QUE_CREATE_ERR_PUT_BUF_SEM;
	}

	handle->m_get_sem = lisa_semaphore_create(1);
	if (!(handle->m_get_sem)) {
		LISA_PLY_LOGE(TAG, "create get semaphore fail");
		goto QUE_CREATE_ERR_GET_SEM;
	}
	handle->m_put_sem_wait = 0;
	handle->m_put_buf_sem_wait = 0;
	handle->m_get_sem_wait = false;

	LISA_PLY_LOGI(TAG, "%s create queue buffer, buf size %u, queue count %u/%u, item size %u",
			name, (unsigned int)buf_size, (unsigned int)handle->m_capacity,
			(unsigned int)handle->m_max_capacity, (unsigned int)item_size);
	return handle;
QUE_CREATE_ERR_GET_SEM:
	lisa_semaphore_delete(handle->m_put_buf_sem);
QUE_CREATE_ERR_PUT_BUF_SEM:
	lisa_semaphore_delete(handle->m_put_sem);
QUE_CREATE_ERR_PUT_SEM:
	lisa_mutex_delete(handle->m_put_lock);
QUE_CREATE_ERR_PUT_LOCK:
	lisa_mutex_delete(handle->m_lock);
QUE_CREATE_ERR_LOCK:
	lisa_queue_delete(handle->m_len_que);
QUE_CREATE_ERR_QUE:
	ring_buffer_free(handle->m_buf);
QUE_CREATE_ERR_RING_BUF:
	lisa_mem_free(handle->name);
QUE_CREATE_ERR_NAME:
	lisa_mem_free(handle);
	LISA_PLY_LOGE(TAG, "create queue buffer fail");
	return NULL;
}

void queue_buf_destory(queue_buffer_t *handle)
{
	if (handle) {
		if (handle->m_put_sem) {
			while(handle->m_put_sem_wait) {
				handle->m_put_sem_wait--;
				lisa_semaphore_give(handle->m_put_sem);
			}
			lisa_semaphore_delete(handle->m_put_sem);
		}
		if (handle->m_put_buf_sem) {
			while(handle->m_put_buf_sem_wait) {
				handle->m_put_buf_sem_wait--;
				lisa_semaphore_give(handle->m_put_buf_sem);
			}
			lisa_semaphore_delete(handle->m_put_buf_sem);
		}
		if (handle->m_get_sem) {
			if(handle->m_get_sem_wait) lisa_semaphore_give(handle->m_get_sem);
			lisa_semaphore_delete(handle->m_get_sem);
		}
		
		if (handle->m_lock) lisa_mutex_delete(handle->m_lock);
		if (handle->m_put_lock) lisa_mutex_delete(handle->m_put_lock);
		if (handle->m_len_que) {
			lisa_queue_clear(handle->m_len_que);
			lisa_queue_delete(handle->m_len_que);
		}
		if (handle->m_buf) ring_buffer_free(handle->m_buf);
		if (handle->name) lisa_mem_free(handle->name);

		lisa_mem_free(handle);
	}
}

int queue_buf_put(queue_buffer_t *handle, uint8_t *data, int16_t len)
{
	if (!handle) return -1;

	// 获取Put操作锁, 防止Put操作多线程调用
	lisa_mutex_lock(handle->m_put_lock, LISA_OS_WAIT_FOREVER);

	lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
	bool is_full = (handle->m_count == handle->m_capacity);
	// 长度数组满了
	if (is_full) {
		uint32_t diff = handle->m_max_capacity - handle->m_capacity;
		bool need_wait = false;
		if (diff == 0) {
			// 队列满了, 无法扩展
			need_wait = true;
		} else if (diff < QUEUE_BUF_CAPACITY_UP_STEP) {
			LISA_PLY_LOGD(TAG, "%s que buf: try up queue count %d -> %d", handle->name,
					handle->m_capacity, handle->m_max_capacity);
			if (lisa_queue_expand(handle->m_len_que, diff, sizeof(int16_t)) == LISA_OK) {
				handle->m_capacity = handle->m_max_capacity;
			} else {
				LISA_PLY_LOGW(TAG, "%s que buf: expand queue count fail", handle->name);
				need_wait = true;
			}
		} else {
			LISA_PLY_LOGD(TAG, "%s que buf: try up queue count %d -> %d", handle->name,
					handle->m_capacity, handle->m_capacity + QUEUE_BUF_CAPACITY_UP_STEP);
			if (lisa_queue_expand(handle->m_len_que, QUEUE_BUF_CAPACITY_UP_STEP, sizeof(int16_t)) == LISA_OK) {
				handle->m_capacity += QUEUE_BUF_CAPACITY_UP_STEP;
			} else {
				LISA_PLY_LOGW(TAG, "%s que buf: expand queue count fail", handle->name);
				need_wait = true;
			}
		}
		if (need_wait) {
			handle->m_put_sem_wait++; // 等待
			lisa_mutex_unlock(handle->m_lock);

			LISA_PLY_LOGV(TAG, "%s:%p:%d wait que sem s", handle->name, handle, handle->m_put_sem_wait);
			lisa_semaphore_take(handle->m_put_sem, LISA_OS_WAIT_FOREVER);
			LISA_PLY_LOGV(TAG, "%s:%p:%d wait que sem e", handle->name, handle, handle->m_put_sem_wait);

			// 重新获取锁
			lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
			// handle->m_put_sem_wait--;
		}
	}

	if (len > 0) {
		// 检查Buffer是否满了
		unsigned int cur_buf_len = ring_buffer_len(handle->m_buf);
		uint32_t nex_size = cur_buf_len + len;
		while (nex_size > handle->m_buf_size) {
			handle->m_put_buf_sem_wait++; // 等待
			// Buffer满了, 无法扩展
			lisa_mutex_unlock(handle->m_lock);
			// 等待
			LISA_PLY_LOGV(TAG, "%s:%p wait buf sem s", handle->name, handle);
			lisa_semaphore_take(handle->m_put_buf_sem, LISA_OS_WAIT_FOREVER);
			LISA_PLY_LOGV(TAG, "%s:%p wait buf sem e", handle->name, handle);

			// 重新获取锁
			lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);

			cur_buf_len = ring_buffer_len(handle->m_buf);
			nex_size = cur_buf_len + len;
		}
	}

	int16_t put_len = len;
	if (len > 0) {
		put_len = ring_buffer_put(handle->m_buf, data, len);
		if (put_len != len) {
			LISA_PLY_LOGE(TAG, "%s que buf: put buffer fail, put: %d, need: %d", handle->name, put_len,
					len);
		}
	}

	int ret = lisa_queue_push(handle->m_len_que, &put_len, sizeof(int16_t), 0);
	if (ret == LISA_OK) {
		handle->m_count++;

		// 如果之前是空的, 现在可以通知Get方法继续获取数据了
		if (handle->m_get_sem_wait) {
			handle->m_get_sem_wait = false;
			lisa_semaphore_give(handle->m_get_sem);
		}
	} else {
		LISA_PLY_LOGE(TAG, "%s que buf: put len %d fail", handle->name, put_len);
	}
	lisa_mutex_unlock(handle->m_lock);

	// 释放Put操作锁
	lisa_mutex_unlock(handle->m_put_lock);
	return 0;
}

int queue_buf_get(queue_buffer_t *handle, int16_t *len, que_buf_get_param_t *param)
{
	if (!handle) return -1;
	lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
	bool is_empty = (handle->m_count == 0);
	// 现在数据队列是空的
	if (is_empty) {
		lisa_mutex_unlock(handle->m_lock);
#ifdef LISA_PLAYER_PCM_GAP_DIAG
		uint64_t empty_start_ms = lisa_os_get_tick_ms();
#endif
		// 一直等待, 直到队列不为空
		handle->m_get_sem_wait = true;
		lisa_semaphore_take(handle->m_get_sem, LISA_OS_WAIT_FOREVER);
		handle->m_get_sem_wait = false;
#ifdef LISA_PLAYER_PCM_GAP_DIAG
		/*
		 * 消费者把队列取空后阻塞等待生产者：demux 队列空说明网络/读文件
		 * 跟不上，decode 队列空说明解码跟不上。起播、暂停、曲末的等待
		 * 也会出现在这里，按 wait 时长和前后日志区分。
		 */
		{
			uint32_t waited_ms = (uint32_t)(lisa_os_get_tick_ms() - empty_start_ms);
			if (waited_ms >= QUEUE_BUF_EMPTY_WAIT_WARN_MS) {
				LISA_PLY_LOGW(TAG, "%s fifo empty, consumer waited %ums (cap=%u)",
						handle->name ? handle->name : "?",
						(unsigned int)waited_ms, (unsigned int)handle->m_buf_size);
			}
		}
#endif
		// 重新获取锁
		lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
	}

	// 当重新拿到锁后可能队列再次为空
	is_empty = (handle->m_count == 0);
	if (is_empty) {
		lisa_mutex_unlock(handle->m_lock);
		return -2;
	}

	int ret = 0;
	lisa_err_t pop_ret = lisa_queue_pop(handle->m_len_que, len, sizeof(int16_t), 0);
	if (pop_ret == LISA_FAIL) {
		LISA_PLY_LOGE(TAG, "%s que buf: pop len fail", handle->name);
		ret = -1;
	} else {
		handle->m_count--;
		int16_t get_len = *len;
		if (get_len > 0) {
			if (param && param->user_buf_size < get_len)
			{
				param->user_buf = param->user_realloc(param->user_buf, get_len);
				param->user_buf_size = get_len;
			}
			get_len = ring_buffer_get(handle->m_buf, param->user_buf, get_len);
		}
		if (get_len != (*len)) {
			LISA_PLY_LOGW(TAG, "%s que buf: get buffer fail, read: %d, need: %d", handle->name, get_len,
					(*len));
		}
		if (handle->m_put_sem_wait) {
			LISA_PLY_LOGV(TAG, "%s:%p:%d get op, give put sem", handle->name, handle, handle->m_put_sem_wait);
			handle->m_put_sem_wait--;
			lisa_semaphore_give(handle->m_put_sem);
		}
		// 实际取出了数据
		if (get_len > 0) {
			if (handle->m_put_buf_sem_wait) {
				LISA_PLY_LOGV(TAG, "%s:%p:%d get op, give put buf sem", handle->name, handle, handle->m_put_buf_sem_wait);
				handle->m_put_buf_sem_wait--;
				lisa_semaphore_give(handle->m_put_buf_sem);
			}
		}
	}
	lisa_mutex_unlock(handle->m_lock);
	return ret;
}

int queue_buf_size(queue_buffer_t *handle)
{
	if (!handle) return 0;
	if (!handle->m_len_que) return 0;
	return handle->m_count;
}

int queue_buf_data_size(queue_buffer_t *handle)
{
	int len = 0;

	if (!handle) return 0;
	if (!handle->m_buf) return 0;
	if (!handle->m_lock) return 0;

	lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
	len = ring_buffer_len(handle->m_buf);
	lisa_mutex_unlock(handle->m_lock);

	return len;
}

int queue_buf_clear(queue_buffer_t *handle)
{
	if (!handle) return -1;
	if (!handle->m_len_que) return -1;

	lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);

	handle->m_count = 0;
	ring_buffer_clear(handle->m_buf);
	lisa_queue_clear(handle->m_len_que);
	while (handle->m_put_sem_wait) {
		handle->m_put_sem_wait--;
		LISA_PLY_LOGV(TAG, "%s:%p:%d give que sem", handle->name, handle, handle->m_put_sem_wait);
		lisa_semaphore_give(handle->m_put_sem);
	}
	while (handle->m_put_buf_sem_wait) {
		handle->m_put_buf_sem_wait--;
		LISA_PLY_LOGV(TAG, "%s:%p:%d give buf sem", handle->name, handle, handle->m_put_buf_sem_wait);
		lisa_semaphore_give(handle->m_put_buf_sem);
	}
	if (handle->m_get_sem_wait) {
		handle->m_get_sem_wait = false;
		lisa_semaphore_give(handle->m_get_sem);
	}

	lisa_mutex_unlock(handle->m_lock);
	return 0;
}

int queue_buf_is_full(queue_buffer_t *handle)
{
	bool is_que_full = (handle->m_count == handle->m_capacity);
	unsigned int cur_buf_len = ring_buffer_len(handle->m_buf);

	if (is_que_full || cur_buf_len == handle->m_buf_size) {
		return 1;
	}

	return 0;
}
