/**
 ****************************************************************************************
 *
 * @file bt_platform.h
 *
 * @brief Header file - BT STACK INTERFACE.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_PLATFORM_H_
#define BT_PLATFORM_H_

#include <stdint.h>

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
/*
 * DEFINES
 ****************************************************************************************
 */

/*
 * ENUMERATIONS
 ****************************************************************************************
 */


/*
 * GLOBAL VARIABLE DECLARATIONS
 ****************************************************************************************
 */

void bt_platform_init(uint32_t flag);
void bt_platform_open(uint32_t flag);
void bt_platform_close(uint32_t flag);

/* set flag for restore ARCS BT hardware after light-sleep peripheral reset. */
void bt_platform_light_sleep_restore_request(void);

/* Restore ARCS BT hardware after light-sleep peripheral reset. */
void bt_platform_light_sleep_restore(void);


/// @} BT STACK
#endif // BT_PLATFORM_H_
