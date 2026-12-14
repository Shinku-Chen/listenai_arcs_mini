/*
 * bt_at_if.c
 *
 *  bt stack interface functions
 */

/*
 * INCLUDES
 ****************************************************************************************
 */
#include <string.h>
#include <stddef.h>    // standard definitions
#include <stdint.h>    // standard integer definition
#include <stdio.h>
#include "atcmd.h"
#include "bt_config.h"
#include "log_print.h"
#include "nvs.h"

//#include "plf.h"

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"
#include "bt_api.h"
#include "bt_test_api.h"
#include "bt_stack_cfg.h"
#include "atcmd_bt_if.h"
//#include "bt_stack_if.h"
#if BT_STACK_PRESENT
#include "bt_classic_if.h"
#endif
//#include "bt_ble_if.h"

#include "bt_os_task.h"

#ifdef CFG_AMP_IPC
#include "bt_ipc_api.h"
#endif
#include "bt_stack_hal.h"
#include "bt_app_hal.h"
#include "bt_call_hal.h"
#include "bt_music_hal.h"
#include "bt_music_dummy_hal.h"
#include "bt_hfp_dummy_hal.h"
#if BT_STACK_PRESENT && BT_MUSIC_PRESENT
#include "bt_a2dp.h"
#include "bt_avrcp.h"
#endif

/*
 * MACROS
 ****************************************************************************************
 */

#define LEA_SCAN_TYPE (GAPM_SCAN_TYPE_GEN_DISC)
/// (GAPM_SCAN_PROP_PHY_1M_BIT | GAPM_SCAN_PROP_ACTIVE_1M_BIT)
#define LEA_SCAN_PHY  ((1 << 0) | (1 << 2))
#define LEA_SCAN_INTV (320)
#define LEA_SCAN_WIN  (160)

/*
 * DEFINES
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

extern uint32_t adv_report_num;

void* ble_scan_timer = NULL;


/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

//#if (BT_EMB_PRESENT)
#if (BT_STACK_PRESENT)
extern void bt_classic_scan_enable(uint8_t enable);

extern void bt_gap_delete_bond(gap_bdaddr_t *bdaddr);

#endif

//extern int hci_wr_scan_en_cmd_handler(void *param, uint16_t opcode);
//extern int hci_create_con_cmd_handler(void *param, uint16_t opcode);
//extern int hci_inq_cmd_handler(void *param, uint16_t opcode);
//#endif

//#if (BLE_EMB_PRESENT)
#if BLE_HOST_PRESENT
extern uint8_t app_ble_adv_start(uint8_t adv_id, uint8_t adv_type);
extern uint8_t app_ble_adv_stop(uint8_t adv_id);
extern uint8_t app_ble_scan_param(uint8_t type, uint8_t phy, uint16_t scan_intv, uint16_t scan_win);
extern uint8_t app_ble_scan_stop(uint8_t scan_id);
extern uint8_t app_ble_scan_start(uint8_t scan_id);
extern uint8_t app_ble_conn(gap_bdaddr_t addr, uint8_t phy, uint16_t conn_intv_min, uint16_t conn_intv_max, uint16_t conn_latency, uint16_t conn_super_to);
extern uint8_t app_ble_conn_update(uint8_t conidx, uint16_t conn_intv_min, uint16_t conn_intv_max, uint16_t latency, uint16_t super_to);
extern uint8_t app_ble_disconnect(uint8_t conidx, uint8_t reason);
extern uint8_t app_bt_open(uint8_t type);
extern uint8_t app_bt_close(uint8_t type);
#endif

extern uint8_t llm_get_link_id(struct bd_addr *p_bd_addr);
//#endif

extern void rf_start_test_tone(uint16_t channel, uint8_t power);
extern void uart_init(void);
extern void rf_set_tx_power(uint8_t power);
extern void rf_stop_test_tone();

#define  PARAM_ID_DEVICE_NAME                 (0x02)

#if defined(MFG_RF_TEST)
extern void bt_apply_power_for_chan_nonsignal(uint8_t is_bt, uint8_t chan);
extern void phy_config_temp_sense_timer(uint32_t period);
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
bt_at_cmd_t *atcmd_msg_alloc( btos_event_t *ev, uint32_t size)
{
    ev->msg_body = btos_malloc(sizeof(btos_msg_t)+size);
    if(ev->msg_body == NULL)
    {
        return NULL;
    }

    ev->msg_body->msg_id = BT_OS_AT_SEND_EVT;
    ev->msg_body->param_len = size;
    return (bt_at_cmd_t *)ev->msg_body->param;
}

void* atcmd_msg_proc(uint16_t msg_id, void * msg_body, uint32_t msg_body_len, btos_event_t *evn_ptr)
{
    bt_at_cmd_t *at_cmd;

    CLOGD("atcmd_msg_proc: msg_id 0x%x", msg_id);
    at_cmd = atcmd_msg_alloc(evn_ptr, msg_body_len+sizeof(bt_at_cmd_t));
    if(at_cmd == NULL)
    {
        return NULL;
    }

    at_cmd->at_id = msg_id;
    at_cmd->data_len = msg_body_len;
    if(0 !=msg_body_len)
    {
        memcpy(at_cmd->data, msg_body, msg_body_len);
    }

    return evn_ptr;
}

/**
 ****************************************************************************************
 * @brief Pack an AT message and send it to the BT task, waiting forever.
 *
 * This collapses the repeated atcmd_msg_proc + btos_send_event(OS_TASK_ID_BT, ...)
 * pattern used by every AT send wrapper in this file.
 *
 * @param[in] msg_id        AT message id (BT_AT_*).
 * @param[in] msg_body      Pointer to the message payload (may be NULL).
 * @param[in] msg_body_len  Payload length in bytes (0 when msg_body is NULL).
 *
 * @return Status from btos_send_event.
 ****************************************************************************************
 */
static uint8_t atcmd_bt_send(uint16_t msg_id, const void *msg_body, uint32_t msg_body_len)
{
    btos_event_t ev;
    if(atcmd_msg_proc(msg_id, (void *)msg_body, msg_body_len, &ev) == NULL)
    {
        return 0;
    }
    uint8_t status = btos_send_event(OS_TASK_ID_BT, &ev, (uint32_t)BTOS_TASK_MAX_DELAY);
    if(status == 0)
    {
        btos_free(ev.msg_body);
    }
    return status;
}

uint8_t atcmd_paired_list_send(const atcmd_pair_req_t *params)
{
#if BT_CFG_LOCAL_HOST && BT_STACK_NVDS_SUPPORT && !defined(MFG_RAM_TEST)
    if(params == NULL || params->classic > 1 || params->operation > ATCMD_PAIR_CLEAR)
    {
        return LS_FAIL;
    }
    /* btos_send_event returns a FreeRTOS boolean, not an ls_err_t. */
    return atcmd_bt_send(BT_AT_HOST_PAIRED_LIST, params, sizeof(*params)) ? LS_OK : LS_FAIL;
#else
    (void)params;
    return LS_FAIL;
#endif
}

#if BT_CFG_LOCAL_HOST && BT_STACK_NVDS_SUPPORT && !defined(MFG_RAM_TEST)
static void atcmd_paired_list_handler(const atcmd_pair_req_t *params)
{
    gap_bdaddr_t peers[(NVS_COUNT_LK > NVS_COUNT_LTK) ? NVS_COUNT_LK : NVS_COUNT_LTK] = {0};
    gap_bdaddr_t addr = {0};
    uint8_t count = 0;
    uint8_t status = 0;
    const char *name = params->classic ? "BTPAIREDLIST" : "BLEPAIREDLIST";
    char line[96];

    /* Use a local output buffer: AT_PRINTF shares a buffer with the AT task. */
    if(params->classic > 1 || params->operation > ATCMD_PAIR_CLEAR)
    {
        status = 2;
        goto done;
    }
    if(bt_stack_if_get_env()->bt_open != BT_STATE_OPENED)
    {
        status = 1;
        goto done;
    }
    memcpy(addr.addr, params->addr, sizeof(addr.addr));
    if(params->classic)
    {
#if BT_STACK_PRESENT
        if(params->operation != ATCMD_PAIR_QUERY)
        {
            bt_gap_delete_bond(params->operation == ATCMD_PAIR_CLEAR ? NULL : &addr);
        }
        count = bt_gap_get_paired_addr(peers);
#else
        status = 2;
#endif
    }
    else
    {
#if BLE_HOST_PRESENT && !defined(WCN_TYPE_BT_SINGLE)
        if(params->operation != ATCMD_PAIR_QUERY)
        {
            ble_gap_delete_bond(params->operation == ATCMD_PAIR_CLEAR ? NULL : &addr);
        }
        count = ble_gap_get_paired_addr(peers);
#else
        status = 2;
#endif
    }

    if(params->operation == ATCMD_PAIR_CLEAR && count != 0)
    {
        status = 3;
    }
    for(uint8_t i = 0; i < count; i++)
    {
        if(params->operation == ATCMD_PAIR_DELETE &&
           memcmp(peers[i].addr, addr.addr, sizeof(addr.addr)) == 0)
        {
            status = 3;
        }
        if(params->operation == ATCMD_PAIR_QUERY)
        {
            snprintf(line, sizeof(line), "+%s:ADDR,%u,%02X:%02X:%02X:%02X:%02X:%02X\r\n",
                     name, i, peers[i].addr[5], peers[i].addr[4], peers[i].addr[3],
                     peers[i].addr[2], peers[i].addr[1], peers[i].addr[0]);
            shell_output_fmt_string(line);
        }
    }
done:
    /* DONE carries operation, result, and remaining record count. */
    snprintf(line, sizeof(line), "+%s:DONE,%u,%u,%u\r\n",
             name, params->operation, status, count);
    shell_output_fmt_string(line);
}
#endif

#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) //(BLE_EMB_PRESENT)

uint8_t atcmd_ble_init_send(uint8_t init)
{
    return atcmd_bt_send(BT_AT_COMMON_BLE_INIT, &init, sizeof(uint8_t));
}

void atcmd_ble_init_handler(uint8_t init)
{
    CLOGD("at_ble_init_handler,init:%d",init);
    bt_stack_if_init(init);
}

extern ble_gap_cfg_t bt_stack_dev_cfg;
uint8_t atcmd_blename_send(uint8_t *name)
{
    uint8_t local_name[GAP_NAME_LEN];
    uint32_t len;

    if (name == NULL)
    {
        return LS_FAIL;
    }

    len = strlen((char *)name);
    if (len >= GAP_NAME_LEN)
    {
        len = GAP_NAME_LEN - 1;
    }

    memset(local_name, 0, sizeof(local_name));
    memcpy(local_name, name, len);

    return atcmd_bt_send(BT_AT_COMMON_BLE_NAME, local_name, len + 1);
}

uint8_t atcmd_ble_get_name(char *buf, uint8_t buf_len)
{
    uint8_t len;

    if ((buf == NULL) || (buf_len == 0))
    {
        return 0;
    }

    len = bt_stack_dev_cfg.name_len;
    if (len > (buf_len - 1))
    {
        len = buf_len - 1;
    }

    memset(buf, 0, buf_len);
    memcpy(buf, bt_stack_dev_cfg.name, len);

    return len;
}



void atcmd_ble_name_handler(uint8_t *name)
{
    uint8_t len;

    if (name == NULL)
    {
        return;
    }

    len = (uint8_t)strlen((char *)name);
    if (len >= GAP_NAME_LEN)
    {
        len = GAP_NAME_LEN - 1;
    }

    memset(bt_stack_dev_cfg.name, 0, GAP_NAME_LEN);
    memcpy(bt_stack_dev_cfg.name, name, len);
    bt_stack_dev_cfg.name_len = len;
    ble_gap_update_device_name(len, name);

    #if CFG_NVS
    nvds_put(PARAM_ID_DEVICE_NAME, len + 1, name);
    #endif

    CLOGD("at_ble_name_handler,len:%d,name:%s", len, name);
}

uint8_t atcmd_ble_scan_param_send(ble_scan_params_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_SCAN_PARAM, params, sizeof(ble_scan_params_t));
}

uint8_t atcmd_ble_scan_param_handler(ble_scan_params_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    #if (BLE_HOST_PRESENT)
    app_ble_scan_param(params->scan_type, params->scan_filt_policy, params->scan_intv, params->scan_window);
    #endif
    return status;
}

uint8_t atcmd_ble_scan_send(ble_scan_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_SCAN, params, sizeof(ble_scan_t));
}

void blescan_disable()
{
#if (BLE_HOST_PRESENT)
    app_ble_scan_stop(GAP_SCAN_ID_0);
#endif
}

void blescan_enable()
{
#if (BLE_HOST_PRESENT)
    app_ble_scan_start(GAP_SCAN_ID_0);
#endif
}

void ble_scan_timer_callback(void* handler)
{
    blescan_disable();
    ble_task_timer_uninit(ble_scan_timer);
    ble_scan_timer = NULL;
}

uint8_t atcmd_ble_scan_handler(ble_scan_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    adv_report_num = 0;

    ///disable conus scanning
    if (params->enable == 1)
    {
        blescan_disable();
    }
    ///enable conus scanning
    else
    {
        /// conus scanning
        if (params->intv == 0)
        {
            blescan_enable();
        }
        else
        {
            blescan_enable();
            if (!ble_task_timer_get(ble_scan_timer))
            {
                ble_task_timer_init((void**)&ble_scan_timer, ble_scan_timer_callback, ble_scan_timer);
                ble_task_timer_set(ble_scan_timer, params->intv * 1000);
            }
        }
    }
    return status;
}


uint8_t atcmd_ble_scan_rsp_data_send(ble_scan_rspdata_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_SCAN_RSP_DATA, params, sizeof(ble_scan_rspdata_t));
}

uint8_t atcmd_ble_scan_rsp_data_handler(ble_scan_rspdata_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    //hci_le_set_scan_rsp_data_cmd_handler(params, 0x2009);
    #if (BLE_HOST_PRESENT && !defined(BT_CLASSIC_ONLY_LIB_ACTIVE))
    ble_gap_adv_set_data(GAP_ADV_ID_0, 0, NULL, params->data_len, &params->rsp_data.data[0]);
    #endif

    return  status;
}

uint8_t atcmd_ble_adv_param_send(ble_adv_param_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_ADV_PARAM, params, sizeof(ble_adv_param_t));
}

uint8_t atcmd_ble_adv_param_handler(ble_adv_param_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    struct hci_out_le_set_adv_param_cmd cmd = {0};

    //cmd.adv_intv_min = params->adv_int_min;
    //cmd.adv_intv_max = params->adv_int_max;
    //cmd.adv_type     = params->adv_type;
    //cmd.adv_chnl_map = 0xFF;

    // start adv
    gap_bdaddr_t peer = {0};

    // Undirected ADV
    uint8_t disc   = GAPM_ADV_MODE_GEN_DISC;
    uint16_t flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_SCANNABLE;
    #if (BLE_HOST_PRESENT && !defined(BT_CLASSIC_ONLY_LIB_ACTIVE))
    ble_gap_adv_prepare(GAP_ADV_ID_0, GAPM_ADV_TYPE_LEGACY, disc, flags, GAP_ADV_SCAN_ANY_CON_ANY, params->adv_int_min, params->adv_int_max, peer, 0);
    #endif

    //hci_le_set_adv_param_cmd_handler(&cmd, 0x2006);

    return status;
}

uint8_t atcmd_ble_adv_data_send(ble_adv_data_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_ADV_DATA, params, sizeof(ble_adv_data_t));
}

uint8_t atcmd_ble_adv_data_handler(ble_adv_data_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    //hci_le_set_adv_data_cmd_handler(params, 0x2008);
    #if (BLE_HOST_PRESENT && !defined(BT_CLASSIC_ONLY_LIB_ACTIVE))
    ble_gap_adv_set_data(GAP_ADV_ID_0, params->data_len, &params->data.data[0], 0, NULL);
    #endif

    return status;
}


uint8_t atcmd_ble_adv_start_send(ble_adv_en_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_ADV_START, params, sizeof(ble_adv_en_t));
}

uint8_t atcmd_ble_adv_start_handler(ble_adv_en_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    //hci_le_set_adv_en_cmd_handler(params, 0x200A);
    #if (BLE_HOST_PRESENT && !defined(BT_CLASSIC_ONLY_LIB_ACTIVE))
    ble_gap_adv_start(GAP_ADV_ID_0);
    #endif

    return status;
}

uint8_t atcmd_ble_adv_stop_send(ble_adv_en_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_ADV_STOP, params, sizeof(ble_adv_en_t));
}

uint8_t atcmd_ble_adv_stop_handler(ble_adv_en_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BLE_HOST_PRESENT && !defined(BT_CLASSIC_ONLY_LIB_ACTIVE))
    ble_gap_adv_stop(GAP_ADV_ID_0);
    #endif

    //hci_le_set_adv_en_cmd_handler(params, 0x200A);

    return status;
}


uint8_t atcmd_ble_conn_send(ble_conn_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_CONN, params, sizeof(ble_conn_t));
}

uint8_t atcmd_ble_conn_handler(ble_conn_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    struct hci_out_le_create_con_cmd cmd = {0};
    gap_bdaddr_t addr;

    //cmd.scan_intv   = SCAN_INTERVAL_DFT;
    //cmd.scan_window = SCAN_WINDOW_DFT;
    //cmd.scan_intv   = SCAN_INTERVAL_DFT;
    //cmd.scan_window = SCAN_WINDOW_DFT;
    //cmd.init_filt_policy = 0;


    cmd.con_intv_min   = 0x50;
    cmd.con_intv_max   = 0x50;
    //cmd.con_latency    = 0;
    cmd.con_latency    = 0;
    cmd.superv_to      = params->timeout;

    //hci_le_create_con_cmd_handler(&cmd, 0x200D);

    memcpy(addr.addr, params->remote_addr.addr, BD_ADDR_LEN);
    addr.addr_type = params->addr_type;

    #if (BLE_HOST_PRESENT)
    app_ble_conn(addr, GAPM_INIT_PROP_1M_BIT, cmd.con_intv_min, cmd.con_intv_max, cmd.con_latency, cmd.superv_to);
    #endif

    //hci_le_create_con_cmd_handler(&cmd, 0x200D);


    return status;
}

uint8_t atcmd_ble_conn_update_send(ble_conn_update_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_CONN_UPDATE, params, sizeof(ble_conn_update_t));
}

uint8_t atcmd_ble_conn_update_handler(ble_conn_update_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    #if (BLE_HOST_PRESENT)
    app_ble_conn_update(params->conn_index, params->min_interval, params->max_interval, params->con_latency, params->timeout);
    #endif

    return status;
}


uint8_t atcmd_ble_disconn_send(ble_disconn_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_DISCONN, params, sizeof(ble_disconn_t));
}

uint8_t atcmd_ble_disconn_handler(ble_disconn_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    bt_stack_if_env_tag_t *p_env = bt_stack_if_get_env();

    /* NOTE: conidx used to come from the controller's llm_get_link_id() looked up
       by bd_addr; the host now uses the BLE connection index it maintains itself.
       env tracks a single BLE connection, so params->remote_addr no longer takes
       part in the match.
       Also: the original code always passed cmd.reason == 0 (an invalid disconnect
       reason); it is now the standard remote-user-terminated reason. */
    if ((p_env == NULL) || (p_env->bt_ble_connected == 0))
    {
        CLOGD("no ble connection");
        return CO_ERROR_COMMAND_DISALLOWED;
    }

    /* app_ble_disconnect() runs on the CP side and goes through GAP over HCI
       internally, so no direct controller call is required */
    #if (BLE_HOST_PRESENT)
    app_ble_disconnect(p_env->bt_ble_conidx, CO_ERROR_REMOTE_USER_TERM_CON);
    #endif

    return status;
}

uint8_t atcmd_ble_data_len_send(ble_data_len_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BLE_DATA_LEN, params, sizeof(ble_data_len_t));
}

uint8_t atcmd_ble_data_len_handler(ble_data_len_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    params->tx_time = BLE_MAX_TIME;
#if BLE_HOST_PRESENT
    ble_gap_set_data_len(params->conn_index, params->pkt_data_len, params->tx_time);
#endif
    //hci_le_set_data_len_cmd_handler(params->conn_index, params, 0x2022);

    return status;
}

uint8_t atcmd_ble_sec_param_send(ble_sec_param_t *params)
{
    return atcmd_bt_send(BT_AT_HOST_BLE_SEC_PARAM, params, sizeof(ble_sec_param_t));
}

uint8_t atcmd_ble_sec_param_handler(ble_sec_param_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    return status;
}

uint8_t atcmd_ble_enc_send(ble_enc_t *params)
{
    return atcmd_bt_send(BT_AT_HOST_BLE_ENC, params, sizeof(ble_enc_t));
}

uint8_t atcmd_ble_enc_handler(ble_enc_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    return status;
}

uint8_t atcmd_ble_key_reply_send(ble_key_reply_t *params)
{
    return atcmd_bt_send(BT_AT_HOST_BLE_KEY_REPLY, params, sizeof(ble_key_reply_t));
}

uint8_t atcmd_ble_key_reply_handler(ble_key_reply_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    return status;
}

uint8_t atcmd_ble_nonsignal_tx_send(uint8_t channel, uint8_t data_len, uint8_t payload, uint8_t phy, uint8_t fhss)
{
    ble_test_params_t test_params;

    test_params.channel = channel;
    test_params.data_len = data_len;
    test_params.payload = payload;
    test_params.phy = phy;
    test_params.fhss = fhss;

    #if defined(MFG_RF_TEST)
    bt_apply_power_for_chan_nonsignal(0, channel);
    phy_config_temp_sense_timer(2000000);
    #endif
    return atcmd_bt_send(BT_AT_TEST_BLE_NONSIGNAL_TX, &test_params, sizeof(ble_test_params_t));

}

uint8_t atcmd_ble_nonsignal_tx_handler(ble_test_params_t *params)
{
    uint8_t status = 0;
    if (  (params->channel > TEST_FREQ_MAX)
       || (params->payload > PAYL_INIFINITE)
       || (params->phy < TEST_PHY_MIN)
       || (params->phy > TX_TEST_PHY_MAX)
       || (params->fhss > 1))
    {
        status = 0x12;//CO_ERROR_INVALID_HCI_PARAM;
    }
    else
    {
        /* HCI LE TX Test V2 (0x2034). fhss is a vendor extension not carried by
         * the standard V2 command; cte_len/tx_pwr_lvl are set by the controller
         * handler. */
        #if (BLE_HOST_PRESENT)
        bt_stack_test_ble_non_sig_tx(params->channel, params->data_len,
                                   params->payload, params->phy);
        #endif
    }

    CLOGD("atcmd_ble_nonsignal_tx_handler,sta:0x%x, c:%d,d:%d,pay:%d,phy:%d,fhss:%d",status, params->channel, params->data_len, params->payload, params->phy, params->fhss);
    return status;
}

uint8_t atcmd_ble_nonsignal_rx_send(uint8_t channel, uint8_t phy, uint8_t mod_idx, uint8_t infinite_rx_mode)
{

    ble_test_params_t test_params;

    test_params.channel = channel;
    test_params.phy = phy;
    //use payload transport mod_idx!!!.
    test_params.payload = mod_idx;
    test_params.infinite_rx_mode = infinite_rx_mode;

    return atcmd_bt_send(BT_AT_TEST_BLE_NONSIGNAL_RX, &test_params, sizeof(ble_test_params_t));

}

void atcmd_ble_nonsignal_rx_handler(ble_test_params_t *params)
{
    uint8_t status = 0;
    uint8_t mod_idx = params->payload;

    if ((params->channel > TEST_FREQ_MAX)
        || (params->phy < TEST_PHY_MIN)
        || (params->phy > RX_TEST_PHY_MAX)
        || (mod_idx > 0x01))
    {
        status = 0x12;//CO_ERROR_INVALID_HCI_PARAM;
    }
    else
    {
        /* HCI LE RX Test V2 (0x2033). The infinite-RX flag is encoded in the PHY
         * byte bit 4 by the wrapper. */
        #if (BLE_HOST_PRESENT)
        bt_stack_test_ble_non_sig_rx(params->channel, params->phy, mod_idx,
                                   params->infinite_rx_mode);
        #endif
    }
    CLOGD("atcmd_ble_nonsignal_rx_handler,sta:0x%x,c:%d,phy:%d,mod_idx:%d,rx_mode:%d",status, params->channel, params->phy, mod_idx, params->infinite_rx_mode);
}

uint8_t atcmd_ble_nonsignal_end_send(void)
{

    #if defined(MFG_RF_TEST)
    phy_config_temp_sense_timer(30000000);
    #endif
    return atcmd_bt_send(BT_AT_TEST_BLE_NONSIGNAL_END, NULL, 0);
}

void atcmd_ble_nonsignal_end_handler(void)
{
    /* HCI LE Test End (0x201F), parameterless. */
    #if (BLE_HOST_PRESENT)
    bt_stack_test_ble_non_sig_end();
    #endif
    CLOGD("atcmd_ble_nonsignal_end_handler");
}

uint8_t atcmd_hble_adv_start_send(uint8_t modes)
{

    return atcmd_bt_send(BT_AT_HOST_BLE_ADV_START, &modes, sizeof(uint8_t));

}

void atcmd_hble_adv_start_handler(uint8_t modes)
{
    CLOGD("atcmd_hble_adv_start_handler,modes:%d",modes);

#if (BLE_HOST_PRESENT)
    app_ble_adv_start(GAP_ADV_ID_0, modes);
#endif

}

/// user
uint8_t atcmd_hble_adv_stop_send(void)
{
    return atcmd_bt_send(BT_AT_HOST_BLE_ADV_STOP, NULL, 0);
}

void atcmd_hble_adv_stop_handler(void)
{
    CLOGD("atcmd_hble_adv_stop_handler");

#if (BLE_HOST_PRESENT)
    app_ble_adv_stop(GAP_ADV_ID_0);
#endif
}

#endif

/// user  (BT open/close — classic BT command, must stay compiled in both_single)
uint8_t atcmd_hbt_open_send(uint8_t modes)
{
#if (BLE_HOST_PRESENT)
        app_bt_open(modes);
#endif
}
uint8_t atcmd_hbt_close_send(uint8_t modes)
{
#if (BLE_HOST_PRESENT)
        app_bt_close(modes);
#endif
}

#if BT_MUSIC_SOURCE_SEND_DUMMY
uint8_t atcmd_bt_music_dummy_start_send(void)
{
    return atcmd_bt_send(BT_AT_HOST_BT_MUSIC_DUMMY_START, NULL, 0);
}

uint8_t atcmd_bt_music_dummy_stop_send(void)
{
    return atcmd_bt_send(BT_AT_HOST_BT_MUSIC_DUMMY_STOP, NULL, 0);
}

void atcmd_bt_music_dummy_start_handler(void)
{
    if(!bt_music_dummy_start_current())
    {
        CLOGE("atcmd bt music dummy start failed");
    }
}

void atcmd_bt_music_dummy_stop_handler(void)
{
    bt_music_dummy_stop();
}
#endif

#if BT_HFP_CALL_SOURCE_DUMMY
uint8_t atcmd_bt_hfp_dummy_ring_send(void)
{
    return atcmd_bt_send(BT_AT_HOST_BT_HFP_DUMMY_RING, NULL, 0);
}

uint8_t atcmd_bt_hfp_dummy_answer_send(void)
{
    return atcmd_bt_send(BT_AT_HOST_BT_HFP_DUMMY_ANSWER, NULL, 0);
}

uint8_t atcmd_bt_hfp_dummy_hangup_send(void)
{
    return atcmd_bt_send(BT_AT_HOST_BT_HFP_DUMMY_HANGUP, NULL, 0);
}

void atcmd_bt_hfp_dummy_ring_handler(void)
{
    if(!bt_hfp_dummy_ring_current())
    {
        CLOGE("atcmd bt hfp dummy ring failed");
    }
}

void atcmd_bt_hfp_dummy_answer_handler(void)
{
    if(!bt_hfp_dummy_answer_current())
    {
        CLOGE("atcmd bt hfp dummy answer failed");
    }
}

void atcmd_bt_hfp_dummy_hangup_handler(void)
{
    if(!bt_hfp_dummy_hangup_current())
    {
        CLOGE("atcmd bt hfp dummy hangup failed");
    }
}
#endif

#if BT_STACK_PRESENT && BT_CALL_PRESENT
static uint8_t atcmd_bt_hfp_value_send(uint16_t at_id, bt_at_hfp_value_t *params)
{
    return atcmd_bt_send(at_id, params, sizeof(*params));
}

uint8_t atcmd_bt_hfp_call_in_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_CALL_IN, params);
}

uint8_t atcmd_bt_hfp_call_start_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_CALL_START, params);
}

uint8_t atcmd_bt_hfp_call_end_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_CALL_END, params);
}

uint8_t atcmd_bt_hfp_sco_send(bt_at_hfp_sco_t *params)
{
    return atcmd_bt_send(BT_AT_HOST_BT_HFP_SCO, params, sizeof(*params));
}

uint8_t atcmd_bt_hfp_codec_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_CODEC, params);
}

uint8_t atcmd_bt_hfp_dtmf_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_DTMF, params);
}

uint8_t atcmd_bt_hfp_vr_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_VR, params);
}

uint8_t atcmd_bt_hfp_chld_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_CHLD, params);
}

uint8_t atcmd_bt_hfp_nrec_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_NREC, params);
}

uint8_t atcmd_bt_hfp_volume_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_VOLUME, params);
}

uint8_t atcmd_bt_hfp_volume_up_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_VOLUME_UP, params);
}

uint8_t atcmd_bt_hfp_volume_down_send(bt_at_hfp_value_t *params)
{
    return atcmd_bt_hfp_value_send(BT_AT_HOST_BT_HFP_VOLUME_DOWN, params);
}

uint8_t atcmd_bt_hfp_ring_send(uint8_t enable)
{
    bt_stack_hfp_local_ring(enable);
    return 0;
}

static void atcmd_bt_hfp_call_in_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPCALLIN:c:%u idx:%u", params->conidx, params->value);
    app_hfp_call_incomming(params->conidx, params->value);
}

static void atcmd_bt_hfp_call_start_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPCALLSTART:c:%u idx:%u", params->conidx, params->value);
#if (BT_STACK_CLASSIC_ROLE == BT_STACK_CLASSIC_SINK)
    bt_stack_hfp_local_ring(0);
    app_bt_set_asic_cvsd_en(BT_USE_ASIC_CVSD);
    app_hfp_call_accept(params->conidx, params->value, 1);
#else
    app_hfp_call_start(params->conidx, params->value);
#endif
}

static void atcmd_bt_hfp_call_end_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPCALLEND:c:%u idx:%u", params->conidx, params->value);
    bt_stack_hfp_local_ring(0);
    app_hfp_call_end(params->conidx, params->value);
}

static void atcmd_bt_hfp_sco_handler(bt_at_hfp_sco_t *params)
{
    CLOGI("BTHFPSCO:c:%u en:%u v:%u", params->conidx, params->enable, params->value);

    if(params->enable)
    {
        app_hfp_set_codec_type(params->conidx, params->value);
        if(!bt_stack_hfp_call_add_audio(params->conidx, params->value))
        {
            CLOGE("BTHFPSCO:add fail c:%u", params->conidx);
        }
    }
    else
    {
        if(!bt_stack_hfp_call_remove_audio(params->conidx, params->value))
        {
            CLOGE("BTHFPSCO:rm fail c:%u", params->conidx);
        }
    }
}

static void atcmd_bt_hfp_codec_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPCODEC:c:%u codec:%u", params->conidx, params->value);
    app_hfp_set_codec_type(params->conidx, params->value);
}

static void atcmd_bt_hfp_dtmf_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPDTMF:c:%u code:%u", params->conidx, params->value);
    app_hfp_send_dtmf(params->conidx, params->value);
}

static void atcmd_bt_hfp_vr_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPVR:c:%u vr:%u", params->conidx, params->value);
    app_hfp_set_bvra(params->conidx, params->value ? BT_HF_VR_START : BT_HF_VR_STOP);
}

static void atcmd_bt_hfp_chld_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPCHLD:c:%u chld:%u", params->conidx, params->value);
    app_hfp_set_chld(params->conidx, params->value);
}

static void atcmd_bt_hfp_nrec_handler(bt_at_hfp_value_t *params)
{
    CLOGI("BTHFPNREC:c:%u nrec:%u", params->conidx, params->value);
    app_hfp_set_nrec(params->conidx, params->value);
}

static void atcmd_bt_hfp_volume_set(uint8_t conidx, uint8_t volume)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    stack_env->bt_call_volume = volume;
    CLOGI("BTHFPVOL:c:%u vol:%u", conidx, volume);
    bt_stack_hfp_volume_apply(conidx, volume);
    app_hfp_set_speaker_gain(conidx, volume);
}

static void atcmd_bt_hfp_volume_handler(bt_at_hfp_value_t *params)
{
    atcmd_bt_hfp_volume_set(params->conidx, params->value);
}

static void atcmd_bt_hfp_volume_up_handler(bt_at_hfp_value_t *params)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t volume = stack_env->bt_call_volume;

    if(volume < 15)
    {
        volume++;
    }
    atcmd_bt_hfp_volume_set(params->conidx, volume);
}

static void atcmd_bt_hfp_volume_down_handler(bt_at_hfp_value_t *params)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t volume = stack_env->bt_call_volume;

    if(volume > 0)
    {
        volume--;
    }
    atcmd_bt_hfp_volume_set(params->conidx, volume);
}
#endif

#if BT_STACK_PRESENT && BT_MUSIC_PRESENT
static uint8_t atcmd_bt_avrcp_value_send(uint16_t at_id, bt_at_avrcp_value_t *params)
{
    return atcmd_bt_send(at_id, params, sizeof(*params));
}

uint8_t atcmd_bt_avdtp_flow_ctrl_send(uint8_t conidx, uint8_t hold)
{
    uint8_t params[2] = {conidx, hold};
    return atcmd_bt_send(BT_AT_HOST_BT_AVDTP_FLOW_CTRL, params, sizeof(params));
}

static void atcmd_bt_avdtp_flow_ctrl_handler(uint8_t conidx, uint8_t hold)
{
    /* DONE reports the software RX gate update, not peer/air-interface state. */
    char line[80];
    uint8_t success = (hold <= 1) && (bt_stack_if_get_env()->bt_open == BT_STATE_OPENED)
                   && avdtp_rx_hold_set(conidx, hold);

    snprintf(line, sizeof(line), "+BTAVDTPFLOWCTRL:DONE,%u,%u,%u\r\n",
             conidx, hold, success ? 0 : 1);
    shell_output_fmt_string(line);
}

uint8_t atcmd_bt_avrcp_cap_send(uint8_t conidx)
{
    return atcmd_bt_send(BT_AT_HOST_BT_AVRCP_CAP, &conidx, sizeof(conidx));
}

uint8_t atcmd_bt_avrcp_volume_send(bt_at_avrcp_value_t *params)
{
    return atcmd_bt_avrcp_value_send(BT_AT_HOST_BT_AVRCP_VOLUME, params);
}

uint8_t atcmd_bt_avrcp_local_volume_send(bt_at_avrcp_value_t *params)
{
    return atcmd_bt_avrcp_value_send(BT_AT_HOST_BT_AVRCP_LOCAL_VOLUME, params);
}

uint8_t atcmd_bt_avrcp_key_send(bt_at_avrcp_key_t *params)
{
    return atcmd_bt_send(BT_AT_HOST_BT_AVRCP_KEY, params, sizeof(*params));
}

uint8_t atcmd_bt_avrcp_notify_send(bt_at_avrcp_value_t *params)
{
    return atcmd_bt_avrcp_value_send(BT_AT_HOST_BT_AVRCP_NOTIFY, params);
}

uint8_t atcmd_bt_avrcp_play_status_send(bt_at_avrcp_value_t *params)
{
    return atcmd_bt_avrcp_value_send(BT_AT_HOST_BT_AVRCP_PLAY_STATUS, params);
}

uint8_t atcmd_bt_avrcp_meta_send(bt_at_avrcp_value_t *params)
{
    return atcmd_bt_avrcp_value_send(BT_AT_HOST_BT_AVRCP_META, params);
}

static void atcmd_bt_avrcp_cap_handler(uint8_t conidx)
{
    uint16_t version = 0;
    uint16_t features = 0;
    uint16_t status;
    uint8_t absolute_volume_support = BT_AVRCP_ABSOLUTE_VOLUME_UNKNOWN;
    uint8_t volume = 0;

    status = app_avrcp_get_peer_capability(conidx, &version, &features,
                                           &absolute_volume_support, &volume);
    CLOGI("BTAVRCPCAP:conidx=%u,status=0x%x,version=0x%04x,features=0x%04x,abs_vol=%u,volume=%u",
          conidx, status, version, features, absolute_volume_support, volume);
}

static void atcmd_bt_avrcp_volume_handler(bt_at_avrcp_value_t *params)
{
    app_avrcp_set_absolute_volume(params->conidx, params->value);
}

static void atcmd_bt_avrcp_local_volume_handler(bt_at_avrcp_value_t *params)
{
    bt_stack_avrcp_local_volume_set(params->conidx, params->value);
}

static void atcmd_bt_avrcp_key_handler(bt_at_avrcp_key_t *params)
{
    app_avrcp_press_req(params->conidx, params->key_type, params->key_id, params->key_value);
}

static void atcmd_bt_avrcp_notify_handler(bt_at_avrcp_value_t *params)
{
    app_avrcp_notify_req(params->conidx, params->value);
}

static void atcmd_bt_avrcp_play_status_handler(bt_at_avrcp_value_t *params)
{
    app_avrcp_play_status_set(params->conidx, params->value);
}

static void atcmd_bt_avrcp_meta_handler(bt_at_avrcp_value_t *params)
{
    app_avrcp_meta_req(params->conidx, params->value);
}
#endif

#if (1) //(BT_EMB_PRESENT)
uint8_t atcmd_bt_scan_send(uint8_t enable)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BT_SCAN, &enable, sizeof(uint8_t));
}

uint8_t atcmd_bt_scan_handler(uint8_t enable)
{
    CLOGD("atcmd_bt_scan_handler,enable:%d",enable);
    uint8_t status = CO_ERROR_NO_ERROR;
    ble_test_scan_en_cmd_t scan;

    #if (BT_STACK_PRESENT)
    app_bt_scan(enable);
    //bt_classic_scan_enable(enable);
    #else
    CLOGD("Not support");
    #endif

    return status;
}

uint8_t atcmd_bt_inquiry_send(bt_inq_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BT_INQUIRY, params, sizeof(bt_inq_t));
}

uint8_t atcmd_bt_inquiry_handler(bt_inq_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
#if (BT_STACK_PRESENT)
    app_bt_inq_start_ex(GAPM_DISC_TYPE_GEN_DISC, params->nb_rsp, params->inq_len);
#endif

    return status;
}

uint8_t atcmd_bt_conn_send(bt_conn_t *params)
{
    return atcmd_bt_send(BT_AT_CONTROLLER_BT_CONN, params, sizeof(bt_conn_t));
}

uint8_t atcmd_bt_conn_handler(bt_conn_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;

    gap_bdaddr_t addr;

    memcpy(addr.addr, params->bd_addr.addr, BD_ADDR_LEN);

    addr.addr_type = 0;
#if (BT_STACK_PRESENT)
    app_bt_conn(addr, params->pkt_type, params->clk_off, params->page_scan_rep_mode);
#endif

    return status;
}


uint8_t atcmd_bt_disconn_send(bt_disconn_t *params)
{

    return atcmd_bt_send(BT_AT_CONTROLLER_BT_DISCONN, params, sizeof(bt_disconn_t));
}

uint8_t atcmd_bt_disconn_handler(bt_disconn_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_disconnect(params->remote_addr.addr);
    #endif
    return status;
}

uint8_t atcmd_bt_non_signal_tx_send(bt_non_signal_tx_t *params)
{

    #if defined(MFG_RF_TEST)
    bt_apply_power_for_chan_nonsignal(1, params->tx_ch);
    phy_config_temp_sense_timer(2000000);
    #endif

    return atcmd_bt_send(BT_AT_TEST_BT_NONSIGNAL_TX, params, sizeof(bt_non_signal_tx_t));
}


uint8_t atcmd_bt_non_signal_tx_handler(bt_non_signal_tx_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_non_sig_tx(params->pkt_type, params->pkt_len, params->pkt_per,
                           params->pattern, params->tx_ch, params->tx_power,
                           params->tx_value);
    #endif
    return status;
}

uint8_t atcmd_bt_non_signal_rx_send(bt_non_signal_rx_t *params)
{
    return atcmd_bt_send(BT_AT_TEST_BT_NONSIGNAL_RX, params, sizeof(bt_non_signal_rx_t));
}


uint8_t atcmd_bt_non_signal_rx_handler(bt_non_signal_rx_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_non_sig_rx(params->peer_bd_addr.addr, params->pkt_type,
                           params->rx_ch, params->infinite_mode);
    #endif
    return status;
}


uint8_t atcmd_bt_non_signal_disable_send(void)
{
    #if defined(MFG_RF_TEST)
    phy_config_temp_sense_timer(30000000);
    #endif
    return atcmd_bt_send(BT_AT_TEST_BT_NONSIGNAL_DIS, NULL, 0);
}


uint8_t atcmd_bt_non_signal_disable_handler()
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_non_sig_disable();
    #endif
    return status;
}


uint8_t atcmd_bt_non_signal_rx_get_data_send(void)
{
    return atcmd_bt_send(BT_AT_TEST_BT_NONSIGNAL_RX_GET_DATA, NULL, 0);
}


uint8_t atcmd_bt_non_signal_rx_get_data_handler()
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_non_sig_rx_get_data();
    #endif
    return status;
}

uint8_t atcmd_bt_dutmode_send(uint8_t enable)
{

    return atcmd_bt_send(BT_AT_TEST_BT_DUT_MODE, &enable, sizeof(uint8_t));
}

uint32_t atcmd_bt_dutmode_handler(uint8_t enable)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    CLOGD("atcmd_bt_dutmode_handler,enable:%d",enable);
    /* HCI Enable DUT Mode (0x1803) is parameterless and enable-only; the enable
     * flag is not forwarded (no standard disable opcode exists). */
    #if (BT_STACK_PRESENT)
    bt_stack_test_dut_mode_enable();
    #endif
    return status;
}
#endif

uint8_t atcmd_rf_test_tone_start_send(uint16_t channel, uint8_t power)
{

    rf_test_tone_start_cmd_t rf_params;
    rf_params.channel = channel;
    rf_params.power = power;


    BT_CTRL_SET(BT_AT_RF_TEST_TONE_START_CMD, &rf_params,
                sizeof(rf_test_tone_start_cmd_t));
}

uint32_t atcmd_rf_test_tone_start_handler(rf_test_tone_start_cmd_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    CLOGD("atcmd_rf_test_tone_start_handler, channel:%d, power:%d", params->channel, params->power);

    #if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    rf_start_test_tone(params->channel, params->power);
    #endif

    return status;
}

uint8_t atcmd_rf_test_tone_stop_send(void)
{
    BT_CTRL_SET(BT_AT_RF_TEST_TONE_STOP_CMD, NULL, 0);
}

uint32_t atcmd_rf_test_tone_stop_handler()
{
    uint8_t status = CO_ERROR_NO_ERROR;
    CLOGD("atcmd_rf_test_tone_stop_handler");

    #if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    rf_stop_test_tone();
    #endif

    return status;
}


uint8_t atcmd_rf_set_tx_power_send(uint8_t power)
{

    rf_set_tx_power_cmd_t rf_power_params;
    rf_power_params.power = power;

    BT_CTRL_SET(BT_AT_BT_SET_TX_POWER_CMD, &rf_power_params,
                sizeof(rf_set_tx_power_cmd_t));
}

uint8_t atcmd_set_bt_testmode_send(uint8_t mode)
{
    return atcmd_bt_send(BT_AT_BT_SET_TESTMODE_CMD, &mode, sizeof(uint8_t));
}

uint32_t atcmd_set_bt_testmode_handler(bt_set_testmode_cmd_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    CLOGD("atcmd_set_bt_testmode_handler,enable:%d",params->enable);

    bt_stack_test_mode_set(params->enable);

    return status;
}


uint8_t atcmd_bt_set_name_send(const char *name)
{
    bt_set_name_cmd_t set_name_params;
    uint32_t len;

    len = strlen(name);
    memset(&set_name_params, 0, sizeof(set_name_params));
    set_name_params.name_len = (uint8_t)len;
    memcpy(set_name_params.name, name, len);

    return atcmd_bt_send(BT_AT_BT_SET_NAME_CMD, &set_name_params,
                         sizeof(bt_set_name_cmd_t));
}

uint32_t atcmd_bt_set_name_handler(bt_set_name_cmd_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_set_name((const uint8_t *)params->name, params->name_len);
    #endif
    return status;
}

uint32_t atcmd_rf_set_tx_power_handler(rf_set_tx_power_cmd_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    CLOGD("atcmd_rf_set_tx_power_handler, power:%d", params->power);

    #if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    rf_set_tx_power(params->power);
    #endif

    return status;
}

uint8_t atcmd_bt_set_bd_addr(uint8_t *bd_addr)
{

    bt_set_bd_addr_cmd_t bt_set_bd_addr_params;
    memcpy(&bt_set_bd_addr_params.bd_addr, bd_addr, BD_ADDR_LEN);

    return atcmd_bt_send(BT_AT_BT_SET_BD_ADDR_CMD, &bt_set_bd_addr_params, sizeof(bt_set_bd_addr_cmd_t));

}

uint32_t atcmd_bt_set_bd_addr_handler(bt_set_bd_addr_cmd_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    bt_stack_test_set_bd_addr(params->bd_addr.addr);
    return status;
}

uint8_t atcmd_bt_hci_mode_send()
{
    return atcmd_bt_send(BT_AT_BT_HCI_TEST_CMD, NULL, 0);
}

extern void* lsip_eif_get(uint8_t idx);
uint32_t atcmd_bt_hci_mode_handler()
{
    uint8_t status = CO_ERROR_NO_ERROR;
    CLOGD("atcmd_bt_hci_mode_handler");

    // deinit shell
    #ifndef CFG_AMP_IPC
    // uart init
    CLOG_FLUSH();
    logInit(1, 115200);
    uart_init();

    // hci init
    extern void h4tl_init(uint8_t tl_itf, void* eif);
    h4tl_init(0, lsip_eif_get(0));
    #endif
    return status;
}

uint8_t atcmd_bt_set_event_filter_send(uint8_t filter_type, uint8_t filter_con_type, uint8_t *con)
{
    bt_set_evt_filter_cmd_t set_evt_filter_params;
    set_evt_filter_params.filter_type = filter_type;
    set_evt_filter_params.filter_con_type = filter_con_type;
    memcpy(set_evt_filter_params.con, con, 7);

    return atcmd_bt_send(BT_AT_BT_SET_EVT_FILTER_CMD, &set_evt_filter_params, sizeof(bt_set_evt_filter_cmd_t));

}

uint8_t atcmd_bt_set_event_filter_handler(bt_set_evt_filter_cmd_t *params)
{
    uint8_t status = CO_ERROR_NO_ERROR;
    #if (BT_STACK_PRESENT)
    bt_stack_test_set_event_filter(params->filter_type, params->filter_con_type,
                                 params->con);
    #endif
    return status;
}

#ifndef MFG_RAM_TEST
void bt_at_cmd_msg_handle(bt_at_cmd_t* msg)
{
    bt_at_cmd_t *at_cmd = msg;

    CLOGD("bt_at_cmd_msg_handle,id:0x%x\n", at_cmd->at_id);
    if(at_cmd)
    {
        switch(at_cmd->at_id)
        {
#if BT_CFG_LOCAL_HOST && BT_STACK_NVDS_SUPPORT
            case BT_AT_HOST_PAIRED_LIST:
            {
                if(at_cmd->data_len == sizeof(atcmd_pair_req_t))
                {
                    atcmd_paired_list_handler((const atcmd_pair_req_t *)at_cmd->data);
                }
            }break;
#endif
#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) //(BLE_EMB_PRESENT)

            /// controller
            case BT_AT_COMMON_BLE_INIT :
            {
                atcmd_ble_init_handler(at_cmd->data[0]);
            }break;
            case BT_AT_COMMON_BLE_NAME:
            {
                atcmd_ble_name_handler(at_cmd->data);
            }break;
            case BT_AT_CONTROLLER_BLE_SCAN_PARAM:
            {
                ble_scan_params_t *params = (ble_scan_params_t *)at_cmd->data;
                atcmd_ble_scan_param_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_SCAN:
            {
                ble_scan_t *params = (ble_scan_t *)at_cmd->data;
                atcmd_ble_scan_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_SCAN_RSP_DATA:
            {
                ble_scan_rspdata_t *params = (ble_scan_rspdata_t *)at_cmd->data;
                atcmd_ble_scan_rsp_data_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_ADV_PARAM:
            {
                ble_adv_param_t *params = (ble_adv_param_t *)at_cmd->data;
                atcmd_ble_adv_param_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_ADV_DATA:
            {
                ble_adv_data_t *params = (ble_adv_data_t *)at_cmd->data;
                atcmd_ble_adv_data_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_ADV_START:
            {
                ble_adv_en_t *params = (ble_adv_en_t *)at_cmd->data;
                atcmd_ble_adv_start_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_ADV_STOP:
            {
                ble_adv_en_t *params = (ble_adv_en_t *)at_cmd->data;
                atcmd_ble_adv_stop_handler(params);
            }
            break;
            case BT_AT_CONTROLLER_BLE_CONN:
            {
                ble_conn_t *params = (ble_conn_t *)at_cmd->data;
                atcmd_ble_conn_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_CONN_UPDATE:
            {
                ble_conn_update_t *params = (ble_conn_update_t *)at_cmd->data;
                atcmd_ble_conn_update_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_DISCONN:
            {
                ble_disconn_t *params = (ble_disconn_t *)at_cmd->data;
                atcmd_ble_disconn_handler(params);
            }break;
            case BT_AT_CONTROLLER_BLE_DATA_LEN:
            {
                ble_data_len_t *params = (ble_data_len_t *)at_cmd->data;
                atcmd_ble_data_len_handler(params);
            }break;
            case BT_AT_TEST_BLE_NONSIGNAL_TX:
            {
                ble_test_params_t *params = (ble_test_params_t *)at_cmd->data;
                atcmd_ble_nonsignal_tx_handler(params);
            }break;
            case BT_AT_TEST_BLE_NONSIGNAL_RX:
            {
                ble_test_params_t *params = (ble_test_params_t *)at_cmd->data;
                atcmd_ble_nonsignal_rx_handler(params);
            }break;
            case BT_AT_TEST_BLE_NONSIGNAL_END:
            {
                atcmd_ble_nonsignal_end_handler();
            }break;
            /// host
            case BT_AT_HOST_BLE_ADV_START:
            {
                atcmd_hble_adv_start_handler(at_cmd->data[0]);
            }break;
            case BT_AT_HOST_BLE_ADV_STOP:
            {
                atcmd_hble_adv_stop_handler();
            }break;
            case BT_AT_HOST_BLE_SEC_PARAM:
            {
                ble_sec_param_t *params = (ble_sec_param_t *)at_cmd->data;
                atcmd_ble_sec_param_handler(params);
            }break;
            case BT_AT_HOST_BLE_ENC:
            {
                ble_enc_t *params = (ble_enc_t *)at_cmd->data;
                atcmd_ble_enc_handler(params);
            }break;
            case BT_AT_HOST_BLE_KEY_REPLY:
            {
                ble_key_reply_t *params = (ble_key_reply_t *)at_cmd->data;
                atcmd_ble_key_reply_handler(params);
            }break;
#endif // (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE)

#if BT_MUSIC_SOURCE_SEND_DUMMY
            case BT_AT_HOST_BT_MUSIC_DUMMY_START:
            {
                atcmd_bt_music_dummy_start_handler();
            }break;
            case BT_AT_HOST_BT_MUSIC_DUMMY_STOP:
            {
                atcmd_bt_music_dummy_stop_handler();
            }break;
#endif
#if BT_HFP_CALL_SOURCE_DUMMY
            case BT_AT_HOST_BT_HFP_DUMMY_RING:
            {
                atcmd_bt_hfp_dummy_ring_handler();
            }break;
            case BT_AT_HOST_BT_HFP_DUMMY_ANSWER:
            {
                atcmd_bt_hfp_dummy_answer_handler();
            }break;
            case BT_AT_HOST_BT_HFP_DUMMY_HANGUP:
            {
                atcmd_bt_hfp_dummy_hangup_handler();
            }break;
#endif
#if BT_STACK_PRESENT && BT_MUSIC_PRESENT
            case BT_AT_HOST_BT_AVRCP_CAP:
            {
                atcmd_bt_avrcp_cap_handler(at_cmd->data[0]);
            }break;
            case BT_AT_HOST_BT_AVDTP_FLOW_CTRL:
            {
                if(at_cmd->data_len == 2)
                {
                    atcmd_bt_avdtp_flow_ctrl_handler(at_cmd->data[0], at_cmd->data[1]);
                }
            }break;
            case BT_AT_HOST_BT_AVRCP_VOLUME:
            {
                atcmd_bt_avrcp_volume_handler((bt_at_avrcp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_AVRCP_LOCAL_VOLUME:
            {
                atcmd_bt_avrcp_local_volume_handler((bt_at_avrcp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_AVRCP_KEY:
            {
                atcmd_bt_avrcp_key_handler((bt_at_avrcp_key_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_AVRCP_NOTIFY:
            {
                atcmd_bt_avrcp_notify_handler((bt_at_avrcp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_AVRCP_PLAY_STATUS:
            {
                atcmd_bt_avrcp_play_status_handler((bt_at_avrcp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_AVRCP_META:
            {
                atcmd_bt_avrcp_meta_handler((bt_at_avrcp_value_t *)at_cmd->data);
            }break;
#endif
#if BT_STACK_PRESENT && BT_CALL_PRESENT
            case BT_AT_HOST_BT_HFP_CALL_IN:
            {
                atcmd_bt_hfp_call_in_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_CALL_START:
            {
                atcmd_bt_hfp_call_start_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_CALL_END:
            {
                atcmd_bt_hfp_call_end_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_SCO:
            {
                atcmd_bt_hfp_sco_handler((bt_at_hfp_sco_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_CODEC:
            {
                atcmd_bt_hfp_codec_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_DTMF:
            {
                atcmd_bt_hfp_dtmf_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_VR:
            {
                atcmd_bt_hfp_vr_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_CHLD:
            {
                atcmd_bt_hfp_chld_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_NREC:
            {
                atcmd_bt_hfp_nrec_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_VOLUME:
            {
                atcmd_bt_hfp_volume_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_VOLUME_UP:
            {
                atcmd_bt_hfp_volume_up_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
            case BT_AT_HOST_BT_HFP_VOLUME_DOWN:
            {
                atcmd_bt_hfp_volume_down_handler((bt_at_hfp_value_t *)at_cmd->data);
            }break;
#endif
            //#endif

            //#if (BT_EMB_PRESENT)
            case BT_AT_CONTROLLER_BT_INQUIRY:
            {
                bt_inq_t *params = (bt_inq_t *)at_cmd->data;
                atcmd_bt_inquiry_handler(params);
            }break;
            case BT_AT_CONTROLLER_BT_SCAN:
            {
                atcmd_bt_scan_handler(at_cmd->data[0]);
            }break;
            case BT_AT_CONTROLLER_BT_CONN:
            {
                bt_conn_t *params = (bt_conn_t *)at_cmd->data;
                atcmd_bt_conn_handler(params);
            }break;
            case BT_AT_CONTROLLER_BT_DISCONN:
            {
                bt_disconn_t *params = (bt_disconn_t *)at_cmd->data;
                atcmd_bt_disconn_handler(params);
            }break;
            case BT_AT_TEST_BT_DUT_MODE:
            {
                atcmd_bt_dutmode_handler(at_cmd->data[0]);
            }break;
            case BT_AT_TEST_BT_NONSIGNAL_TX:
            {
                bt_non_signal_tx_t *params = (bt_non_signal_tx_t *)at_cmd->data;
                atcmd_bt_non_signal_tx_handler(params);
            }break;
            case BT_AT_TEST_BT_NONSIGNAL_RX:
            {
                bt_non_signal_rx_t *params = (bt_non_signal_rx_t *)at_cmd->data;
                atcmd_bt_non_signal_rx_handler(params);
            }break;
            case BT_AT_TEST_BT_NONSIGNAL_DIS:
            {
                atcmd_bt_non_signal_disable_handler();
            }break;
            case BT_AT_TEST_BT_NONSIGNAL_RX_GET_DATA:
            {
                atcmd_bt_non_signal_rx_get_data_handler();
            }break;
            case BT_AT_BT_SET_EVT_FILTER_CMD:
            {
                bt_set_evt_filter_cmd_t *params = (bt_set_evt_filter_cmd_t *)at_cmd->data;
                atcmd_bt_set_event_filter_handler(params);
            }break;
            //#endif
            // test tone
            case BT_AT_RF_TEST_TONE_START_CMD:
            {
                rf_test_tone_start_cmd_t *params = (rf_test_tone_start_cmd_t *)at_cmd->data;
                atcmd_rf_test_tone_start_handler(params);
            }break;
            case BT_AT_RF_TEST_TONE_STOP_CMD:
            {
                atcmd_rf_test_tone_stop_handler();
            }break;
            case BT_AT_BT_HCI_TEST_CMD:
            {
#if defined(CONFIG_ARCS_HAL_AT_CMD_BT_HCI_MODE) && (CONFIG_ARCS_HAL_AT_CMD_BT_HCI_MODE)
                atcmd_bt_hci_mode_handler();
#else
                CLOGD("BT HCI test mode disabled by Kconfig");
#endif
            }break;
            case BT_AT_BT_SET_TX_POWER_CMD:
            {
                rf_set_tx_power_cmd_t *params = (rf_set_tx_power_cmd_t *)at_cmd->data;
                atcmd_rf_set_tx_power_handler(params);
            }break;

            case BT_AT_BT_SET_TESTMODE_CMD:
            {
                bt_set_testmode_cmd_t *params = (bt_set_testmode_cmd_t *)at_cmd->data;
                atcmd_set_bt_testmode_handler(params);
            }break;

            case BT_AT_BT_SET_BD_ADDR_CMD:
            {
                bt_set_bd_addr_cmd_t *params = (bt_set_bd_addr_cmd_t *)at_cmd->data;
                atcmd_bt_set_bd_addr_handler(params);
            }break;
            case BT_AT_BT_SET_NAME_CMD:
            {
                bt_set_name_cmd_t *params = (bt_set_name_cmd_t *)at_cmd->data;
                atcmd_bt_set_name_handler(params);
            }break;

            default:
            {
                CLOGD("bt at cm if err,id:%d", at_cmd->at_id);
            }break;
        }
    }
    else
    {
        CLOGD("bt at cm if err,cmd:%x", at_cmd);
    }
}
#else

void bt_at_cmd_msg_handle(bt_at_cmd_t* msg)
{
    bt_at_cmd_t *at_cmd = msg;

    CLOGD("bt_at_cmd_msg_handle,id:0x%x\n", at_cmd->at_id);
    if(at_cmd)
    {
        switch(at_cmd->at_id)
        {
            case BT_AT_TEST_BLE_NONSIGNAL_TX:
            {
                ble_test_params_t *params = (ble_test_params_t *)at_cmd->data;
                atcmd_ble_nonsignal_tx_handler(params);
            }break;
            case BT_AT_TEST_BLE_NONSIGNAL_RX:
            {
                ble_test_params_t *params = (ble_test_params_t *)at_cmd->data;
                atcmd_ble_nonsignal_rx_handler(params);
            }break;
            case BT_AT_TEST_BLE_NONSIGNAL_END:
            {
                atcmd_ble_nonsignal_end_handler();
            }break;
            case BT_AT_BT_SET_TX_POWER_CMD:
            {
                rf_set_tx_power_cmd_t *params = (rf_set_tx_power_cmd_t *)at_cmd->data;
                atcmd_rf_set_tx_power_handler(params);
            }break;

            case BT_AT_BT_SET_BD_ADDR_CMD:
            {
                bt_set_bd_addr_cmd_t *params = (bt_set_bd_addr_cmd_t *)at_cmd->data;
                atcmd_bt_set_bd_addr_handler(params);
            }break;

            default:
            {
                CLOGD("bt at cm if err,id:%d", at_cmd->at_id);
            }break;

        }
    }
    else
    {
        CLOGD("bt at cm if err,cmd:%x", at_cmd);
    }
}

#endif
