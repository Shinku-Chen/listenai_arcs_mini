TOPDIR=../../..

#lib or target you want to build: eg. LIB=libmisc.a  or TARGET=wlan
LIB     = libbt_hal.a
TARGET  =

#libraries depend: eg. LIBS = -lbsp -ldrv -lrtos
LIBS    =
ifeq ($(IC_BOARD), 0)
LIBS    +=
else
LIBS    +=
endif

#exclude subdirs
exclude_dirs=

# Interface headers are shared by the IPC Wi-Fi/BT AP and CP targets. Keep a
# fallback for legacy targets that still provide their own interface directory.
BT_APP_IF_PATH ?= $(TOPDIR)/src/${APP_PATH}/if
ifeq ("$(wildcard $(BT_APP_IF_PATH)/bt_if/bt_stack_cfg.h)", "")
BT_APP_IF_PATH := $(TOPDIR)/src/${APP_PATH}/../if
endif

# BT IPC is opt-in: CFG_AMP_IPC can belong to another subsystem such as Wi-Fi.
# Resolve the local protocol ownership independently from the generic AMP IPC
# endpoint; BT HCI direction is derived from the local Host/Controller flags.
ifeq ("$(strip $(BT_CFG_LOCAL_HOST))", "")
BT_CFG_LOCAL_HOST = 1
endif

ifeq ("$(strip $(BT_CFG_LOCAL_CONTROLLER))", "")
BT_CFG_LOCAL_CONTROLLER = 1
endif

ifeq ("$(strip $(BT_CFG_IPC_ENABLED))", "")
BT_CFG_IPC_ENABLED = 0
endif

ifeq ("$(strip $(BT_CFG_IPC_BT_CHAN))", "")
ifeq ("$(BT_CFG_IPC_ENABLED)", "1")
ifeq ("$(strip $(CFG_AMP_IPC_BT_CHAN))", "1")
BT_CFG_IPC_BT_CHAN = 1
else
BT_CFG_IPC_BT_CHAN = 0
endif
else
BT_CFG_IPC_BT_CHAN = 0
endif
endif

# files want to build: eg. CSRCS=a.c  CPPSRCS=b.cpp  SSRCS=c.S
ifeq ("$(BT_CFG_LOCAL_HOST)", "1")
CSRCS	= bt_a2dp_dummy.c bt_app_api.c bt_app_handlers.c bt_ble_api.c bt_ble_dummy.c \
	      bt_classic_api.c bt_classic_call_api.c bt_classic_media_api.c bt_test_api.c \
	      bt_gap_event_adapter.c bt_hci_ipc_transport.c bt_hfp_dummy.c \
	      bt_le_audio.c bt_le_audio_tmap.c bt_platform.c \
	      bt_storage_port.c bt_task_ble.c \
	      bt_task_classic.c bt_task_control.c bt_task_core.c \
	      bt_task_le_audio.c
else
CSRCS	= bt_task_core.c bt_storage_port.c bt_hci_ipc_transport.c \
	      bt_platform.c bt_app_api.c bt_task_control.c bt_test_api.c
endif
CPPSRCS	=
SSRCS	=

#includings and flags
CFLAGS  = -I $(TOPDIR)/include/NMSIS/Core/Include \
		-I $(TOPDIR)/include/debug \
		-I $(TOPDIR)/include/bsp \
		-I $(TOPDIR)/include/driver \
		-I $(TOPDIR)/include/rtos \
		-I $(TOPDIR)/chip/${CHIP}/bsp \
		-I $(TOPDIR)/chip/${CHIP}/include \
		-I $(TOPDIR)/chip/${CHIP}/include/wifi \
		-I $(TOPDIR)/chip/${CHIP}/include/bt \
		-I $(TOPDIR)/chip/${CHIP}/include/ipc \
		-I $(TOPDIR)/chip/${CHIP}/include/utils \
		-I $(TOPDIR)/chip/${CHIP}/driver/private_include \
		-I $(TOPDIR)/chip/${CHIP}/rtos/rtos_al \
		-I $(TOPDIR)/chip/${CHIP}/btos \
		-I $(TOPDIR)/chip/${CHIP}/btos/task/api \
		-I $(TOPDIR)/chip/${CHIP}/bt_hal \
		-I $(TOPDIR)/chip/${CHIP}/atcmd \
		-I $(TOPDIR)/chip/${CHIP}/wcnd/include/bt_inc \
		-I $(TOPDIR)/modules/rtos/include \
		-I $(TOPDIR)/modules/rtos/portable/${BUILDTOOL}/non_secure \
		-I $(TOPDIR)/modules/profiles/ota/otas/api  \
		-I $(TOPDIR)/modules/profiles/hogp/hogpd/api \
		-I $(TOPDIR)/modules/profiles/bas/bass/api  \
		-I $(TOPDIR)/modules/profiles/dis/diss/api \
		-I $(TOPDIR)/modules/profiles/netcfg_ble/netcfg_bles/api  \
		-I $(TOPDIR)/modules/profiles/hogp \
		-I $(TOPDIR)/modules/codec/api \
		-I $(TOPDIR)/modules/audio/api \
		-I $(TOPDIR)/include/nvs \
		-I $(TOPDIR)/src/${APP_PATH} \
		-I $(BT_APP_IF_PATH) \
		-I $(BT_APP_IF_PATH)/bt_if \

CFLAGS += -DBT_CFG_IPC_ENABLED=$(BT_CFG_IPC_ENABLED) \
		-DBT_CFG_LOCAL_HOST=$(BT_CFG_LOCAL_HOST) \
		-DBT_CFG_LOCAL_CONTROLLER=$(BT_CFG_LOCAL_CONTROLLER) \
		-DBT_CFG_IPC_BT_CHAN=$(BT_CFG_IPC_BT_CHAN)
		  
ifeq ($(MFG_RAM_TEST), 1)
CFLAGS += -DMFG_RAM_TEST
endif

# WCN_TYPE=both_single => BT classic only (no BLE host roles). bt_hal/*.c guard
# adv/scan/connect wrappers with `#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE)`,
# so they compile only when BLE host is present AND this is not BT-single mode.
# Mirror chip/arcs/atcmd/Makefile & chip/arcs/wcnd/Makefile mapping.
ifeq ($(strip $(WCN_TYPE)), both_single)
CFLAGS += -DWCN_TYPE_BT_SINGLE
endif

include $(TOPDIR)/rules.mk
