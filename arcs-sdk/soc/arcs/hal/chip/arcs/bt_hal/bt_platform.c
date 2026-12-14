/*
 * bt_platform.c
 *
 *  bt ip interface functions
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
#if (IC_BOARD == 1)
#include "ClockManager.h"
#include "Driver_TRNG.h"
#endif

//#include "plf.h"

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"

#include "bt_drv.h"
#include "bt_stack_cfg.h"
#include "bt_ble_if.h"
#include "bt_platform.h"
#include "rtos_al.h"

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
extern void Bt_BootClock_Init(void);
extern void rf_init_bt(void);
extern void bt_disable_bt_clock(void);
#if RFCALI_BT_EN
/// wakeup restore bt calibrate value
extern void bt_wakeup_calib_value_reinit(void);
#endif
extern void aon_ctrl_init(void);
extern void bt_drv_reg_init(uint8_t reset_state);

extern void lsip_bt_open(void);
extern void lsip_bt_close(void);
extern void lsip_int_disable(void);
extern void lsip_int_clear(void);
extern void ke_task_msg_flush_all(void);
extern void ke_flush(void);

extern int main();

/* Bring-up diagnostics only: disable before release; the seed is sensitive. */
#ifndef BT_RANDOM_DIAG
#define BT_RANDOM_DIAG 0
#endif

/*
 * LOCAL FUNCTIONS
 ****************************************************************************************
 */
/**
 ****************************************************************************************
 * @brief initialize platform
 *
 *
 ****************************************************************************************
 */

/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */


#if (BUILD_ROM == 0)
//extern int main(void);
void platform_reset_patch(uint32_t error)
{
	void (*pReset)(void);

    if(error == RESET_AND_LOAD_FW || error == RESET_TO_ROM)
    {
        // Not yet supported
    }
    else
    {
        // Restart FW
        pReset = (void *)(main);
        pReset();
    }
}
#endif
void platform_reset(uint32_t error)
{
#if 0
	void (*pReset)(void);

    // Disable interrupts
    //GLOBAL_INT_STOP();

    #if PLF_UART
    // Wait UART transfer finished
    uart_finish_transfers();
    #if !(BLE_EMB_PRESENT) && !(BT_EMB_PRESENT)
    uart2_finish_transfers();
    #endif // !BLE_EMB_PRESENT && !(BT_EMB_PRESENT)
    #endif //PLF_UART

    // Store information in unloaded area
    unloaded_area->error = error;

    if(error == RESET_AND_LOAD_FW || error == RESET_TO_ROM)
    {
        // Not yet supported
    }
    else
    {
        // Restart FW
        pReset = (void * )(0x0);
        pReset();
    }
#endif

	void (*pReset)(void);

    if(error == RESET_AND_LOAD_FW || error == RESET_TO_ROM)
    {
        // Not yet supported
    }
    else
    {
        // Restart FW
        pReset = (void *)(main);
        pReset();
    }

}

#if (IC_BOARD == 1)
/* Seed the Bluetooth PRNG from the ASIC TRNG and optionally log a preview. */
static void bt_platform_random_init(void)
{
    /* ARCS ls_rand() is a fixed-zero stub. Use the dedicated TRNG instead.
     * This one-shot initialization owns TRNG until the seed has been read. */
    void *trng = TRNG();
    uint32_t seed = 1;
    uint32_t start_us = (uint32_t)rtos_get_sys_us();
    int32_t status;
    const char *stage = "init";

    __HAL_CRM_TRNG_CLK_ENABLE();
    status = HAL_TRNG_Initialize(trng);
    if (status == CSK_DRIVER_OK)
    {
        stage = "power";
        status = HAL_TRNG_PowerControl(trng, CSK_POWER_FULL);
        if (status == CSK_DRIVER_OK)
        {
            /* Polling only; no callback is installed. Set the same timing on
             * cold boot and on subsequent Bluetooth open/close cycles. */
            (void)HAL_TRNG_InterruptDisable(trng);
            stage = "config";
            status = HAL_TRNG_Control(trng, CSK_TRNG_COLDTIME_2_24 |
                                      CSK_TRNG_HOTTIME_2_18 | CSK_TRNG_DELAYTIME_2_12);
            if (status == CSK_DRIVER_OK)
            {
                stage = "enable";
                status = HAL_TRNG_Enable(trng);
            }
            if (status == CSK_DRIVER_OK)
            {
                stage = "ready";
                /* Use elapsed time, not a post-decrement counter that wraps
                 * on timeout. Only read DATA after an explicit ready result. */
                start_us = (uint32_t)rtos_get_sys_us();
                do
                {
                    status = HAL_TRNG_GetDataReady(trng);
                } while (status == 0 &&
                         (uint32_t)((uint32_t)rtos_get_sys_us() - start_us) < 1000000U);
                if (status == 1)
                {
                    seed = (uint32_t)HAL_TRNG_GetData(trng);
                    status = CSK_DRIVER_OK;
                }
                else if (status == 0)
                {
                    status = CSK_DRIVER_ERROR_TIMEOUT;
                }
            }
            (void)HAL_TRNG_Disable(trng);
            (void)HAL_TRNG_PowerControl(trng, CSK_POWER_OFF);
        }
        (void)HAL_TRNG_Uninitialize(trng);
    }
    __HAL_CRM_TRNG_CLK_DISABLE();

    if (status != CSK_DRIVER_OK)
    {
        /* Keep the existing void initialization API, but never report the
         * deterministic fallback as successful hardware entropy. */
        CLOGE("BT RNG FAILED: stage=%s status=%ld fallback=1", stage, (long)status);
    }
    srand(seed);
#if BT_RANDOM_DIAG
    uint32_t sample[4];
    for (uint8_t i = 0; i < 4; i++)
    {
        sample[i] = (uint32_t)rand();
    }
    CLOGI("BT RNG: status=%ld seed=%08lx wait_us=%lu rand=%08lx,%08lx,%08lx,%08lx",
          (long)status, (unsigned long)seed,
          (unsigned long)((uint32_t)rtos_get_sys_us() - start_us),
          (unsigned long)sample[0], (unsigned long)sample[1],
          (unsigned long)sample[2], (unsigned long)sample[3]);
    /* The diagnostic preview must not consume the stack's random sequence. */
    srand(seed);
#endif
}
#endif

void bt_platform_init(uint32_t flag)
{
#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    // BTIP CLK INIT
    Bt_BootClock_Init();
#endif

#if (IC_BOARD == 1)
    bt_platform_random_init();
#else
    srand(1);
#endif
}

extern void ke_mem_reset(void);
extern void hal_sw_trigger_clean(void);
void bt_platform_close(uint32_t flag)
{
#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    // Mask BT interrupts before closing the BT core and gating its clock.
    txrx_int_disable();
    lsip_int_disable();

    //mask isr
    // BTIP clk close
    //BTIP power off
    lsip_bt_close();

    // Clear any level-triggered requests raised during shutdown while both IRQs remain masked.
    lsip_int_clear();
    txrx_int_clear();

    /// clear bt task;
    //ke_flush();
    ke_task_msg_flush_all();
    ke_mem_reset();

    // Disable BTIP CLK
    bt_disable_bt_clock();

    //disable
    //hal_sw_trigger_clean();

#endif

}


static bool s_light_sleep_restore_pending = false;

void bt_platform_light_sleep_restore(void)
{
#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    if (s_light_sleep_restore_pending == true) {
        CLOGI("%s\n", __func__);
        /* SRAM/PSRAM retain the stack state, but BT hardware registers do not. */
        Bt_BootClock_Init();
        rf_init_bt();
        bt_drv_reg_init(1);

        #if RFCALI_BT_EN
        bt_wakeup_calib_value_reinit();
        #endif

        GLOBAL_INT_DISABLE();
        s_light_sleep_restore_pending = false;
        GLOBAL_INT_RESTORE();
    }
#endif
}

void bt_platform_light_sleep_restore_request(void)
{
    GLOBAL_INT_DISABLE();
    s_light_sleep_restore_pending = true;
    GLOBAL_INT_RESTORE();
}


void bt_platform_open(uint32_t flag)
{
#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    bt_platform_light_sleep_restore();
    lsip_bt_open();
#endif

}

