
CFG_AMP_IPC := 1
IPC_HART0_RX_MSG_BUF_SIZE := 64
IPC_HART1_RX_MSG_BUF_SIZE := 96
export IPC_HART0_RX_MSG_BUF_SIZE IPC_HART1_RX_MSG_BUF_SIZE
WIFI_API := on
CONFIG_PM := 0


export CFG_AMP_IPC WIFI_API CONFIG_PM CFG_AMP_IPC_PRINT_READER

ifeq ("$(strip $(CONFIG_PM))","1")
PSRAM_HEAP = 0
CONFIG_PM_PSRAM ?= 1
export CONFIG_PM_PSRAM

CONFIG_AON_LDO_TUNE := 1
export CONFIG_AON_LDO_TUNE
endif

PSRAM_HEAP ?= 0
export  PSRAM_HEAP

TX_BUF_COPY ?= 0
export TX_BUF_COPY

.PHONY: apps ap_tgt cp_tgt

apps: ap_tgt cp_tgt


ap_tgt:
	$(MAKE) -C ap apps CONFIG_HARTID=0


cp_tgt:
	$(MAKE) -C cp apps CONFIG_HARTID=1

clean:
	$(MAKE) -C ap clean
	$(MAKE) -C cp clean
