LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)

# 模块名称必须定义，要求唯一且不包含空格
LOCAL_MODULE := liblisa_player

# optional: 模块不会安装到rootfs
# 实际使用时要注释此行
LOCAL_MODULE_TAGS := optional

# 源文件列表 - 使用find命令获取所有.c文件
LISA_PLAYER_SRC_PATH := $(LOCAL_PATH)/avformat \
						$(LOCAL_PATH)/schedule \
						$(LOCAL_PATH)/stream \
						$(LOCAL_PATH)/utils


LISA_PLAYER_SRC_FILES := $(shell find $(LISA_PLAYER_SRC_PATH)/.)
LISA_PLAYER_SRC_FILES := $(LISA_PLAYER_SRC_FILES:$(LISA_PLAYER_SRC_PATH)/./%=$(LISA_PLAYER_SRC_PATH)/%)
LISA_PLAYER_SRC_FILES := $(filter %.cpp %.c,$(LISA_PLAYER_SRC_FILES))
LISA_PLAYER_SRC_FILES := $(LISA_PLAYER_SRC_FILES:$(LOCAL_PATH)/%=%)

LOCAL_SRC_FILES += $(LISA_PLAYER_SRC_FILES)
LOCAL_SRC_FILES += track/sv822d_track.c

# 头文件路径列表
LOCAL_C_INCLUDES := $(shell find apps/lamp/server/cmcc_vchat/include -type d) \
					$(shell find frameworks/media/hal/include -type d)

LOCAL_C_INCLUDES += \
					$(LOCAL_PATH)/include \
					$(LOCAL_PATH)/avformat \
					$(LOCAL_PATH)/avformat/decode \
					$(LOCAL_PATH)/avformat/demux \
					$(LOCAL_PATH)/avformat/probe \
					$(LOCAL_PATH)/schedule \
					$(LOCAL_PATH)/schedule/track \
					$(LOCAL_PATH)/stream \
					$(LOCAL_PATH)/utils

LOCAL_C_INCLUDES += \
					$(LOCAL_PATH)/../third-party/mp3dec/include \
					$(LOCAL_PATH)/../third-party/mempool/include \
					$(LOCAL_PATH)/../third-party/speexdsp \
					$(LOCAL_PATH)/../third-party/coreHTTP/source/include \
					$(LOCAL_PATH)/../third-party/coreHTTP/source/interface \
					$(LOCAL_PATH)/../third-party/coreHTTP/source/dependency/3rdparty/http_parser \
					$(LOCAL_PATH)/../third-party/http_ssl/include


LOCAL_C_INCLUDES += \
					$(LOCAL_PATH)/../../include/porting/lisa_os \
					$(LOCAL_PATH)/../../include/porting/lisa_log \
					$(LOCAL_PATH)/../../include/porting/lisa_common \
					$(LOCAL_PATH)/../../include/porting/queue

# 注释此行如果你希望保留符号和调试信息
#LOCAL_STRIP_MODULE := false

GIT_REVISION := $(shell cd $(LOCAL_PATH) && git show -s --pretty=format:%h)
$(info Git Revision: $(GIT_REVISION))

# C编译器选项 - 基于原Makefile的CFLAGS
LOCAL_CFLAGS := \
	-g \
	-Wall \
	-Os \
	-fpermissive \
	-DHAVE_CONFIG_H \
	-DCLI_SUPPORT=1 \
	-w \
	-funwind-tables \
	-std=c++11 \
	-fno-strict-aliasing \
	-fprefetch-loop-arrays \
	-DLISA_PLATFORM_TRACK \
	-DSV822D_PLATFORM \
	-DLINUX_PLATFORM \
	-D_MP3_DEMUX_ERR_DATA_RETRY_ \
	-D_LISA_PLAYER_MP3_ENABLE_ \
	-D_LISA_PLAYER_PCM_ENABLE_ \
	-DHELIXMP3 \
	-DHTTP_DO_NOT_USE_CUSTOM_CONFIG \
	-DGIT_REVISION=\"$(GIT_REVISION)\"

# C++编译器选项
LOCAL_CPPFLAGS := 

# 链接器选项
# 如果需要引用sysroot中的库，请在此指定，例如引用pthread和math
# LOCAL_LDFLAGS := -lpthread -lm
LOCAL_LDFLAGS := -Wl,-Bdynamic -lmbedtls -lmbedcrypto -lmbedx509
LOCAL_LDFLAGS += -llisa_porting -lhttp_ssl -lcoreHTTP -lmp3dec -lmempool -lspeexdsp -lasound

# 依赖的静态库
LOCAL_STATIC_LIBRARIES :=

# 依赖的动态库
LOCAL_SHARED_LIBRARIES :=

include $(BUILD_SHARED_LIBRARY)
