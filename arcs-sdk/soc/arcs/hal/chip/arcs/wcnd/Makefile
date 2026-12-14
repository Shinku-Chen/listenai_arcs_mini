TOPDIR=../../..

#lib or target you want to build: eg. LIB=libmisc.a  or TARGET=wlan
LIB		= libwcnd.a

TARGET	=

#libraries depend: eg. LIBS = -lbsp -ldrv -lrtos
LIBS	= -lnvs
ifeq ($(IC_BOARD), 0)
LIBS	+=
else
LIBS	+=
endif

#exclude subdirs
exclude_dirs= $(patsubst ./%,%,$(shell find . -maxdepth 1 -type d))
#files want to build: eg. CSRCS=a.c  CPPSRCS=b.cpp  SSRCS=c.S
ifneq ($(filter both both_single both_dual, $(strip $(WCN_TYPE))),)
CSRCS	= $(wildcard *.c) $(wildcard sleep/*.c)  $(wildcard wf_drv/*.c) $(wildcard ext_rf/*.c) $(wildcard bt_drv/*.c) $(wildcard timer/*.c) $(wildcard dma/*.c) $(wildcard nv/*.c) $(wildcard misc/*.c)
else ifeq ($(strip $(WCN_TYPE)), wf)
CSRCS	= $(wildcard *.c)  $(wildcard wf_drv/*.c) $(wildcard nv/*.c) $(wildcard misc/*.c)
else ifeq ($(strip $(WCN_TYPE)), bt)
CSRCS	= $(wildcard *.c) $(wildcard sleep/*.c)  $(wildcard ext_rf/*.c) $(wildcard bt_drv/*.c) $(wildcard timer/*.c) $(wildcard dma/*.c) $(wildcard nv/*.c) $(wildcard wf_drv/*.c) $(wildcard misc/*.c)
endif
CSRCS += rf/DpdEst.c $(wildcard rf/rf*.c)
ifeq ($(CFG_DPD_LUNA), 1)
CSRCS += rf/DpdEstLuna.c
endif
CPPSRCS	=
SSRCS	=

#macro ctrl
ifeq ($(strip $(WCN_TYPE)), both_dual)
CFLAGS = -DWCN_TYPE_WF -DWCN_TYPE_BT -DWCN_TYPE_BT_DUAL
else ifeq ($(strip $(WCN_TYPE)), both)
CFLAGS = -DWCN_TYPE_WF -DWCN_TYPE_BT
else ifeq ($(strip $(WCN_TYPE)), both_single)
CFLAGS = -DWCN_TYPE_WF -DWCN_TYPE_BT   -DWCN_TYPE_BT_SINGLE
else ifeq ($(strip $(WCN_TYPE)), wf)
CFLAGS = -DWCN_TYPE_WF
else ifeq ($(strip $(WCN_TYPE)), bt)
CFLAGS = -DWCN_TYPE_BT
endif

ifeq ($(RFCALI_WF_EN), 1)
CFLAGS += -DRFCALI_WF_EN
endif
ifeq ($(RFCALI_BT_EN), 1)
CFLAGS += -DRFCALI_BT_EN
endif

ifeq ($(CFG_DPD_LUNA), 1)
CFLAGS += -DDPD_LUNA=1
else
CFLAGS += -DDPD_LUNA=0
endif

ifeq ($(CFG_SS_CORNER), 1)
CFLAGS += -DSS_CORNER
else ifeq ($(CFG_FF_CORNER), 1)
CFLAGS += -DFF_CORNER
endif

ifeq ($(CFG_RF_SELFCALI_FROM_NV), 1)
CFLAGS += -DRF_SELF_CALI_FROM_NV
endif
# mfg ram test bin flag
MFG_RAM_TEST ?=0
ifeq ($(MFG_RAM_TEST), 1)
CFLAGS += -DMFG_RAM_TEST
endif
# mfg flash test bin flag
CFG_MFG_RF_TEST ?= 0
ifeq ($(CFG_MFG_RF_TEST), 1)
CFLAGS += -DMFG_RF_TEST
endif
ifeq ($(CFG_USE_FLASH_OTP), 1)
CFLAGS += -DUSE_FLASH_OTP=1
endif

ifeq ($(WIFI_RAM_ATE), 1)
CFLAGS += -DWIFI_RAM_ATE
endif

# RF board version selection:
#   0 : ArcsD EVB (default)
#   1 : Taoyun DVT1
#   2 : Taoyun DVT2
#   3 : Haier
#   4 : Aopu module
#   5 : Haixin module
#   6 : MIDEA module
RF_BOARD_VER ?= 0
CFLAGS += -DRF_BOARD_VER=$(RF_BOARD_VER)

# Golden value configure:
# Golden value set flag
CFG_WIFI_RF_SET_GOLDEN ?= 0
CFLAGS += -DWIFI_RF_SET_GOLDEN=$(CFG_WIFI_RF_SET_GOLDEN)
# xo cap golden value
CFG_XO_CAP_GOLDEN_VAL ?= 0
CFLAGS += -DXO_CAP_GOLDEN_VAL=$(CFG_XO_CAP_GOLDEN_VAL)
# low channel power offset golden value
CFG_PWR_OFFSET_LOW_GOLDEN_VAL ?= 0
CFLAGS += -DPWR_OFFSET_LOW_GOLDEN_VAL=$(CFG_PWR_OFFSET_LOW_GOLDEN_VAL)
# Middle channel power offset golden value
CFG_PWR_OFFSET_MID_GOLDEN_VAL ?= 0
CFLAGS += -DPWR_OFFSET_MID_GOLDEN_VAL=$(CFG_PWR_OFFSET_MID_GOLDEN_VAL)
# High channel power offset golden value
CFG_PWR_OFFSET_HIGH_GOLDEN_VAL ?= 0
CFLAGS += -DPWR_OFFSET_HIGH_GOLDEN_VAL=$(CFG_PWR_OFFSET_HIGH_GOLDEN_VAL)
# DSSS RSSI offset golden value
CFG_RSSI_OFFSET_DSSS_GOLDEN_VAL ?= 0
CFLAGS += -DRSSI_OFFSET_DSSS_GOLDEN_VAL=$(CFG_RSSI_OFFSET_DSSS_GOLDEN_VAL)
# OFDM RSSI offset golden value
CFG_RSSI_OFFSET_OFDM_GOLDEN_VAL ?= 0
CFLAGS += -DRSSI_OFFSET_OFDM_GOLDEN_VAL=$(CFG_RSSI_OFFSET_OFDM_GOLDEN_VAL)

# low channel bt power offset golden value
CFG_BT_PWR_OFFSET_LOW_GOLDEN_VAL ?= 0
CFLAGS += -DBT_PWR_OFFSET_LOW_GOLDEN_VAL=$(CFG_BT_PWR_OFFSET_LOW_GOLDEN_VAL)
# Middle channel bt power offset golden value
CFG_BT_PWR_OFFSET_MID_GOLDEN_VAL ?= 0
CFLAGS += -DBT_PWR_OFFSET_MID_GOLDEN_VAL=$(CFG_BT_PWR_OFFSET_MID_GOLDEN_VAL)
# High channel bt power offset golden value
CFG_BT_PWR_OFFSET_HIGH_GOLDEN_VAL ?= 0
CFLAGS += -DBT_PWR_OFFSET_HIGH_GOLDEN_VAL=$(CFG_BT_PWR_OFFSET_HIGH_GOLDEN_VAL)

# Temperature compensation table (temp_reg_map) compile-time single-row override.
# Override individual temperature bins without rewriting the whole table.
# Uncomment one or more of the CFG_TEMP_REG_MAP_ROW_<idx> lines below (set
# idx to the row index, value to "c0,c1"). Each row is {dac_trim, ppa_att},
# both signed int8.
#
# Row index -> die temperature bin (Celsius), default board (TEMP_BOTTOM=-25, step=10):
#   ROW_0  = (-oo, -25)        ROW_1  = [-25, -15)      ROW_2  = [-15, -05)
#   ROW_3  = [-05, +05)        ROW_4  = [+05, +15)      ROW_5  = [+15, +25)
#   ROW_6  = [+25, +35)        ROW_7  = [+35, +45)      ROW_8  = [+45, +55)
#   ROW_9  = [+55, +65)        ROW_10 = [+65, +75)      ROW_11 = [+75, +85)
#   ROW_12 = [+85, +95)        ROW_13 = [+95, +105)     ROW_14 = [+105, +115)
#   ROW_15 = [+115, +125)      ROW_16 = [+125, +oo)
#
# Examples (uncomment to enable):
#CFG_TEMP_REG_MAP_ROW_3 = 0,9      # [-05, +05) bin -> {dac_trim=0, ppa_att=9}
#CFG_TEMP_REG_MAP_ROW_4 = 0,7      # [+05, +15) bin -> {0, 7}
#CFG_TEMP_REG_MAP_ROW_10 = 6,-1    # [+65, +75) bin -> {6, -1}
#
# Priority (flash > golden > compiled default):
#   NV fixzone TLV (flash) wins if present; otherwise these Makefile single-row
#   overrides act as the golden fallback on the compiled default table.
#   (temp_reg_map has no efuse source: the table is hardcoded in rf_drv.c.)
# Applied in nv_fixzone_load_rf_config() before the first POR. No-op when
# RF_BOARD_VER==2 (that board does not update the temperature compensation table).
# Note: whole-table compile-time override is intentionally NOT provided here,
# because shell brace expansion mangles "{a,b},{c,d}" values passed via -D.
# Use the NV/flash_factory_tool path or per-row overrides instead.
CFLAGS += $(foreach n,0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20,$(if $(CFG_TEMP_REG_MAP_ROW_$(n)),-DTEMP_REG_MAP_ROW_$(n)=$(CFG_TEMP_REG_MAP_ROW_$(n))))

# BT temperature compensation table (temp_reg_bt_map) compile-time single-row
# override. Same scheme as the WF table above, but each row is
# {RF_TX_ABB_TIA_RFB_BT, RF_TX_PPA_BIASL_BT}, both signed int8. Row index and
# temperature grid are identical to temp_reg_map (the two tables share tbl_idx).
# Only meaningful on RF_BOARD_VER!=2 (Taoyun DVT2 has no BT temp table); the
# firmware side is compiled out on RF_BOARD_VER==2 so these macros are ignored.
#
# Examples (uncomment to enable):
#CFG_TEMP_REG_BT_MAP_ROW_3 = 3,5     # [-05, +05) bin -> {ABB_TIA_RFB_BT=3, PPA_BIASL_BT=5}
#CFG_TEMP_REG_BT_MAP_ROW_10 = 3,7    # [+65, +75) bin -> {3, 7}
CFLAGS += $(foreach n,0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20,$(if $(CFG_TEMP_REG_BT_MAP_ROW_$(n)),-DTEMP_REG_BT_MAP_ROW_$(n)=$(CFG_TEMP_REG_BT_MAP_ROW_$(n))))



# Factory RF parameter partition base address in flash.
# The data may include: mac address, xo_cap, power offset, rssi offset, power table, ppa gain...
# The first 512 bytes hold the fixzone; self-cali NV starts at offset 1024.
# The partition size is not configured here; it defaults to
# FLASH_WF_MFG_CONF_SIZE (4096) from include/nv_config.h. The partition MUST
# be at least 4KB (one 4KB flash sector) so the fixzone and self-cali NV,
# which share the same sector, can be managed with 256B page-granularity
# erase without touching the fixzone.
CFG_FLASH_WF_MFG_CONF_BASE_ADDR ?= 0
CFLAGS += -DFLASH_WF_MFG_CONF_BASE_ADDR=$(CFG_FLASH_WF_MFG_CONF_BASE_ADDR)

# Unit test control
CFG_NV_EFUSE_UNIT_TEST ?= 0
ifeq ($(CFG_NV_EFUSE_UNIT_TEST), 1)
CFLAGS += -DCFG_NV_EFUSE_UNIT_TEST
endif

#includings and flags
CFLAGS +=  -I $(TOPDIR)/include/CMSIS \
          -I $(TOPDIR)/include/CMSIS/core \
          -I $(TOPDIR)/chip/${CHIP}/include/ \
          -I $(TOPDIR)/chip/${CHIP}/include/wifi \
          -I $(TOPDIR)/chip/${CHIP}/include/bt \
          -I $(TOPDIR)/chip/${CHIP}/include/ipc \
          -I $(TOPDIR)/chip/${CHIP}/include/utils \
          -I $(TOPDIR)/chip/${CHIP}/wcnd/include/ \
          -I $(TOPDIR)/chip/${CHIP}/wcnd/include/bt_inc/ \
          -I $(TOPDIR)/chip/${CHIP}/wcnd/ext_rf/ \
          -I $(TOPDIR)/chip/${CHIP}/btos \
          -I $(TOPDIR)/chip/${CHIP}/bsp/ \
          -I $(TOPDIR)/chip/${CHIP}/driver/spi \
          -I $(TOPDIR)/chip/${CHIP}/atcmd/ \
          -I $(TOPDIR)/chip/${CHIP}/bt_hal/ \
          -I $(TOPDIR)/chip/${CHIP}/cli_cmd/ \
          -I $(TOPDIR)/chip/${CHIP}/btos/ \
          -I $(TOPDIR)/chip/${CHIP}/btos/task/api/ \
          -I $(TOPDIR)/chip/${CHIP}/rtos/rtos_al \
          -I $(TOPDIR)/include/bsp \
          -I $(TOPDIR)/include/patch \
          -I $(TOPDIR)/src/${APP_PATH} \
          -I $(TOPDIR)/modules/nvs \
          -I $(TOPDIR)/modules/nvs/include \
          -I $(TOPDIR)/modules/rtos/include \
          -I $(TOPDIR)/modules/rtos/portable/${BUILDTOOL}/non_secure \
          -I $(TOPDIR)/include/ \
          -I $(TOPDIR)/include/luna

ifneq ($(RFCALI_MODE), 0)
CFLAGS += -I $(TOPDIR)/bt/plf/api \
          -I $(TOPDIR)/bt/plf/${CHIP}/src/arch \
          -I $(TOPDIR)/bt/plf/${CHIP}/src/arch/compiler/gnuarm \
          -I $(TOPDIR)/bt/plf/${CHIP}/src/arch/ll/gnuarm \
          -I $(TOPDIR)/bt/ip/ble/hl/api \
          -I $(TOPDIR)/bt/modules/common/api \
          -I $(TOPDIR)/chip/${CHIP}/wcnd/include/bt_inc/ \
          -I $(TOPDIR)/bt/bt_task/api \
          -I $(TOPDIR)/bt/ip/dm/btc/api \
          -I $(TOPDIR)/bt/ip/ble/ll/api
endif

include $(TOPDIR)/rules.mk

## TODO in the future may need use -O3 for timecost
##FILTERED_CFLAGS := $(filter-out -O%,$(CFLAGS))
##CFLAGS := $(FILTERED_CFLAGS) -O3
