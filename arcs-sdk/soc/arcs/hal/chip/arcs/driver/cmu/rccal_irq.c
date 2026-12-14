/**
  ******************************************************************************
  * @file    rccal_irq.c
  * @brief   Shared RC32k calibration-done interrupt dispatcher.
  ******************************************************************************
  */

#include "ClockManager.h"

static HAL_CRM_Rc32kCaliCallback_t
    rccali_callbacks[HAL_CRM_RCCALI_CLIENT_MAX];
static uint8_t rccali_irq_registered;

static void HAL_CRM_Rc32kCaliIrqHandler(void)
{
    HAL_CRM_Rc32kCaliCallback_t callback;
    uint32_t result;
    uint8_t length;
    uint32_t client;

    if (!IP_AON_CTRL->REG_BT_RC_CALI_IRQ.bit.RCCAL_DONE_RAWSTAT) {
        clear_IRQ(IRQ_RCCAL_DONE_VECTOR);
        return;
    }

    /* All clients must consume the same completed calibration sample. */
    result = IP_AON_CTRL->REG_BT_RC_CALI.bit.RCCAL_RESULT;
    length = IP_AON_CTRL->REG_BT_RC_CALI.bit.RCCAL_LENGTH;

    for (client = 0; client < HAL_CRM_RCCALI_CLIENT_MAX; client++) {
        callback = rccali_callbacks[client];
        if (callback != NULL) {
            callback(result, length);
        }
    }

    /* Ensure the source and local pending state are clear after all clients. */
    IP_AON_CTRL->REG_BT_RC_CALI_IRQ.bit.RCCAL_DONE_CLR = 1;
    clear_IRQ(IRQ_RCCAL_DONE_VECTOR);
}

int32_t HAL_CRM_Rc32kCaliSubscribe(HAL_CRM_Rc32kCaliClient_t client,
                                   HAL_CRM_Rc32kCaliCallback_t callback)
{
    if ((client < 0) || (client >= HAL_CRM_RCCALI_CLIENT_MAX) ||
        (callback == NULL)) {
        return CSK_DRIVER_ERROR_PARAMETER;
    }

    disable_IRQ(IRQ_RCCAL_DONE_VECTOR);
    rccali_callbacks[client] = callback;
    __COMPILER_BARRIER();

    if (!rccali_irq_registered) {
        register_ISR(IRQ_RCCAL_DONE_VECTOR,
                     HAL_CRM_Rc32kCaliIrqHandler, NULL);
        rccali_irq_registered = 1;
    }

    IP_AON_CTRL->REG_BT_RC_CALI_IRQ.bit.RCCAL_DONE_MASK = 1;
    enable_IRQ(IRQ_RCCAL_DONE_VECTOR);

    return CSK_DRIVER_OK;
}

int32_t HAL_CRM_Rc32kCaliUnsubscribe(HAL_CRM_Rc32kCaliClient_t client)
{
    uint32_t registered_clients = 0;
    uint32_t i;

    if ((client < 0) || (client >= HAL_CRM_RCCALI_CLIENT_MAX)) {
        return CSK_DRIVER_ERROR_PARAMETER;
    }

    disable_IRQ(IRQ_RCCAL_DONE_VECTOR);
    rccali_callbacks[client] = NULL;
    __COMPILER_BARRIER();

    for (i = 0; i < HAL_CRM_RCCALI_CLIENT_MAX; i++) {
        if (rccali_callbacks[i] != NULL) {
            registered_clients++;
        }
    }

    if (registered_clients) {
        enable_IRQ(IRQ_RCCAL_DONE_VECTOR);
    } else {
        IP_AON_CTRL->REG_BT_RC_CALI_IRQ.bit.RCCAL_DONE_MASK = 0;
        IP_AON_CTRL->REG_BT_RC_CALI_IRQ.bit.RCCAL_DONE_CLR = 1;
        clear_IRQ(IRQ_RCCAL_DONE_VECTOR);
        register_ISR(IRQ_RCCAL_DONE_VECTOR, NULL, NULL);
        rccali_irq_registered = 0;
    }

    return CSK_DRIVER_OK;
}
