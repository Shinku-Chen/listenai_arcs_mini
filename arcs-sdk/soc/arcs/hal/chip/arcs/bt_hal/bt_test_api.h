/**
 ****************************************************************************************
 *
 * @file bt_test_api.h
 *
 * @brief Header file - BT/BLE TEST INTERFACE.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_TEST_API_H_
#define BT_TEST_API_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include <stdint.h>
#include <stdbool.h>

/*
 * DEFINES
 ****************************************************************************************
 */
/// Test mode flag: normal operation
#define BT_STACK_TEST_MODE_OFF      0
/// Test mode flag: AT test mode (e.g. BLE non-signaling RX); AT+BTOPEN blocks
/// BT scan/inquiry/connect and BLE scan/adv/connect while this is set
#define BT_STACK_TEST_MODE_ON       1

/*
 * ENUMERATIONS
 ****************************************************************************************
 */

/*
 * GLOBAL VARIABLE DECLARATIONS
 ****************************************************************************************
 */
void    bt_stack_test_mode_set(uint8_t mode);
uint8_t bt_stack_test_mode_get(void);
void bt_stack_test_set_name(const uint8_t *name, uint8_t name_len);
void bt_stack_test_set_bd_addr(const uint8_t *bd_addr);
void bt_stack_test_dut_mode_enable(void);
void bt_stack_test_disconnect(const uint8_t *bd_addr);
void bt_stack_test_set_event_filter(uint8_t filter_type, uint8_t filter_con_type, const uint8_t *con);
void bt_stack_test_non_sig_tx(uint8_t pkt_type, uint16_t pkt_len, uint8_t pkt_per,
                              uint8_t pattern, uint8_t tx_ch, uint8_t tx_power, uint8_t tx_value);
void bt_stack_test_non_sig_rx(const uint8_t *peer_bd_addr, uint8_t pkt_type,
                              uint8_t rx_ch, uint8_t infinite_mode);
void bt_stack_test_non_sig_disable(void);
void bt_stack_test_non_sig_rx_get_data(void);
void bt_stack_test_ble_non_sig_tx(uint8_t channel, uint8_t data_len, uint8_t payload, uint8_t phy);
void bt_stack_test_ble_non_sig_rx(uint8_t channel, uint8_t phy, uint8_t mod_idx, uint8_t infinite_rx_mode);
void bt_stack_test_ble_non_sig_end(void);
/// @} BT TEST
#endif // BT_TEST_API_H_
