#ifndef __LISA_COMMON_TYPEDEF__
#define __LISA_COMMON_TYPEDEF__

#include <stdbool.h>

#ifndef false
#define false (0)
#endif

#ifndef true
#define true (1)
#endif

#define LISA_OS_WAIT_FOREVER         (0xffffffffU) /* Wait forever timeout value */

typedef enum  {
   	LISA_OS_PRIORITY_IDLE            = 7,
    LISA_OS_PRIORITY_LOW             = 8,
    LISA_OS_PRIORITY_BELOW_NORMAL    = 9,
    LISA_OS_PRIORITY_NORMAL          = 10,
    LISA_OS_PRIORITY_ABOVE_NORMAL    = 11,
    LISA_OS_PRIORITY_HIGH            = 12,
    LISA_OS_PRIORITY_REAL_TIME       = 13
} LISA_OS_Priority;

#endif  // v
