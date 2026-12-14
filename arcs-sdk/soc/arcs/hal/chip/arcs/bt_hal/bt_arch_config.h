/*
 * Bluetooth build topology and local capability configuration.
 *
 * BT_CFG_IPC_ENABLED describes whether Bluetooth uses IPC on this target.
 * It is independent from the global CFG_AMP_IPC dual-core switch. The
 * BT_CFG_LOCAL_HOST and BT_CFG_LOCAL_CONTROLLER also determine the BT HCI
 * IPC directions when BT IPC is enabled: Host enables H2C and Controller
 * enables C2H.
 */
#ifndef BT_ARCH_CONFIG_H_
#define BT_ARCH_CONFIG_H_

/* Product feature macros are target-owned and must be visible before any
 * public HAL header evaluates BT_STACK_PRESENT/BT_CALL_PRESENT guards. */
#if defined(__has_include)
#if __has_include("bt_config.h")
#include "bt_config.h"
#endif
#else
#include "bt_config.h"
#endif

/* BT IPC is opt-in. CFG_AMP_IPC may describe another subsystem's IPC and
 * must not enable Bluetooth transport by itself. */
#ifndef BT_CFG_IPC_ENABLED
#define BT_CFG_IPC_ENABLED 0
#endif

/* Selects whether the Bluetooth HCI transport uses an IPC channel. Other
 * IPC channels may be enabled without this Bluetooth-specific channel. */
#ifndef BT_CFG_IPC_BT_CHAN
#if BT_CFG_IPC_ENABLED && defined(CFG_AMP_IPC_BT_CHAN) && CFG_AMP_IPC_BT_CHAN
#define BT_CFG_IPC_BT_CHAN 1
#else
#define BT_CFG_IPC_BT_CHAN 0
#endif
#endif

/* IPC does not imply a Host/Controller split. Keep both local unless the
 * target explicitly declares otherwise. */
#ifndef BT_CFG_LOCAL_HOST
#define BT_CFG_LOCAL_HOST 1
#endif

#ifndef BT_CFG_LOCAL_CONTROLLER
#define BT_CFG_LOCAL_CONTROLLER 1
#endif

#if !BT_CFG_LOCAL_HOST && !BT_CFG_LOCAL_CONTROLLER
#error "At least one local Bluetooth component must be enabled"
#endif

#if !BT_CFG_IPC_ENABLED && BT_CFG_IPC_BT_CHAN
#error "The BT IPC channel requires BT_CFG_IPC_ENABLED"
#endif

/* BT IPC direction follows the local Bluetooth component ownership. */
#define BT_CFG_IPC_H2C_ENABLED (BT_CFG_IPC_ENABLED && BT_CFG_LOCAL_HOST)
#define BT_CFG_IPC_C2H_ENABLED (BT_CFG_IPC_ENABLED && BT_CFG_LOCAL_CONTROLLER)

/* Classic BT role enumeration (fixed). Targets select the active role via
 * BT_STACK_CLASSIC_ROLE in bt_stack_cfg.h; these two values are shared. */
#define BT_STACK_CLASSIC_SINK               (0)
#define BT_STACK_CLASSIC_SOURCE             (1)

#endif /* BT_ARCH_CONFIG_H_ */
