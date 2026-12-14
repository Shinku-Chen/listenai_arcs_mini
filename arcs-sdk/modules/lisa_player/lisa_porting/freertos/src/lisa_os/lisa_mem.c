#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <lisa_mem.h>
#include <stdbool.h>
#include "heap.h"
#include "lisa_log.h"

#define TAG "lisa_mem"

/**
 * @brief 从堆上分配指定大小的内存
 * 
 * @param size 
 * @return void* 
 */
void *lisa_mem_alloc(uint32_t size)
{
	return heap_psram_malloc(size);
}

/**
 * @brief 释放指针指向的堆上已分配内存区域
 * 
 * @param ptr 
 */

void lisa_mem_free(void *ptr)
{
	if (ptr) {
		ASSERT((int)ptr >= 0x30640000 && (int)ptr <= 0x30800000, "memory %p isnt psram addr", ptr);
		return heap_psram_free(ptr);
	} else {
		// LISA_LOGW(TAG, "lisa_mem_free NULL");
	}
}

/**
 * @brief 分配堆上指定的内存，并且将分配的内存初始化为零
 * 
 * @param count 
 * @param size 
 * @return void* 
 */
void *lisa_mem_calloc(uint32_t count, uint32_t size)
{
	return heap_psram_calloc(count, size);
}

/**
 * @brief 给一个已经分配了地址的堆指针重新分配空间
 * 
 * @param ptr 
 * @param size 
 * @return void* 
 */
#define LISA_MEM_REALLOC_MAX_SIZE (20480)
void *lisa_mem_realloc(void *ptr, uint32_t size)
{
	if(size >= LISA_MEM_REALLOC_MAX_SIZE) {
		LISA_LOGD(TAG, "lisa mem realloc to %d > max %d",
										size, LISA_MEM_REALLOC_MAX_SIZE);
	}
	return heap_psram_realloc(ptr, size);
}

void *lisa_mem_sram_alloc(uint32_t size)
{
	return malloc(size);
}

void *lisa_mem_sram_calloc(uint32_t count, uint32_t size)
{
	return calloc(count, size);
}

void *lisa_mem_sram_realloc(void *ptr, uint32_t size)
{
	return realloc(ptr, size);
}

void lisa_mem_sram_free(void *ptr)
{
	if (ptr) {
		ASSERT((int)ptr > 0x00080000 && (int)ptr < 0x000CFFFF, "memory %p isnt sram addr", ptr);
		return free(ptr);
	} else {
		// LISA_LOGE(TAG, "lisa_mem_sram_free NULL");
	}
}