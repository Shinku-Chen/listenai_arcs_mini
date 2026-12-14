#ifndef BT_HCI_IPC_TRANSPORT_H_
#define BT_HCI_IPC_TRANSPORT_H_

#include <stdint.h>
#include "bt_os_task.h"

uint8_t bt_hci_ipc_transport_handle(const btos_event_t *event);

#endif /* BT_HCI_IPC_TRANSPORT_H_ */
