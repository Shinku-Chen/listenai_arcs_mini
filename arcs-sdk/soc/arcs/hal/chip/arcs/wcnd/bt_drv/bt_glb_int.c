/*
 * bt_glb_int.c
 *
 *  bt global interrupt
 */

/*
 * INCLUDES
 ****************************************************************************************
 */
#include "arcs_ap.h"
#include "bt_config.h"
#include "ClockManager.h"

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

#if (BT_DUAL_MODE) || (SINGLE_RUN_ON_DUAL)
extern void lsip_isr(void);
#elif (BLE_EMB_PRESENT)
extern void lsble_single_isr(void);  // TODO: Change the name
#elif (BT_EMB_PRESENT)
#endif

extern void lsip_rccali_irq_handle(void);

static void bt_rccali_done(uint32_t result, uint8_t length)
{
    (void)result;
    (void)length;
    lsip_rccali_irq_handle();
}
/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */
uint8_t bt_irq_ready = 0;

#define BT_IRQ_ECLIC_LEVEL 1

/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */
void bt_enable_GINT()
{
    enable_GINT();
}

void bt_disable_GINT()
{
    disable_GINT();
}

void bt_enable_IRQ()
{
    if (bt_irq_ready)
        enable_IRQ(IRQ_BT_VECTOR);
}

void bt_disable_IRQ()
{
    if (bt_irq_ready)
        disable_IRQ(IRQ_BT_VECTOR);
}

void bt_irq_set_level(uint8_t level)
{
    if (!bt_irq_ready) {
        ECLIC_SetLevelIRQ(IRQ_BT_VECTOR, level);
        return;
    }

    disable_IRQ(IRQ_BT_VECTOR);
    ECLIC_SetLevelIRQ(IRQ_BT_VECTOR, level);
    enable_IRQ(IRQ_BT_VECTOR);
}

void lsip_int_enable(void)
{
    //PTCH(void, lsip_int_enable);
#if (BT_DUAL_MODE) || (SINGLE_RUN_ON_DUAL)
    register_ISR(IRQ_BT_VECTOR, lsip_isr, NULL);
    ECLIC_SetLevelIRQ(IRQ_BT_VECTOR, BT_IRQ_ECLIC_LEVEL);
    enable_IRQ(IRQ_BT_VECTOR);

    //register_ISR(IRQ_TIMER0_VECTOR, lsip_isr, NULL);
    //enable_IRQ(IRQ_TIMER0_VECTOR);

#elif (BLE_EMB_PRESENT)
    register_ISR(IRQ_BT_VECTOR, lsble_single_isr, NULL);
    ECLIC_SetLevelIRQ(IRQ_BT_VECTOR, BT_IRQ_ECLIC_LEVEL);
    enable_IRQ(IRQ_BT_VECTOR);

    //register_ISR(IRQ_TIMER0_VECTOR, lsble_single_isr, NULL);
    //enable_IRQ(IRQ_TIMER0_VECTOR);
#elif (BT_EMB_PRESENT)
#endif
//#if (LS_RC_CLOCK_MOD == 3)
    HAL_CRM_Rc32kCaliSubscribe(HAL_CRM_RCCALI_CLIENT_BT,
                               bt_rccali_done);
//#endif

    ECLIC_SetLevelIRQ(IRQ_BT_VECTOR, 1);
    ECLIC_SetPriorityIRQ(IRQ_BT_VECTOR, 1);

    bt_irq_ready = 1;
}

void lsip_int_clear(void)
{
    clear_IRQ(IRQ_BT_VECTOR);
}

// Mask the BT interrupt at the ECLIC during BT shutdown.
void lsip_int_disable(void)
{
    // Prevent bt_irq_set_level()/bt_enable_IRQ() from re-enabling the IRQ while BT is closed.
    bt_irq_ready = 0;
    disable_IRQ(IRQ_BT_VECTOR);
    clear_IRQ(IRQ_BT_VECTOR);
}



