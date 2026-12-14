#ifndef __LISA_OS_TIMER__
#define __LISA_OS_TIMER__

#include "lisa_err.h"

typedef void *lisa_timerhandle_t;

typedef enum {
	LISA_OS_TIMER_ONCE = 0,
	LISA_OS_TIMER_PERIODIC = 1,
} lisa_timertype;

/**
 * @brief callback
 */
typedef void (*lisa_timercb_t)(void *arg);

typedef struct {
	lisa_timerhandle_t handle;
} lisa_timer_t;

/**
 * @brief create
 * @param  type             
 * @param  cb               
 * @param  arg              
 * @param  period_ms        
 * @return lisa_timer_t* 
 */
lisa_timer_t *lisa_timer_create(lisa_timertype type, lisa_timercb_t cb, void *arg, uint32_t period_ms);

/**
 * @brief delete
 * @param  timer            
 * @return lisa_err_t 
 */
lisa_err_t lisa_timer_delete(lisa_timer_t *timer);

/**
 * @brief start
 * @param  timer            
 * @return lisa_err_t 
 */
lisa_err_t lisa_timer_start(lisa_timer_t *timer);

/**
 * @brief stop
 * @param  timer            
 * @return lisa_err_t 
 */
lisa_err_t lisa_timer_stop(lisa_timer_t *timer);

#endif  //__LISA_OS_TIMER__
