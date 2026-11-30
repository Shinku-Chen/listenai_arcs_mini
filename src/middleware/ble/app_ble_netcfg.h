#ifndef __APP_BLE_NETCFG_H__
#define __APP_BLE_NETCFG_H__

#ifdef __cplusplus
extern "C" {
#endif

void app_ble_netcfg_init(void);
void app_ble_netcfg_prepare(void);
void app_ble_netcfg_adv_start_delayed(void);
int get_current_device_id(char *device_id, int max_len);

#ifdef __cplusplus
}
#endif

#endif
