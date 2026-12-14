/**
 * @file queue_buffer.h
 * @brief
 * @version 0.1
 * @date 2022-06-07
 *
 * Copyright (C) 2022 ANHUI LISTENAI Co., LTD All Rights Reserved
 */

#ifndef __LISTENAI_QUEUE_BUFFER_H__
#define __LISTENAI_QUEUE_BUFFER_H__

#include <stdint.h>
#include <stdbool.h>
#include <lisa_mutex.h>
#include <lisa_queue.h>
#include <lisa_semaphore.h>

typedef void* (*que_buf_malloc)(uint32_t size);
typedef void (*que_buf_free)(void *addr);
typedef void* (*que_user_realloc)(void *ptr, uint32_t new_size);

typedef struct quebuf_get_param {
	uint32_t user_buf_size;
	void *user_buf;
	que_user_realloc user_realloc;
} que_buf_get_param_t;

typedef struct que_buf_func {
	que_buf_malloc m_malloc;
	que_buf_free m_free;
} que_buf_func;

typedef struct queue_buffer_s {
	// Buffer Name
	char *name;
	// 内存操作函数
	que_buf_func m_mem_func;
	// 操作锁
	lisa_mutex_t *m_lock;
	// Put操作锁, 防止多线程Put
	lisa_mutex_t *m_put_lock;
	// 信号量
	lisa_semaphore_t *m_put_sem;
	// Buffer信号量
	lisa_semaphore_t *m_put_buf_sem;
	// 信号量
	lisa_semaphore_t *m_get_sem;
	// 信号量等待标记
	uint8_t m_put_sem_wait;
	// 信号量等待标记
	bool m_get_sem_wait;
	// Buffer等待标记
	uint8_t m_put_buf_sem_wait;
	// 存放Queue数据Buffer
	struct ring_buffer *m_buf;
	// Buffer大小
	uint32_t m_buf_size;
	// 记录Queue中每个数据大小
	lisa_queue_t *m_len_que;
	// Queue个数
	uint32_t m_count;
	// Queue容量
	uint32_t m_capacity;
	// Queue最大容量
	uint32_t m_max_capacity;
} queue_buffer_t;

/**
 * @brief   创建Queue Buffer
 * @param   buf_addr 真正存储数据地址, 外部根据buf_size创建
 * @param   buf_size 能存储的数据大小
 * @param   base_count Queue数量基数
 * @return  句柄
 */
queue_buffer_t *queue_buf_create(
		char *name, uint8_t *buf_addr, uint32_t buf_size, uint32_t base_count, que_buf_func func);

/**
 * @brief 根据Buffer大小计算Queue容量
 * @param buf_size Queue Buffer大小
 * @return uint32_t Queue容量
 */
uint32_t queue_buf_calc_capacity(uint32_t buf_size);

/**
 * @brief   销毁Queue Buffer
 * @param   que_buf 句柄
 */
void queue_buf_destory(queue_buffer_t *que_buf);

/**
 * @brief   向Queue Buffer中存储数据
 * @param   handle Queue Buffer句柄
 * @param   data 存储数据
 * @param   len 数据长度
 * @return  0 存入成功
 */
int queue_buf_put(queue_buffer_t *handle, uint8_t *data, int16_t len);

/**
 * @brief   从Queue Buffer中获取数据
 * @param   handle  Queue Buffer句柄
 * @param   len 获取到的数据长度
 * @param	param 获取数据参数, 包括存储数据的Buffer, Buffer大小, 以及Buffer不够时扩展的函数
 * @return  0 获取成功
 */
int queue_buf_get(queue_buffer_t *handle, int16_t *len, que_buf_get_param_t *param);

/**
 * @brief 获取Queue大小
 * @param handle Queue Buffer句柄
 * @return int Queue大小
 */
int queue_buf_size(queue_buffer_t *handle); 

/**
 * @brief 获取Queue Buffer中剩余数据字节数
 * @param handle Queue Buffer句柄
 * @return int 剩余数据字节数
 */
int queue_buf_data_size(queue_buffer_t *handle);

/**
 * @brief 	清空队列
 * @param  	handle	Queue Buffer句柄
 * @return 	0 清空成功
 */
int queue_buf_clear(queue_buffer_t *handle);

/**
 * @brief 	判断 Buffer 是否满了
 * @param  	handle	Queue Buffer句柄
 * @return 	0	未满
 * @return 	1	Queue Buffer 满了
 */
int queue_buf_is_full(queue_buffer_t *handle);

#endif
