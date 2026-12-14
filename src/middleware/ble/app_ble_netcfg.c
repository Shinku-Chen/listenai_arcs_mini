/*
 * Copyright (c) 2025, LISTENAI
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "app_ble_netcfg.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lisa_bluetooth.h"
#include "lisa_ble_api.h"
#include "ble_adv_data.h"
#include "bt_stack_cfg.h"
#include "bt_app_hal.h"
#include "btos_al.h"
#include "lisa_kv.h"
#include "kv_user.h"
#include "netcfg_ble.h"
#include "netcfg_bles.h"
#include "ble_gap.h"
#include "ble_plf_config.h"
#include "voice_msg.h"
#include "sys_network_manager.h"
#include "sys_wifi.h"

#if CONFIG_LISA_MODEM
#include "lisa_modem_module.h"
#endif

#if defined(CONFIG_CLOUD_PRODUCT_ID_DEFAULT)
#define PRODUCT_ID CONFIG_CLOUD_PRODUCT_ID_DEFAULT
#else
#define PRODUCT_ID "cf75e7a9-66b6-41e3-918a-141800aebb5b"
#endif

#define TAG "app_ble"
#include "lisa_log.h"

/* Value consumed by the pairing/provisioning client to select board assets. */
#if defined(CONFIG_BOARD_ARCS_MINI3)
#define APP_BLE_BOARD_TYPE "arcs-mini3"
#else
#define APP_BLE_BOARD_TYPE "arcs-mini2"
#endif

/*
 * BLE ADV data
 */

static uint8_t user_adv_data[] = {
    BLE_AD_FLAGS(GAP_AD_TYPE_FLAGS_GENERAL | GAP_AD_TYPE_FLAGS_BREDR_NOT_SUPPORTED),
    BLE_AD_COMPLETE_NAME(4, 'A', 'R', 'C', 'S'),  // Device name: ARCS
    BLE_AD_MFG_DATA(19,
        0xab, 0x0a, 0xa1, 0xdc, 0xa8, 0x76, 0x83, 0x65,
        0x73, 0x83, 0x72, 0x65, 0x82, 0x67, 0x83, 0x68,
        0x00, 0x78, 0x00),
};

const uint8_t *lisa_bt_get_adv_data(uint8_t *len)
{
#if CONFIG_LISA_MODEM
    user_adv_data[sizeof(user_adv_data) - 1] = lisa_modem_is_present() ? 0x01 : 0x00;
#endif
    *len = sizeof(user_adv_data);
    return user_adv_data;
}

/*
 * BLE netcfg - replaces SDK's app_net_cfg.c with AUTH_INFO support
 */

static lisa_ble_netcfg_handler_t s_netcfg_handler;
static volatile bool s_ble_connected;
static volatile uint8_t s_ble_conidx;
static volatile uint32_t s_ble_conn_gen;
static volatile bool s_ble_adv_active;
static volatile bool s_ble_netcfg_adv_pending;
static volatile bool s_ble_wifi_connecting;
static volatile bool s_ble_retry_adv_on_disc;
static volatile bool s_ble_session_finished;
static void app_ble_send_wifi_provision_fail(uint8_t conidx, uint8_t reason);

#define APP_BLE_NETCFG_ADV_DELAY_MS 200U
#define APP_BLE_WIFI_CONN_TASK_STACK_SIZE 4096U
#define APP_BLE_WIFI_CONN_TASK_PRIORITY   5U

struct app_ble_wifi_conn_ctx {
    uint8_t conidx;
    uint32_t conn_gen;
    char ssid[NETCFG_BLE_SSID_MAX_LEN + 1];
    char pwd[NETCFG_BLE_PWD_MAX_LEN + 1];
};

void lisa_ble_netcfg_set_handler(lisa_ble_netcfg_handler_t handler)
{
    s_netcfg_handler = handler;
}

static void app_ble_on_connected(uint8_t conidx, uint16_t conhdl, const gap_bdaddr_t *peer_addr)
{
    (void)conhdl;
    (void)peer_addr;

    s_ble_connected = true;
    s_ble_conidx = conidx;
    s_ble_conn_gen++;
    s_ble_adv_active = false;
    s_ble_retry_adv_on_disc = false;
    s_ble_session_finished = false;
    LISA_LOGI(TAG, "BLE connected, conidx=%u", conidx);
}

void netcfg_bles_con_cleanup(uint8_t conidx, uint16_t reason)
{
    bool restart_adv = false;

    LISA_LOGI(TAG, "BLE disconnected, conidx=%u, reason=0x%04X", conidx, reason);
    if (s_ble_connected && s_ble_conidx == conidx) {
        s_ble_connected = false;
        s_ble_conn_gen++;
        restart_adv = s_ble_retry_adv_on_disc || (!s_ble_session_finished && !sys_wifi_has_ap());
        s_ble_retry_adv_on_disc = false;
        s_ble_session_finished = false;
    }
    s_ble_adv_active = false;
    netcfg_bles_set_state(NETCFG_BLE_IDLE);
    if (restart_adv) {
        LISA_LOGI(TAG, "BLE netcfg incomplete on disconnect, restart adv");
        app_ble_netcfg_adv_start_delayed();
    }
}

static void app_ble_on_disconnected(uint8_t conidx, uint16_t conhdl, uint16_t reason)
{
    (void)conhdl;
    netcfg_bles_con_cleanup(conidx, reason);
}

static void app_ble_on_bond(uint8_t conidx, uint8_t info, uint8_t value)
{
    LISA_LOGI(TAG, "BLE bond event, conidx=%u, info=%u, value=%u", conidx, info, value);
}

void app_ble_netcfg_prepare(void)
{
    if (s_ble_connected) {
        LISA_LOGI(TAG, "Keep current BLE link during netcfg prepare, conidx=%u", s_ble_conidx);
        return;
    }

    lisa_ble_adv_stop(0);
    s_ble_adv_active = false;

    LISA_LOGI(TAG, "Clear BLE bond info before netcfg");
    ble_gap_delete_bond(NULL);
    bt_stack_nvs_del(NVS_ID_PEER_ADDRESS);
    netcfg_bles_set_state(NETCFG_BLE_IDLE);
}

static void app_ble_netcfg_adv_start_task(void *arg)
{
    uint8_t ret = 0;

    (void)arg;

    if (s_ble_connected) {
        LISA_LOGI(TAG, "Skip delayed BLE adv start: BLE already connected, conidx=%u", s_ble_conidx);
        s_ble_netcfg_adv_pending = false;
        vTaskDelete(NULL);
        return;
    }

    app_ble_netcfg_prepare();
    vTaskDelay(pdMS_TO_TICKS(APP_BLE_NETCFG_ADV_DELAY_MS));

    if (!s_ble_connected) {
        ret = app_ble_adv_start(0, BLE_ADV_GEN);
        if (ret != pdTRUE) {
            LISA_LOGW(TAG, "Delayed BLE adv start failed: %u", (unsigned)ret);
        } else {
            s_ble_adv_active = true;
        }
    }

    s_ble_netcfg_adv_pending = false;
    vTaskDelete(NULL);
}

void app_ble_netcfg_adv_start_delayed(void)
{
    if (s_ble_connected) {
        LISA_LOGI(TAG, "Skip BLE netcfg adv restart while connected, conidx=%u", s_ble_conidx);
        return;
    }

    if (s_ble_adv_active || s_ble_netcfg_adv_pending) {
        return;
    }

    s_ble_netcfg_adv_pending = true;
    if (xTaskCreate(app_ble_netcfg_adv_start_task, "ble_adv_delay", 2048, NULL, 5, NULL) != pdPASS) {
        s_ble_netcfg_adv_pending = false;
        LISA_LOGW(TAG, "Failed to create delayed BLE adv task");
    }
}

static int netcfg_ble_wifi_connect(const int8_t *ssid, const int8_t *pwd)
{
    if (!ssid || !pwd)
        return -1;

    if (!s_netcfg_handler)
        return -1;

    return s_netcfg_handler((const char *)ssid, (const char *)pwd);
}

static bool netcfg_ble_data_is_empty(const struct netcfg_ble_data *data)
{
    return data && data->ssid[0] == '\0' && data->pwd[0] == '\0';
}

uint16_t netcfg_ble_notify_wifi(struct netcfg_ble_data *data)
{
    int status;

    LISA_LOGI(TAG, "Get ssid = %s, pwd = %s", data->ssid, data->pwd);

    status = netcfg_ble_wifi_connect((const int8_t *)data->ssid, (const int8_t *)data->pwd);
    if (status != 0)
        return NETCFG_BLE_ERR;

    return NETCFG_BLE_SUCCESS;
}

static void app_ble_wifi_connect_task(void *arg)
{
    struct app_ble_wifi_conn_ctx *ctx = (struct app_ble_wifi_conn_ctx *)arg;
    uint16_t final_status;
    int ret;

    if (!ctx) {
        s_ble_wifi_connecting = false;
        vTaskDelete(NULL);
        return;
    }

    LISA_LOGI(TAG, "Get ssid = %s, pwd = %s", ctx->ssid, ctx->pwd);
    ret = netcfg_ble_wifi_connect((const int8_t *)ctx->ssid, (const int8_t *)ctx->pwd);
    final_status = (ret == 0) ? NETCFG_BLE_SUCCESS : NETCFG_BLE_ERR;

    if (s_ble_connected && s_ble_conidx == ctx->conidx && s_ble_conn_gen == ctx->conn_gen) {
        netcfg_bles_set_state(final_status);
        if (final_status != NETCFG_BLE_SUCCESS) {
            sys_wifi_connect_result_t result = sys_wifi_get_connect_result();
            /* 先发详细失败原因（0x0A 0x01 reason），再发状态 notify（NETCFG_BLE_ERR），
             * 与原同步路径在线序上保持一致，避免小程序先收到通用 ERR 误判为密码错误。 */
            app_ble_send_wifi_provision_fail(ctx->conidx, (uint8_t)result);
        }
        lisa_ble_netcfg_send_notify(ctx->conidx, 0, 0, 0, NULL);
    } else {
        LISA_LOGW(TAG, "BLE link changed during async Wi-Fi connect (conidx=%u, ret=%d)",
                  ctx->conidx, ret);
    }

    vPortFree(ctx);
    s_ble_wifi_connecting = false;
    vTaskDelete(NULL);
}

static uint16_t app_ble_start_wifi_connect_async(uint8_t conidx, const struct netcfg_ble_data *data)
{
    struct app_ble_wifi_conn_ctx *ctx;

    if (s_ble_wifi_connecting) {
        LISA_LOGW(TAG, "Wi-Fi connect already in progress, ignore duplicate DONE");
        return NETCFG_BLE_INPROCESS;
    }

    ctx = pvPortMalloc(sizeof(*ctx));
    if (!ctx) {
        LISA_LOGW(TAG, "Failed to alloc async Wi-Fi connect ctx, fallback to sync");
        return NETCFG_BLE_ERR;
    }

    memset(ctx, 0, sizeof(*ctx));
    ctx->conidx = conidx;
    ctx->conn_gen = s_ble_conn_gen;
    snprintf(ctx->ssid, sizeof(ctx->ssid), "%.*s", NETCFG_BLE_SSID_MAX_LEN, (const char *)data->ssid);
    snprintf(ctx->pwd, sizeof(ctx->pwd), "%.*s", NETCFG_BLE_PWD_MAX_LEN, (const char *)data->pwd);

    s_ble_wifi_connecting = true;
    if (xTaskCreate(app_ble_wifi_connect_task, "ble_wifi_conn",
                    APP_BLE_WIFI_CONN_TASK_STACK_SIZE, ctx,
                    APP_BLE_WIFI_CONN_TASK_PRIORITY, NULL) != pdPASS) {
        s_ble_wifi_connecting = false;
        vPortFree(ctx);
        LISA_LOGW(TAG, "Failed to create async Wi-Fi connect task, fallback to sync");
        return NETCFG_BLE_ERR;
    }

    return NETCFG_BLE_INPROCESS;
}

static int get_current_product_id(char *product_id, int max_len)
{
    if (!product_id || max_len <= 0)
        return -1;

    char *pid = NULL;
    int ret = lisa_kv_get_string(KV_KEY_USER_PID, &pid);

    if (ret != 0 || pid == NULL) {
        if (strlen(PRODUCT_ID) >= max_len)
            return -1;
        strcpy(product_id, PRODUCT_ID);
        return 0;
    }

    if (strlen(pid) >= max_len) {
        lisa_kv_free(pid);
        return -1;
    }
    strcpy(product_id, pid);
    lisa_kv_free(pid);
    return 0;
}

int get_current_device_id(char *device_id, int max_len)
{
    if (!device_id || max_len <= 0) {
        return -1;
    }
    char *kv_device_id = NULL;
    int ret = lisa_kv_get_string(KV_KEY_USER_DEVICE_ID, &kv_device_id);

    if (ret == 0 && kv_device_id != NULL && strlen(kv_device_id) > 0) {
        if (strlen(kv_device_id) >= max_len) {
            lisa_kv_free(kv_device_id);
            return -1;
        }
        strcpy(device_id, kv_device_id);
        lisa_kv_free(kv_device_id);
        return 0;
    } else {
        uint32_t *id_1 = (uint32_t *)0x48600208;
        uint32_t *id_2 = (uint32_t *)0x4860020c;
        uint8_t id_buffer[8];

        if (*id_1 == 0 && *id_2 == 0) {
            return -1;
        }

        if (max_len < 17) {
            return -1;
        }

        memcpy(id_buffer, id_1, sizeof(uint32_t));
        memcpy(id_buffer + 4, id_2, sizeof(uint32_t));

        snprintf(device_id, max_len, "%02x%02x%02x%02x%02x%02x%02x%02x",
                id_buffer[0], id_buffer[1], id_buffer[2], id_buffer[3],
                id_buffer[4], id_buffer[5], id_buffer[6], id_buffer[7]);

        return 0;
    }
}

uint16_t netcfg_bles_profile_set_cb(uint8_t conidx, uint8_t att_idx, uint16_t op, uint8_t *p_value)
{
    uint16_t status = NETCFG_BLE_ERR;
    LISA_LOGI(TAG, "netcfg_bles_profile_set_cb op: 0x%04X", op);

    switch (op) {
    case NETCFG_BLE_OP_SSID:
    case NETCFG_BLE_OP_PWD:
        break;
    case NETCFG_BLE_OP_SKIP_WIFI:
        LISA_LOGI(TAG, "Skip Wi-Fi connect by BLE netcfg command");
        lisa_ble_netcfg_send_notify(conidx, 0, 0, 0, NULL);
        status = NETCFG_BLE_SUCCESS;
        break;
    case NETCFG_BLE_OP_DONE:
        if (netcfg_ble_data_is_empty((struct netcfg_ble_data *)p_value)) {
            LISA_LOGI(TAG, "Skip Wi-Fi connect for empty BLE netcfg data");
            lisa_ble_netcfg_send_notify(conidx, 0, 0, 0, NULL);
            status = NETCFG_BLE_SUCCESS;
            break;
        }
        status = app_ble_start_wifi_connect_async(conidx, (const struct netcfg_ble_data *)p_value);
        if (status == NETCFG_BLE_INPROCESS) {
            break;
        }
        status = netcfg_ble_notify_wifi((struct netcfg_ble_data *)p_value);
        lisa_ble_netcfg_send_notify(conidx, 0, 0, 0, NULL);
        if (status != NETCFG_BLE_SUCCESS) {
            sys_wifi_connect_result_t result = sys_wifi_get_connect_result();
            app_ble_send_wifi_provision_fail(conidx, (uint8_t)result);
        }
        break;
    case NETCFG_BLE_OP_REBOOT:
        LISA_LOGI(TAG, "Receive BLE netcfg reboot op, keep link for peer close (conidx=%u)", conidx);
        s_ble_session_finished = true;
        lisa_ble_adv_stop(0);
        s_ble_adv_active = false;
        status = NETCFG_BLE_REBOOTING;
        break;
    case NETCFG_BLE_AUTH_INFO: {
        LISA_LOGI(TAG, "receive auth info request");
        char product_id[64] = {0};
        char device_id[32] = {0};

        if (get_current_product_id(product_id, sizeof(product_id)) != 0) {
            LISA_LOGW(TAG, "Failed to get product ID, using default");
            strcpy(product_id, "00000000-0000-0000-0000-000000000000");
        }

        if (get_current_device_id(device_id, sizeof(device_id)) != 0) {
            LISA_LOGW(TAG, "Failed to get device ID, using default");
            strcpy(device_id, "0000000000000000");
        }

        char auth_info[256] = {0};
        snprintf(auth_info, sizeof(auth_info),
                 "{\"code\":0,\"product_id\":\"%s\",\"device_id\":\"%s\",\"board_type\":\"%s\"}",
                 product_id, device_id, APP_BLE_BOARD_TYPE);

        LISA_LOGI(TAG, "auth info: %s", auth_info);
        s_ble_session_finished = true;
        ble_netcfg_bles_send_notify_custom_data(conidx, strlen(auth_info), (uint8_t *)auth_info);
        btos_task_suspend(200);
        lisa_ble_adv_stop(0);
        s_ble_adv_active = false;
        voice_msg_pub(VOICE_MSG_BLE_AUTH_INFO_DONE, NULL, 0);
        status = NETCFG_BLE_SUCCESS;
        break;
    }
    default:
        break;
    }
    return status;
}

/*
 * BLE netcfg init - register WiFi connect handler
 */

static int netcfg_wifi_connect_handler(const char *ssid, const char *pwd)
{
    LISA_LOGI(TAG, "netcfg wifi apply ssid:%s", ssid);

    int result = sys_network_connect_wifi(ssid, pwd, NULL);

    LISA_LOGI(TAG, "netcfg wifi apply result:%d", result);
    if (result == 0) {
        voice_msg_pub(VOICE_MSG_BLE_CONNECT_DONE, NULL, 0);
    }
    return result;
}

static void app_ble_send_wifi_provision_fail(uint8_t conidx, uint8_t reason)
{
    uint8_t payload[3] = {0x0A, 0x01, reason};

    LISA_LOGI(TAG, "BLE netcfg fail result: 0x%02X 0x%02X 0x%02X",
              payload[0], payload[1], payload[2]);
    ble_netcfg_bles_send_notify_custom_data(conidx, sizeof(payload), payload);
    if (!s_ble_connected) {
        lisa_ble_adv_start(0, LISA_BLE_ADV_GEN);
        s_ble_adv_active = true;
    } else {
        s_ble_retry_adv_on_disc = true;
    }
}

void app_ble_netcfg_init(void)
{
    s_ble_connected = false;
    s_ble_conidx = 0;
    s_ble_conn_gen = 0;
    s_ble_adv_active = false;
    s_ble_netcfg_adv_pending = false;
    s_ble_wifi_connecting = false;
    s_ble_retry_adv_on_disc = false;
    s_ble_session_finished = false;
    lisa_ble_register_conn_cb(app_ble_on_connected);
    lisa_ble_register_disc_cb(app_ble_on_disconnected);
    lisa_ble_register_bond_cb(app_ble_on_bond);
    lisa_ble_netcfg_set_handler(netcfg_wifi_connect_handler);
}
