#ifndef UPLINK_ROUTE_TEST_CC_H
#define UPLINK_ROUTE_TEST_CC_H

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>

/* Hardware-only ARCS services used by its pbuf and logging extensions. */
typedef int rtos_semaphore;
static inline int rtos_semaphore_create(rtos_semaphore *semaphore, int maximum, int initial)
{
  (void)maximum;
  *semaphore = initial;
  return 0;
}
static inline int rtos_semaphore_signal(rtos_semaphore semaphore, int from_isr)
{
  (void)semaphore;
  (void)from_isr;
  return 0;
}
static inline int rtos_semaphore_wait(rtos_semaphore semaphore, unsigned int timeout)
{
  (void)semaphore;
  (void)timeout;
  return 1;
}
static inline void uplink_test_log(const char *format, ...)
{
  (void)format;
}
#define CLOG uplink_test_log
#define CLOGD uplink_test_log
#define lwip_printf uplink_test_log

#define LWIP_PLATFORM_DIAG(message) do { printf message; } while (0)
#define LWIP_PLATFORM_ASSERT(message) do { \
  fprintf(stderr, "lwIP assertion: %s\n", message); abort(); \
} while (0)
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define LWIP_RAND() ((unsigned int)rand())

#endif
