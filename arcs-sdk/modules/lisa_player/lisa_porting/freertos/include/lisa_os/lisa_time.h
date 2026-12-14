#ifndef __LISA_OS_TIME__
#define __LISA_OS_TIME__

#include <stddef.h>
#include <stdint.h>

#define LISA_WAIT_FOREVER (0xffffffffU) /* Wait forever timeout value */
#define LISA_WAITING_FOREVER (-1) /* Wait forever timeout value */

/**
 * @brief get ticks
 * @return uint32_t 秒
 */
uint64_t lisa_os_get_ticks(void);

/**
 * @brief Get monotonic uptime in milliseconds.
 *
 * This port's lisa_os_get_ticks() already returns milliseconds.  Keep an
 * explicit millisecond API for code shared with the Linux port.
 */
uint64_t lisa_os_get_tick_ms(void);

/**
 * @brief gettime
 * @return uint32_t 秒
 */
uint32_t lisa_os_get_time(void);

/**
 * @brief rand
 * @return uint32_t 
 */
uint32_t lisa_rand32(void);

uint64_t lisa_os_get_time_ssl(void *arg);

#endif  //__LISA_OS_TIME__
