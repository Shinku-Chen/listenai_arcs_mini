#include <stddef.h>
#include <stdint.h>

#include "nvs.h"
#include "bt_stack_cfg.h"
#include "bt_storage_port.h"
#if CONFIG_LISA_BLUETOOTH_STORAGE_KV
#include "bt_inc/bt_storage_port.h"
#endif

#if (!BT_STACK_NVDS_SUPPORT)
uint8_t bt_stack_nvs_get(uint8_t param_id, uint8_t *length_ptr, uint8_t *buf)
{
    (void)param_id;
    (void)length_ptr;
    (void)buf;
    return NVDS_FAIL;
}

uint8_t bt_stack_nvs_set(uint8_t param_id, uint8_t length, uint8_t *buf)
{
    (void)param_id;
    (void)length;
    (void)buf;
    return NVDS_FAIL;
}

uint8_t bt_stack_nvs_del(uint8_t param_id)
{
    (void)param_id;
    return NVDS_FAIL;
}
#else
uint8_t bt_stack_nvs_get(uint8_t param_id, uint8_t *length_ptr, uint8_t *buf)
{
#if CONFIG_LISA_BLUETOOTH_STORAGE_KV
    return bt_storage_port_get(param_id, length_ptr, buf);
#else
    uint32_t len = *length_ptr;
    uint8_t ret = nvds_get(param_id, (size_t *)&len, buf);

    *length_ptr = (uint8_t)len;
    return ret;
#endif
}

uint8_t bt_stack_nvs_set(uint8_t param_id, uint8_t length, uint8_t *buf)
{
#if CONFIG_LISA_BLUETOOTH_STORAGE_KV
    return bt_storage_port_set(param_id, length, buf);
#else
    return nvds_put(param_id, length, buf);
#endif
}

uint8_t bt_stack_nvs_del(uint8_t param_id)
{
#if CONFIG_LISA_BLUETOOTH_STORAGE_KV
    return bt_storage_port_del(param_id);
#else
    return nvds_del(param_id);
#endif
}
#endif
