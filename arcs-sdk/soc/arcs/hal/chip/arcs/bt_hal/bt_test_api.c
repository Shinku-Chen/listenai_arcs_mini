/*
 * bt_test_api.c
 *
 *  bt/ble test interface functions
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

#include "bt_config.h"
#include "log_print.h"

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"

#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_at.h"
#include "bt_test_api.h"
#include "bt_ctrl_at.h"
#include "btos_al.h"
#include "bt_os_task.h"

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
/// AT test mode flag (BT_STACK_TEST_MODE_OFF / BT_STACK_TEST_MODE_ON)
uint8_t g_bt_stack_test_mode = BT_STACK_TEST_MODE_OFF;

/*
 * LOCAL FUNCTIONS
 ****************************************************************************************
 */

/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */

void bt_stack_test_mode_set(uint8_t mode)
{
    CLOGD("bt_stack_test_mode_set:%d->%d", g_bt_stack_test_mode, mode);
    g_bt_stack_test_mode = mode;
}

uint8_t bt_stack_test_mode_get(void)
{
    return g_bt_stack_test_mode;
}

#if (BT_CFG_LOCAL_HOST)
void bt_stack_test_set_bd_addr(const uint8_t *bd_addr)
{
    app_bt_at_set_bd_addr(bd_addr);
}

#if (BT_STACK_PRESENT)
void bt_stack_test_dut_mode_enable(void)
{
    app_bt_at_dut_mode_enable();
}

void bt_stack_test_disconnect(const uint8_t *bd_addr)
{
    app_bt_at_disconnect(bd_addr);
}

void bt_stack_test_set_event_filter(uint8_t filter_type, uint8_t filter_con_type, const uint8_t *con)
{
    app_bt_at_set_event_filter(filter_type, filter_con_type, con);
}

void bt_stack_test_non_sig_tx(uint8_t pkt_type, uint16_t pkt_len, uint8_t pkt_per,
                              uint8_t pattern, uint8_t tx_ch, uint8_t tx_power, uint8_t tx_value)
{
    app_bt_at_non_sig_tx(pkt_type, pkt_len, pkt_per, pattern, tx_ch, tx_power, tx_value);
}

void bt_stack_test_non_sig_rx(const uint8_t *peer_bd_addr, uint8_t pkt_type,
                              uint8_t rx_ch, uint8_t infinite_mode)
{
    app_bt_at_non_sig_rx(peer_bd_addr, pkt_type, rx_ch, infinite_mode);
}

void bt_stack_test_non_sig_disable(void)
{
    app_bt_at_non_sig_disable();
}

void bt_stack_test_non_sig_rx_get_data(void)
{
    app_bt_at_non_sig_rx_get_data();
}

void bt_stack_test_set_name(const uint8_t *name, uint8_t name_len)
{
    app_bt_at_set_name(name, name_len);
}

#endif // (BT_STACK_PRESENT)

#if (BLE_HOST_PRESENT)
void bt_stack_test_ble_non_sig_tx(uint8_t channel, uint8_t data_len, uint8_t payload, uint8_t phy)
{
    app_bt_at_ble_non_sig_tx(channel, data_len, payload, phy);
}

void bt_stack_test_ble_non_sig_rx(uint8_t channel, uint8_t phy, uint8_t mod_idx, uint8_t infinite_rx_mode)
{
    app_bt_at_ble_non_sig_rx(channel, phy, mod_idx, infinite_rx_mode);
}

void bt_stack_test_ble_non_sig_end(void)
{
    app_bt_at_ble_non_sig_end();
}
#endif // (BLE_HOST_PRESENT)
#endif // (BT_CFG_LOCAL_HOST)

#if BT_CFG_LOCAL_CONTROLLER
/* Local counterparts of the release controller AT/MRPC interface. */
extern void llm_get_local_pub_addr(uint8_t *addr);
extern void ld_bd_addr_get(uint8_t *addr);

#if(BT_EMB_PRESENT)
#ifndef NAME_VECT_SIZE
#define NAME_VECT_SIZE      14
#endif

struct name_vect
{
    uint8_t vect[NAME_VECT_SIZE];
};

extern void LM_GetLocalNameSeg(struct name_vect *name_seg, uint8_t name_offset,
                               uint8_t *name_len);
#endif

ls_err_t bt_ctrl_set_api(uint16_t cmd_id, uint8_t *param, uint32_t param_len)
{
    btos_event_t event;
    bt_at_cmd_t *cmd;

    /* Keep the enclosing event and command within the 16-bit message format. */
    if ((param_len && param == NULL) ||
        param_len > UINT16_MAX - sizeof(btos_msg_t) - sizeof(bt_at_cmd_t))
        return LS_FAIL;

    uint16_t length = sizeof(bt_at_cmd_t) + param_len;
    event.msg_body = btos_malloc(sizeof(btos_msg_t) + length);
    if (event.msg_body == NULL)
        return LS_FAIL;

    event.msg_body->msg_id = BT_OS_AT_SEND_EVT;
    event.msg_body->param_len = length;
    cmd = (bt_at_cmd_t *)event.msg_body->param;
    cmd->at_id = cmd_id;
    cmd->data_len = param_len;
    if (param_len)
        memcpy(cmd->data, param, param_len);

    /* Match local application submission: never block on our own BT queue. */
    if (btos_send_event(OS_TASK_ID_BT, &event, BTOS_TASK_NO_DELAY) != pdTRUE)
    {
        btos_free(event.msg_body);
        return LS_FAIL;
    }
    return LS_OK;
}

ls_err_t bt_ctrl_get_api(uint16_t cmd_id, bt_ctrl_rsp_t *rsp)
{
    if (rsp == NULL)
    {
        return LS_FAIL;
    }

    memset(rsp, 0, sizeof(bt_ctrl_rsp_t));
    rsp->cmd_id = cmd_id;

    switch (cmd_id)
    {
        case BT_AT_BT_GET_BD_ADDR_CMD:
        {
            #if(BT_EMB_PRESENT)
            ld_bd_addr_get(rsp->u.bd_addr.bt.addr);
            #endif
            #if(BLE_EMB_PRESENT)
            llm_get_local_pub_addr(rsp->u.bd_addr.ble.addr);
            #endif
        }break;

        case BT_AT_BT_GET_NAME_CMD:
        {
            #if(BT_EMB_PRESENT)

            struct name_vect seg;
            uint8_t total = 0;
            uint8_t tmp   = 0;
            uint8_t got   = 0;

            LM_GetLocalNameSeg(&seg, 0, &total);

            /* keep room for the terminator */
            if (total > (BT_AT_NAME_LEN - 1))
            {
                total = BT_AT_NAME_LEN - 1;
            }

            while (got < total)
            {
                uint8_t n = total - got;

                if (n > NAME_VECT_SIZE)
                {
                    n = NAME_VECT_SIZE;
                }

                LM_GetLocalNameSeg(&seg, got, &tmp);
                memcpy(&rsp->u.name.name[got], seg.vect, n);
                got += n;
            }

            rsp->u.name.len = got;
            #endif
        }break;

        default:
        {
            CLOGD("bt_ctrl_get_api unknown id:0x%x", cmd_id);
            return LS_FAIL;
        }
    }

    return LS_OK;
}

#endif /* BT_CFG_LOCAL_CONTROLLER */
