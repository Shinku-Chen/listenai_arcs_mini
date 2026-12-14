/**
 ****************************************************************************************
 *
 * @file bt_ctrl_at.h
 *
 * @brief AT command definitions shared by the BT host core and the BT controller core.
 *
 * In an IPC build the atcmd module is compiled on the host (CP) core only, while the
 * controller (AP) core still has to decode the AT commands that btos_send_at_evt_api()
 * forwards to its BT task. This header therefore carries the minimum both cores need:
 * the AT identifier layout, the message wrapper, and the payload of every command that
 * is executed by the controller.
 *
 * Everything declared here must stay free of host side configuration macros
 * (BT_STACK_PRESENT, BT_MUSIC_PRESENT, BT_CALL_PRESENT ...) because the controller core
 * does not define them.
 *
 ****************************************************************************************
 */

#ifndef BT_CTRL_AT_H_
#define BT_CTRL_AT_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */

#include <stdint.h>

#include "ls_err.h"         /* ls_err_t */
#include "ls_bt_type.h"     /* struct out_bd_addr */

/*
 * DEFINES
 ****************************************************************************************
 */

#ifndef __ARRAY_EMPTY
#define __ARRAY_EMPTY
#endif

/**
 * Local name length carried by the AT interface, terminator included.
 *
 * Deliberately not BD_NAME_SIZE (248): the reply travels inside bt_ctrl_rsp_t,
 * which the code generator copies by value on every read, so the controller name
 * is clamped to something a shell line and an NVS slot can both hold.
 */
#define BT_AT_NAME_LEN              32

/// AT identifier layout: module id in the upper byte, command index in the lower one
#define BT_AT_FIRST(module)         ((uint16_t)((module) << 8))
#define BT_AT_CMD_ID(module, idx)   (BT_AT_FIRST((BT_AT_MODULE_ID_ ## module)) + idx)

/*
 * ENUMERATIONS
 ****************************************************************************************
 */

typedef enum
{
    BT_AT_MODULE_ID_IDLE = 0,
    BT_AT_MODULE_ID_COMMON,
    BT_AT_MODULE_ID_HOST,
    BT_AT_MODULE_ID_CONTROLLER,
    BT_AT_MODULE_ID_TEST,
}bt_at_module_id;

/**
 * TEST module AT commands.
 *
 * Every command in this module is executed by the controller, so the identifiers live
 * here rather than in atcmd_bt_if.h and are visible to both cores.
 */
enum bt_at_test_msg_id
{
    BT_AT_TEST_CMD                                              = BT_AT_CMD_ID(TEST, 0x00),
    BT_AT_TEST_BLE_NONSIGNAL_TX                                 = BT_AT_CMD_ID(TEST, 0x01),
    BT_AT_TEST_BLE_NONSIGNAL_RX                                 = BT_AT_CMD_ID(TEST, 0x02),
    BT_AT_TEST_BLE_NONSIGNAL_END                                = BT_AT_CMD_ID(TEST, 0x03),
    BT_AT_TEST_BT_DUT_MODE                                      = BT_AT_CMD_ID(TEST, 0x04),
    BT_AT_TEST_BT_NONSIGNAL_TX                                  = BT_AT_CMD_ID(TEST, 0x05),
    BT_AT_TEST_BT_NONSIGNAL_RX                                  = BT_AT_CMD_ID(TEST, 0x06),
    BT_AT_TEST_BT_NONSIGNAL_DIS                                 = BT_AT_CMD_ID(TEST, 0x07),
    BT_AT_TEST_BT_NONSIGNAL_RX_GET_DATA                         = BT_AT_CMD_ID(TEST, 0x08),
    /// RF TEST TONE CMD
    BT_AT_RF_TEST_TONE_START_CMD                                = BT_AT_CMD_ID(TEST, 0x09),
    BT_AT_RF_TEST_TONE_STOP_CMD                                 = BT_AT_CMD_ID(TEST, 0x10),
    /// BT HCI TEST MODE
    BT_AT_BT_HCI_TEST_CMD                                       = BT_AT_CMD_ID(TEST, 0x11),

    BT_AT_BT_SET_TX_POWER_CMD                                   = BT_AT_CMD_ID(TEST, 0x12),

    BT_AT_BT_SET_EVT_FILTER_CMD                                 = BT_AT_CMD_ID(TEST, 0x13),

    BT_AT_BT_SET_BD_ADDR_CMD                                    = BT_AT_CMD_ID(TEST, 0x14),

    BT_AT_BT_GET_BD_ADDR_CMD                                    = BT_AT_CMD_ID(TEST, 0x15),

    BT_AT_BT_RESET_CMD                                          = BT_AT_CMD_ID(TEST, 0x16),

    BT_AT_BT_SET_NAME_CMD                                       = BT_AT_CMD_ID(TEST, 0x17),

    BT_AT_BT_GET_NAME_CMD                                       = BT_AT_CMD_ID(TEST, 0x18),

    BT_AT_BT_SET_TESTMODE_CMD                                   = BT_AT_CMD_ID(TEST, 0x19),
};

/*
 * TYPE DEFINITIONS
 ****************************************************************************************
 */

/// Wrapper carried in the param[] area of a BT_OS_AT_SEND_EVT message
typedef struct bt_at_cmd
{
    uint16_t        at_id;
    uint16_t        data_len;
    uint8_t         data[__ARRAY_EMPTY];
}bt_at_cmd_t;

/// BT_AT_RF_TEST_TONE_START_CMD payload
typedef struct rf_test_tone_start_cmd
{
    uint16_t channel;
    uint8_t power;
}rf_test_tone_start_cmd_t;

/// BT_AT_BT_SET_TX_POWER_CMD payload
typedef struct rf_set_tx_power_cmd
{
    uint8_t power;
}rf_set_tx_power_cmd_t;

/// BT_AT_BT_SET_TX_POWER_CMD payload
typedef struct bt_set_testmode_cmd
{
    uint8_t enable;
}bt_set_testmode_cmd_t;

/// BT_AT_BT_SET_BD_ADDR_CMD payload
typedef struct bt_set_bd_addr_cmd
{
    struct out_bd_addr  bd_addr;
}bt_set_bd_addr_cmd_t;

/// BT_AT_BT_SET_NAME_CMD payload
typedef struct bt_set_name_cmd
{
    /// name length, terminator excluded
    uint8_t name_len;
    /// local name, always terminated
    char    name[BT_AT_NAME_LEN];
}bt_set_name_cmd_t;

/**
 ****************************************************************************************
 * Reply of bt_ctrl_get_api().
 *
 * Fixed size on purpose: the code generator copies an 'in' pointer without a companion
 * length back by value, so one struct covers every read without a second IPC message
 * type. Add a member to the union when a new read is needed, the interface itself does
 * not change.
 ****************************************************************************************
 */
typedef struct bt_ctrl_rsp
{
    /// echo of the requested command, lets the caller sanity check the reply
    uint16_t cmd_id;
    /// controller side result, 0 means success
    uint8_t  status;
    uint8_t  reserved;

    union
    {
        /// BT_AT_BT_GET_BD_ADDR_CMD: both local public addresses in one round trip
        struct
        {
            struct out_bd_addr bt;
            struct out_bd_addr ble;
        } bd_addr;

        /// BT_AT_BT_GET_NAME_CMD: local name held by the classic controller
        struct
        {
            uint8_t len;
            char    name[BT_AT_NAME_LEN];
        } name;

        uint8_t raw[BT_AT_NAME_LEN + 4];
    } u;
}bt_ctrl_rsp_t;

/*
 * CONTROLLER COMMAND ENTRY POINTS
 ****************************************************************************************
 */

/**
 ****************************************************************************************
 * BT_CTRL_SET() / BT_CTRL_GET() are how the host asks the controller to do something.
 *
 * Both entry points exist in every build, which is why no call site needs a build time
 * switch:
 *
 *   host core of a split build   the generated MRPC client marshals the call to the
 *                                controller core
 *   controller core of a split
 *   build, and any single core
 *   build                        bt_ipc_api.c implements them locally: set posts to the
 *                                local BT task, get reads the local controller
 *
 * So a set is always executed by bt_task_control_handle() on whichever core owns the
 * controller, and a get is always answered synchronously by whoever owns it.
 *
 * BT_CTRL_SET() expands to a return statement, so it is the last thing a send helper
 * does. BT_CTRL_GET() is an expression returning ls_err_t.
 ****************************************************************************************
 */
extern ls_err_t bt_ctrl_set_api(uint16_t cmd_id, uint8_t *param, uint32_t param_len);
extern ls_err_t bt_ctrl_get_api(uint16_t cmd_id, bt_ctrl_rsp_t *rsp);

#define BT_CTRL_SET(cmd_id, param, param_len)                                   \
        return bt_ctrl_set_api((cmd_id), (uint8_t *)(param), (param_len))

#define BT_CTRL_GET(cmd_id, rsp)            bt_ctrl_get_api((cmd_id), &(rsp))

#endif // BT_CTRL_AT_H_
