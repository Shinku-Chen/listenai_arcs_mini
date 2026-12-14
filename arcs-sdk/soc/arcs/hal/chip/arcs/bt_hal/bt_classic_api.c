/*
 * bt_classic_api.c
 *
 *  bt stack interface functions
 */

/*
 * INCLUDES
 ****************************************************************************************
 */
#include <string.h>
#include <assert.h>
#include <stdlib.h>    // standard lib functions
#include <stddef.h>    // standard definitions
#include <stdint.h>    // standard integer definition
#include <stdbool.h>   // boolean definition

#include "log_print.h"
#include "nvs.h"

//#include "plf.h"

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"

#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_classic_api.h"
#include "bt_test_api.h"

#if BT_STACK_PRESENT
#include "bt_a2dp.h"
#include "bt_classic_media_api.h"
#include "bt_hfp.h"
#include "bt_classic_call_api.h"

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

/*
 * LOCAL VARIABLES
 ****************************************************************************************
 */

/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */

/*
 * LOCAL FUNCTIONS
 ****************************************************************************************
 */

/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */

/**
 ****************************************************************************************
 * @brief initialize platform
 *
 *
 ****************************************************************************************
 */

bool bt_stack_classic_connected(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    return stack_env->bt_classic_connected;
}

void bt_stack_bt_scan(uint8_t scan_en)
{
    /// AT command test mode is active: BT scan is not allowed.
    uint8_t bt_test_mode = bt_stack_test_mode_get();

    if (bt_test_mode == 1)
    {
        return;
    }

    bt_classic_scan_enable(scan_en);
}

void bt_stack_bt_inquiry_ex(uint8_t disc_mode, uint8_t max_count, uint8_t inq_len)
{
    /// AT command test mode is active: BT inquiry is not allowed.
    uint8_t bt_test_mode = bt_stack_test_mode_get();

    if (bt_test_mode == 1)
    {
        return;
    }

    bt_gap_discover_start(disc_mode, max_count, inq_len, false);
}

void bt_stack_bt_inquiry(uint8_t disc_mode, uint8_t max_count)
{
    bt_stack_bt_inquiry_ex(disc_mode, max_count, 8);
}

void bt_stack_bt_inquiry_stop(void)
{
    bt_gap_discover_stop();
}

void bt_stack_bt_connect(gap_bdaddr_t addr, uint16_t type, uint16_t clk_off, uint8_t page_scan_rep_mode)
{
    /// AT command test mode is active: BT connection is not allowed.
    uint8_t bt_test_mode = bt_stack_test_mode_get();

    if (bt_test_mode == 1)
    {
        return;
    }
    bt_gap_connect(addr, type, clk_off, page_scan_rep_mode);
}

void bt_stack_bt_connect_cancel(void)
{
    bt_gap_connect_cancel();
}

void bt_stack_bt_disconnect(uint8_t conidx, uint8_t reason)
{
    bt_gap_disconnect(conidx, reason);
}

#endif
