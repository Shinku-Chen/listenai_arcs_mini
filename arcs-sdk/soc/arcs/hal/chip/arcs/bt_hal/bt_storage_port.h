#ifndef BT_STORAGE_PORT_H_
#define BT_STORAGE_PORT_H_

#include <stdint.h>

uint8_t bt_stack_nvs_get(uint8_t param_id, uint8_t *length_ptr, uint8_t *buf);
uint8_t bt_stack_nvs_set(uint8_t param_id, uint8_t length, uint8_t *buf);
uint8_t bt_stack_nvs_del(uint8_t param_id);

#endif /* BT_STORAGE_PORT_H_ */
