#ifndef HAL_TEST_MOCK_TIMERS_H
#define HAL_TEST_MOCK_TIMERS_H

#include <stdint.h>

typedef void *TimerHandle_t;
typedef uint32_t TickType_t;
typedef int BaseType_t;

#define pdPASS ((BaseType_t)1)
/* Host timer mocks use a one-millisecond tick. */
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))

BaseType_t xTimerChangePeriod(TimerHandle_t timer, TickType_t period,
                            TickType_t wait);
BaseType_t xTimerStop(TimerHandle_t timer, TickType_t wait);

#endif
