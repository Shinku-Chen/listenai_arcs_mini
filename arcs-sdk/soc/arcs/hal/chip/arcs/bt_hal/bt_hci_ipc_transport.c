#include <stdint.h>

#include "bt_hci_ipc_transport.h"
#include "bt_arch_config.h"

#if BT_CFG_IPC_ENABLED && BT_CFG_IPC_BT_CHAN

static uint8_t bt_hci_ipc_transport_msg_to_ptr(const btos_msg_t *msg,
                                               uint8_t **data)
{
    uintptr_t address;

    if (msg == NULL || data == NULL) {
        return 0;
    }

    if (msg->param_len < sizeof(uint32_t)) {
        return 0;
    }

    address = ((uintptr_t)msg->param[3] << 24) |
              ((uintptr_t)msg->param[2] << 16) |
              ((uintptr_t)msg->param[1] << 8) |
              (uintptr_t)msg->param[0];
    if (address == 0) {
        return 0;
    }
    *data = (uint8_t *)address;
    return 1;
}

uint8_t bt_hci_ipc_transport_handle(const btos_event_t *event)
{
    uint8_t *msg;

    if (event == NULL || event->msg_body == NULL) {
        return 0;
    }

    if (!bt_hci_ipc_transport_msg_to_ptr(event->msg_body, &msg)) {
        return 0;
    }

/* A local Host consumes Controller-to-Host packets. */
#if BT_CFG_LOCAL_HOST
    if (event->msg_body->msg_id == BT_OS_IPC_HCI_C2H_SEND_EVT) {
        extern void hci_ipc_host_recv(void *param);
        extern uint8_t ipc_bt_host_free_buf(uint8_t *buf);

        hci_ipc_host_recv(msg);
        ipc_bt_host_free_buf(msg);
        return 1;
    }
#endif
/* A local Controller consumes Host-to-Controller packets. */
#if BT_CFG_LOCAL_CONTROLLER
    if (event->msg_body->msg_id == BT_OS_IPC_HCI_H2C_SEND_EVT) {
        extern void hci_ipc_ctrl_recv(void *param);
        extern uint8_t ipc_bt_ctrl_free_buf(uint8_t *buf);

        hci_ipc_ctrl_recv(msg);
        ipc_bt_ctrl_free_buf(msg);
        return 1;
    }
#endif

    return 0;
}

#endif /* BT_CFG_IPC_ENABLED && BT_CFG_IPC_BT_CHAN */
