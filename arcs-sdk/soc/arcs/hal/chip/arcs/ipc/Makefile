TOPDIR = ../../..

#lib or target you want to build: eg. LIB=libmisc.a  or TARGET=wlan
LIB    = libipc.a
TARGET =

#libraries depend: eg. LIBS = -lbsp -ldrv -lrtos
LIBS   =

#exclude subdirs
exclude_dirs=

#includings and flags
CFLAGS := -I$(TOPDIR)/include/rtos \
          -I$(TOPDIR)/include/debug \
          -I$(TOPDIR)/include/driver \
          -I$(TOPDIR)/chip/${CHIP}/include \
          -I$(TOPDIR)/chip/${CHIP}/include/wifi \
          -I$(TOPDIR)/chip/${CHIP}/include/bt \
          -I$(TOPDIR)/chip/${CHIP}/include/ipc \
          -I$(TOPDIR)/chip/${CHIP}/include/ipc/mrpc \
          -I$(TOPDIR)/chip/${CHIP}/include/utils \
          -I$(TOPDIR)/chip/$(CHIP)/include/net \
          -I$(TOPDIR)/chip/$(CHIP)/btos/task/api \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/include \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/include/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/ipc_bus \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/wifi/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/bt/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/bt_c2h/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/lwip/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/nvs/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/flash_if/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/luna/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/sysinfo/mrpc \
          -I$(TOPDIR)/chip/$(CHIP)/ipc/service/pm/mrpc \
          -I$(TOPDIR)/chip/${CHIP}/driver/private_include \
          -I$(TOPDIR)/chip/${CHIP}/driver/spiflash \
          -I$(TOPDIR)/chip/${CHIP}/rtos/rtos_al \
          -I$(TOPDIR)/chip/$(CHIP)/lwip/port/include \
          -I$(TOPDIR)/modules/rtos/portable/riscv_nuclei/non_secure\
          -I$(TOPDIR)/chip/$(CHIP)/lwip/$(LWIP_VER)/src/include\
          -I$(TOPDIR)/chip/$(CHIP)/lwip/$(LWIP_VER)/src/include/compat/posix\
          -I$(TOPDIR)/chip/$(CHIP)/lwip/$(LWIP_VER)/src/include/compat/stdc\
          -I$(TOPDIR)/chip/$(CHIP)/lwip/$(LWIP_VER)/src/include/lwip/apps\
          -I$(TOPDIR)/chip/$(CHIP)/lwip/$(LWIP_VER)/contrib/ports/rtos/include\
          -I$(TOPDIR)/chip/${CHIP}/ic_lock\
          -I$(TOPDIR)/chip/${CHIP}/btos

#files want to build: eg. CSRCS=a.c  CPPSRCS=b.cpp  SSRCS=c.S
#
# This whole module IS the AMP IPC link. Without CFG_AMP_IPC there is no
# link, and some of these files call helpers that the same switch compiles
# out, so build nothing rather than half of it.
ifeq ("$(strip $(CFG_AMP_IPC))", "1")
CSRCS	   := utils/ipc_utils.c utils/amp_shared.c
CSRCS_CORE := core/ipc_core.c core/ipc_msg.c core/ipc_mem.c core/ipc_ep.c core/ipc_platform.c core/ipc_queue.c core/ipc_rx_task.c
CSRCS_SERVICE := service/ipc_mrpc_service.c role/ipc_link.c service/event/ipc_event_fwd.c

# IPC console: one core forwards its log over the link, the other owns the UART
# and prints it. Which is which is a property of the board, not of the link.
ifeq ("$(strip $(CFG_AMP_IPC_PRINT_READER))", "1")
CSRCS_SERVICE += debug/ipc_dbg_reader.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_PRINT_WRITER))", "1")
CSRCS_SERVICE += debug/ipc_dbg_writer.c
endif
CSRCS_TEST    :=

# WiFi data-path channels.
#
# Which core owns which half is decided by where the WiFi MAC runs, not by the
# link role: the MAC end owns txdesc + rxcfm, the host end owns txcfm + rxdesc.
# A project sets exactly one of these; platform.mk validates that, and C code
# tests the two settings directly.
ifeq ("$(strip $(CFG_AMP_IPC_WIFI_HOST))", "1")
CSRCS_SERVICE += service/wifi/ipc_wifi_host.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_WIFI_MAC))", "1")
CSRCS_SERVICE += service/wifi/ipc_wifi_mac.c
endif

# BT HCI transport.
#
# Same rule as WiFi: which core owns which half is decided by where the BT host
# and controller run, not by the link role. BT_CFG_LOCAL_HOST /
# BT_CFG_LOCAL_CONTROLLER already say that and are what bt_hal keys on, so they
# are reused here rather than adding a parallel pair of switches.
ifeq ("$(strip $(CFG_AMP_IPC_BT_CHAN))", "1")
ifeq ("$(strip $(BT_CFG_LOCAL_HOST))$(strip $(BT_CFG_LOCAL_CONTROLLER))", "11")
$(error CFG_AMP_IPC_BT_CHAN splits BT across the two cores, so exactly one of BT_CFG_LOCAL_HOST / BT_CFG_LOCAL_CONTROLLER may be 1)
endif
ifeq ("$(strip $(BT_CFG_LOCAL_HOST))", "1")
CSRCS_SERVICE += service/bt/ipc_bt_host.c
endif
ifeq ("$(strip $(BT_CFG_LOCAL_CONTROLLER))", "1")
CSRCS_SERVICE += service/bt/ipc_bt_ctrl.c
endif
endif

ifneq ("$(filter 1,$(strip $(CFG_AMP_IPC_BUS) $(CFG_AMP_IPC_BUS_DEMO)))", "")
CSRCS_SERVICE += service/ipc_bus/ipc_bus.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_BUS_DEMO))", "1")
CSRCS_SERVICE += examples/ipc_bus/ipc_bus_demo.c
endif

# IPC test harness. The initiator drives the run, the responder answers; each
# side pulls the client half of its own direction and the server half of the
# other. Only built when CFG_IPC_TEST_CASE is on.
ifeq ("$(strip $(CFG_IPC_TEST_CASE))", "1")
ifeq ("$(strip $(CFG_IPC_TEST_INITIATOR))", "1")
CSRCS_TEST += mrpc/test/req/mrpc_test_req_api_client.c mrpc/test/rsp/mrpc_test_rsp_api_server.c test/ipc_test.c
endif
ifeq ("$(strip $(CFG_IPC_TEST_RESPONDER))", "1")
CSRCS_TEST += mrpc/test/req/mrpc_test_req_api_server.c mrpc/test/rsp/mrpc_test_rsp_api_client.c test/ipc_test.c
endif
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER))", "1")
CSRCS_MRPC += mrpc/mrpc_server.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT))", "1")
CSRCS_MRPC += mrpc/mrpc_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_LWIP))", "1")
CSRCS_MRPC += service/lwip/mrpc/mrpc_lwip_api_server.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_BT))", "1")
CSRCS_MRPC += service/bt/mrpc/mrpc_bt_api_server.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_BT_C2H))", "1")
CSRCS_MRPC += service/bt_c2h/mrpc/mrpc_bt_c2h_api_server.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_LWIP))", "1")
CSRCS_MRPC += service/lwip/mrpc/mrpc_lwip_api_client.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_BT))", "1")
CSRCS_MRPC += service/bt/mrpc/mrpc_bt_api_client.c
endif
ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_BT_C2H))", "1")
CSRCS_MRPC += service/bt_c2h/mrpc/mrpc_bt_c2h_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_WIFI))", "1")
CSRCS_MRPC += service/wifi/mrpc/mrpc_wifi_api_server.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_WIFI))", "1")
CSRCS_MRPC += service/wifi/mrpc/mrpc_wifi_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_NVS))", "1")
CSRCS_MRPC += service/nvs/mrpc/mrpc_nvs_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_NVS))", "1")
CSRCS_MRPC += service/nvs/mrpc/mrpc_nvs_api_server.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_FLASH_IF))", "1")
CSRCS_MRPC += service/flash_if/mrpc/mrpc_flash_if_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_FLASH_IF))", "1")
CSRCS_MRPC += service/flash_if/mrpc/mrpc_flash_if_api_server.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_SYSINFO))", "1")
CSRCS_MRPC += service/sysinfo/mrpc/mrpc_sysinfo_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_SYSINFO))", "1")
CSRCS_MRPC += service/sysinfo/mrpc/mrpc_sysinfo_api_server.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_PM))", "1")
CSRCS_MRPC += service/pm/mrpc/mrpc_pm_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_PM))", "1")
CSRCS_MRPC += service/pm/mrpc/mrpc_pm_api_server.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_CLIENT_LUNA))", "1")
CSRCS_MRPC += service/luna/mrpc/mrpc_luna_api_client.c
endif

ifeq ("$(strip $(CFG_AMP_IPC_MRPC_SERVER_LUNA))", "1")
CSRCS_MRPC += service/luna/mrpc/mrpc_luna_api_server.c
endif

CSRCS	+= $(CSRCS_CORE) $(CSRCS_SERVICE) $(CSRCS_TEST) $(CSRCS_MRPC)
endif
CPPSRCS	=
SSRCS	=



ifeq ("$(strip $(CFG_IPC_TEST_CASE))", "1")
CFLAGS += -DIPC_TEST_CASE
CFLAGS += -I$(TOPDIR)/chip/${CHIP}/ipc/mrpc/test/req \
          -I$(TOPDIR)/chip/${CHIP}/ipc/mrpc/test/rsp
endif

ifeq ("$(strip $(CFG_AMP_IPC_INDICATION))", "1")
CFLAGS += -DCFG_AMP_IPC_INDICATION
endif

pre:
ifeq ("$(strip $(CFG_AMP_IPC))", "1")
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py wifi service/wifi/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py lwip service/lwip/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py bt service/bt/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py bt_c2h service/bt_c2h/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py nvs service/nvs/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py flash_if service/flash_if/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py sysinfo service/sysinfo/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py pm service/pm/mrpc mrpc/template include/mrpc
	@#python3 $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py luna service/luna/mrpc mrpc/template include/mrpc
endif
ifeq ("$(strip $(CFG_IPC_TEST_CASE))", "1")
	@#python $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py test_req mrpc/test/req mrpc/test/req/template include/mrpc
	@#python $(TOPDIR)/tools/scripts/mrpcgen/mrpc_generate.py test_rsp mrpc/test/rsp mrpc/test/rsp/template include/mrpc
endif
include $(TOPDIR)/rules.mk
