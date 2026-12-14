#ifndef __LISA_OS_THREAD__
#define __LISA_OS_THREAD__

#include <zephyr.h>
#include <lisa_log.h>
#include <lisa_mem.h>
#include <lisa_time.h>

typedef struct k_thread lisa_threadhandle_t;
typedef k_tid_t lisa_threadid_t;

typedef struct {
	lisa_threadhandle_t handle;
	lisa_threadid_t thread_id;
	void *m_stack;
} lisa_thread_t;

typedef struct {
	char *name;
	uint32_t stack_size;
	uint32_t priority;
} lisa_thread_attr_t;

/**
 * @brief create
 * @param  attr             
 * @param  entry            
 * @param  arg              
 * @return lisa_thread_t* 
 */
lisa_thread_t *lisa_thread_create(const lisa_thread_attr_t *attr, void (*entry)(void *), void *arg);

/**
 * @brief set priority
 * @param thread 
 * @param priority 
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_set_priority(lisa_thread_t *thread, uint8_t priority);

/**
 * @brief delete
 * @param  thread           
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_delete(lisa_thread_t *thread);

/**
 * @brief delay
 * @param  ticks            秒
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_delay(uint32_t ticks);

/**
 * @brief mdelay
 * @param  ms               毫秒
 * @return lisa_err_t 
 */
lisa_err_t lisa_thread_mdelay(uint32_t ms);

/**
 * @brief Release time slice
 * @return lisa_err_t
 */
lisa_err_t lisa_thread_yield(void);

#endif  //__LISA_OS_THREAD__