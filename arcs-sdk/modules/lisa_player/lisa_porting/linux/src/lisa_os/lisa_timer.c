#include <time.h>
#include <string.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
// #include <types.h>>
#include <sys/queue.h>
#include "lisa_mem.h"
#include "lisa_time.h"
#include "lisa_log.h"
#include "lisa_timer.h"

#define TAG "lisa_timer"

typedef struct 
{
	timer_t *timer;
	lisa_timertype type;
	uint32_t period_ms;
	struct sigevent *evp;
} timer_param_t;


lisa_timer_t *lisa_timer_create(lisa_timertype type, lisa_timercb_t cb, void *arg, uint32_t period_ms)
{
	timer_param_t *timer_param = NULL;
	timer_t *m_timer = NULL;
	lisa_timer_t *lisa_timer = NULL;
	timer_param = (timer_param_t *)lisa_mem_calloc(1, sizeof(timer_param_t));
	if (!timer_param) goto ERR1;

	m_timer = (timer_t *)lisa_mem_calloc(1, sizeof(timer_t));
	if (!m_timer) goto ERR2;

	struct sigevent *evp = (struct  sigevent*)lisa_mem_calloc(1, sizeof(struct  sigevent));
	if (!evp) goto ERR3;
	evp->sigev_value.sival_int = lisa_rand32();
	// evp->sigev_value.sival_ptr = arg;
    evp->sigev_notify = SIGEV_THREAD;
    evp->sigev_notify_function = cb;
	
	timer_param->timer = m_timer;
	timer_param->period_ms = period_ms;
	timer_param->type = type;
	timer_param->evp = evp;
	
	int status =  timer_create(CLOCK_REALTIME, timer_param->evp, timer_param->timer);
	if (status != LISA_FAIL) {
		lisa_timer = (lisa_timer_t *)lisa_mem_calloc(1, sizeof(lisa_timer_t));
		lisa_timer->handle = (lisa_timerhandle_t)timer_param;
	} else {
		LISA_LOGE(TAG, "lisa_timer_create error!!!");
		goto ERR4;
	}
	return lisa_timer;

ERR4:
	lisa_mem_free(evp);
ERR3:
	lisa_mem_free(m_timer);
ERR2:
	lisa_mem_free(timer_param);
ERR1:
	LISA_LOGE(TAG, "lisa timer malloc failed");
	return lisa_timer;
}

lisa_err_t lisa_timer_delete(lisa_timer_t *timer)
{
	if (timer != NULL) {
		if (timer->handle != NULL) {
			timer_param_t* param = (timer_param_t*)timer->handle;
			if (param->timer != NULL) {
				timer_delete(*(param->timer));
				lisa_mem_free(param->timer);
			}

			if (param->evp != NULL) {
				lisa_mem_free(param->evp);
			}
			lisa_mem_free(timer->handle);
		}
		lisa_mem_free(timer);
	}
	return LISA_OK;
}

lisa_err_t lisa_timer_start(lisa_timer_t *timer)
{
	if (timer == NULL || timer->handle == NULL) {
		return LISA_FAIL;
	}
	timer_param_t* param = (timer_param_t*)timer->handle;
	struct itimerspec it;
	int sec = (param->period_ms - (param->period_ms % 1000)) / 1000;
	int nsec = (param->period_ms - (sec * 1000)) * 1000 * 1000;
	if (param->type == LISA_OS_TIMER_ONCE) {
    	it.it_value.tv_sec = sec;
    	it.it_value.tv_nsec = nsec;
		it.it_interval.tv_sec = 0;
		it.it_interval.tv_nsec = 0;
	} else if (param->type == LISA_OS_TIMER_PERIODIC) {
		it.it_value.tv_nsec = 0;
		it.it_value.tv_nsec = 0;
    	it.it_interval.tv_sec = sec;
		it.it_interval.tv_nsec = nsec;
	}
	int status = timer_settime(*(param->timer), 0, &it, NULL);
	if (status == -1) {
		LISA_LOGE(TAG, "lisa_timer_start failed");
		return LISA_FAIL;
	}
	return LISA_OK;
}

lisa_err_t lisa_timer_stop(lisa_timer_t *timer)
{
	if (timer == NULL || timer->handle == NULL) {
		return LISA_FAIL;
	}
	timer_param_t* param = (timer_param_t*)timer->handle;
	struct itimerspec it;  
    it.it_interval.tv_sec = 0;
    it.it_interval.tv_nsec = 0;
    it.it_value.tv_sec = 0; 
    it.it_value.tv_nsec = 0; 
	int status = timer_settime(*(param->timer), 0, &it, NULL);
	if (status == -1) {
		LISA_LOGE(TAG, "lisa_timer_stop failed");
		return LISA_FAIL;
	}
	return LISA_OK;
}

