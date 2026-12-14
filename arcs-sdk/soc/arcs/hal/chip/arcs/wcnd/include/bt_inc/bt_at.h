/**
 ****************************************************************************************
 *
 * @file bt_at.h
 *
 * @brief BT/BLE test-mode helpers used by the AT command layer.
 *
 * These wrappers send the corresponding HCI commands to the controller via
 * hci_send_2_controller, so they work uniformly on single-core builds (command
 * dispatched locally) and on AMP/HCI_IPC builds (command forwarded to the
 * controller core). The AT handlers call only these interfaces and no longer
 * branch on BT_EMB_PRESENT / HCI_IPC themselves.
 *
 * Copyright (C) ListenAI 2026
 *
 ****************************************************************************************
 */

#ifndef BT_TEST_H_
#define BT_TEST_H_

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
/// BD address length
#define BT_TEST_BD_ADDR_LEN   6
/// Length of the Set Event Filter condition field
#define BT_TEST_EVT_FILTER_CON_LEN   7

/*
 * FUNCTION DECLARATIONS
 ****************************************************************************************
 */

/**
 ****************************************************************************************
 * @brief Enable Device Under Test mode (HCI 0x1803, parameterless, enable-only).
 ****************************************************************************************
 */
void app_bt_at_dut_mode_enable(void);

/**
 ****************************************************************************************
 * @brief Set the local public BD address (HCI 0xFCB2).
 * @param[in] bd_addr  6-byte BD address.
 ****************************************************************************************
 */
void app_bt_at_set_bd_addr(const uint8_t *bd_addr);

/**
 ****************************************************************************************
 * @brief Set the classic local name (HCI 0x0C13).
 * @param[in] name      local name, does not have to be terminated
 * @param[in] name_len  length of name in bytes
 ****************************************************************************************
 */
void app_bt_at_set_name(const uint8_t *name, uint8_t name_len);

/**
 ****************************************************************************************
 * @brief Disconnect an existing BT connection by peer BD address (HCI 0x0406).
 * @param[in] bd_addr  6-byte peer BD address.
 ****************************************************************************************
 */
void app_bt_at_disconnect(const uint8_t *bd_addr);

/**
 ****************************************************************************************
 * @brief Set an event filter (HCI 0x0C05).
 * @param[in] filter_type      Filter type.
 * @param[in] filter_con_type  Filter condition type.
 * @param[in] con              Condition bytes (BT_TEST_EVT_FILTER_CON_LEN).
 ****************************************************************************************
 */
void app_bt_at_set_event_filter(uint8_t filter_type, uint8_t filter_con_type,
                                  const uint8_t *con);

/**
 ****************************************************************************************
 * @brief Start a BT non-signaling TX test (HCI 0xFC70).
 ****************************************************************************************
 */
void app_bt_at_non_sig_tx(uint8_t pkt_type, uint16_t pkt_len, uint8_t pkt_per,
                            uint8_t pattern, uint8_t tx_ch, uint8_t tx_power,
                            uint8_t tx_value);

/**
 ****************************************************************************************
 * @brief Start a BT non-signaling RX test (HCI 0xFC72).
 * @param[in] peer_bd_addr  6-byte peer BD address.
 ****************************************************************************************
 */
void app_bt_at_non_sig_rx(const uint8_t *peer_bd_addr, uint8_t pkt_type,
                            uint8_t rx_ch, uint8_t infinite_mode);

/**
 ****************************************************************************************
 * @brief Disable the BT non-signaling TX test (HCI 0xFC71, parameterless).
 ****************************************************************************************
 */
void app_bt_at_non_sig_disable(void);

/**
 ****************************************************************************************
 * @brief Get BT non-signaling RX test data (HCI 0xFC73, parameterless).
 ****************************************************************************************
 */
void app_bt_at_non_sig_rx_get_data(void);

/**
 ****************************************************************************************
 * @brief Start a BLE non-signaling TX test (HCI LE TX Test V2 0x2034).
 * @note  fhss is a vendor extension not carried by the standard V2 command.
 ****************************************************************************************
 */
void app_bt_at_ble_non_sig_tx(uint8_t channel, uint8_t data_len, uint8_t payload,
                                uint8_t phy);

/**
 ****************************************************************************************
 * @brief Start a BLE non-signaling RX test (HCI LE RX Test V2 0x2033).
 ****************************************************************************************
 */
void app_bt_at_ble_non_sig_rx(uint8_t channel, uint8_t phy, uint8_t mod_idx,
                                uint8_t infinite_rx_mode);

/**
 ****************************************************************************************
 * @brief End a BLE non-signaling test (HCI LE Test End 0x201F, parameterless).
 ****************************************************************************************
 */
void app_bt_at_ble_non_sig_end(void);

#endif // BT_TEST_H_
