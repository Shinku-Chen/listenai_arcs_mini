TOPDIR	= ../..

#lib or target you want to build: eg. LIB=libmisc.a  or TARGET=wlan
LIB		= libaudioplayer.a
TARGET	= 
LDS		= 

#libraries depend: eg. LIBS = -lbsp -ldrv -lrtos
LIBS	= -llisa_porting -lmempool -lspeexdsp
#exclude subdirs
EXDIRS	= lisa_porting third-party zephyr
EXFILES = demo/main.c
EXFILES += demo/player_demo_loop_play.c
EXFILES += demo/player_demo_seek.c
EXFILES += demo/player_test.c
EXFILES += demo/queue_buffer_test.c

# 忽略R328及R528 Track
EXFILES += track/r328_linux_track.c track/r528_linux_track.c

ifeq ($(ONLY_OFFLINE), 1)
# 仅支持离线音频播放
$(info Make Offline AudioPlayer)
EXFILES += stream/http.c stream/http_retry.c stream/dns.c
EXFILES += stream/stream.c
# CSK6没有file
# EXFILES += stream/file.c
else
$(info Make Online AudioPlayer)
# 支持在线音频播放
LIBS   += -lcoreHTTP -lhttpclient
endif

# 是否需要使用fatfs接口
# CFLAGS += -DLISA_PLAYER_FILE_FATFS

# MP3读取数据出错重试策略
CFLAGS += -D_MP3_DEMUX_ERR_DATA_RETRY_

# 使用OGG时，启动下面的配置
# CFLAGS += -D_LISA_PLAYER_OGG_ENABLE_
# LIBS	+= -logg -lvorbis
EXFILES += avformat/probe/ogg_probe.c avformat/demux/ogg_demux.c avformat/decode/ogg_decode.c

# enable mp3 decode
CFLAGS += -D_LISA_PLAYER_MP3_ENABLE_
# MP3解码使用的类型
#	1: MiniMP3解码
#	2: HELIX解码
MP3_DECODE_TYPE = 2

ifeq ($(MP3_DECODE_TYPE), 1)
# use minimp3
$(info MP3 Decode use MiniMP3)
CFLAGS += -DMINIMP3_IMPLEMENTATION
else ifeq ($(MP3_DECODE_TYPE), 2)
# use helix
$(info MP3 Decode use HELIX)
CFLAGS += -DHELIXMP3
else
$(info Unknow MP3 Decode Type)
endif

# 标记平台类型
CFLAGS += -DPLAYER_PLATFORM_FREERTOS

ifeq ($(ONLY_OFFLINE), 1)
EXFILES += avformat/probe/hls_probe.c avformat/demux/hls_demux.c avformat/decode/hls_decode.c
EXFILES += avformat/demux/hls_parse.c utils/simple_queue.c
else
CFLAGS += -D_LISA_PLAYER_HLS_ENABLE_
endif

ifeq ($(ONLY_OFFLINE), 1)
EXFILES += avformat/probe/ts_probe.c avformat/demux/ts_demux.c avformat/decode/ts_decode.c
EXFILES += avformat/demux/bitreader.c avformat/demux/tsparser.c
else
CFLAGS += -D_LISA_PLAYER_TS_ENABLE_
endif

ifeq ($(ONLY_OFFLINE), 1)
EXFILES += avformat/demux/pcm_demux.c avformat/decode/pcm_decode.c
else
CFLAGS += -D_LISA_PLAYER_PCM_ENABLE_
endif

#files want to build: eg. CSRCS=x.c  SSRCS=x.S
SUBDIR	= $(filter-out $(EXDIRS), $(shell find * -maxdepth 0 -type d))
CSRCS	= $(filter-out $(EXFILES), $(shell find $(SUBDIR) -type f -name "*.c"))
SSRCS	=
# OPTIM	= -Os

#includings and flags
CFLAGS += -Os -w -Wunused-function -funwind-tables -fcommon
CFLAGS += -DCSK6_PLATFORM
CFLAGS += -DMBEDTLS_V3
CFLAGS += -DHTTP_DO_NOT_USE_CUSTOM_CONFIG

# Demux Param
ifeq ($(ONLY_OFFLINE), 1)
CFLAGS += -DDEMUX_DATA_QUE_COUNT=20
CFLAGS += -DDEMUX_DATA_QUE_SIZE=8192
CFLAGS += -DDEMUX_DATA_TD_STACK_SIZE=4096
else
CFLAGS += -DDEMUX_DATA_QUE_COUNT=60
CFLAGS += -DDEMUX_DATA_QUE_SIZE=32768
CFLAGS += -DDEMUX_DATA_TD_STACK_SIZE=16384
endif
CFLAGS += -DDEMUX_DATA_TD_PRIORITY=10
# Release time slice for twice decode processing
CFLAGS += -DDEMUX_DATA_YIELD_MAX=2
# Decode Param
ifeq ($(ONLY_OFFLINE), 1)
CFLAGS += -DDECODE_PREPARED_COUNT=4
CFLAGS += -DDECODE_DATA_QUE_COUNT=30
CFLAGS += -DDECODE_DATA_QUE_SIZE=8192
ifeq ($(MP3_DECODE_TYPE), 1)
CFLAGS += -DDECODE_DATA_TD_STACK_SIZE=20480
else ifeq ($(MP3_DECODE_TYPE), 2)
CFLAGS += -DDECODE_DATA_TD_STACK_SIZE=10240
endif
else
CFLAGS += -DDECODE_PREPARED_COUNT=6
CFLAGS += -DDECODE_DATA_QUE_COUNT=60
CFLAGS += -DDECODE_DATA_QUE_SIZE=65536
ifeq ($(MP3_DECODE_TYPE), 1)
CFLAGS += -DDECODE_DATA_TD_STACK_SIZE=24576
else ifeq ($(MP3_DECODE_TYPE), 2)
CFLAGS += -DDECODE_DATA_TD_STACK_SIZE=10240
endif
endif
CFLAGS += -DDECODE_DATA_TD_PRIORITY=10
# Release time slice for twice decode processing
CFLAGS += -DDECODE_DATA_YIELD_MAX=0xFFFFFFFF
# Play Param
CFLAGS += -DPLAY_DATA_TD_PRIORITY=10
CFLAGS += -DPLAY_DATA_TD_STACK_SIZE=4096
# Not release time slice
CFLAGS += -DPLAY_DATA_YIELD_MAX=0xFFFFFFFF

ifeq ($(ONLY_OFFLINE), 1)
# default: 60 * 1024
CFLAGS += -DLISA_PLAYER_MEMPOOL_OTHER=10240
# default: 5 * 1024
CFLAGS += -DLISA_PLAYER_TD_STACK_SIZE=2048
# default: 2048
CFLAGS += -DCSK6_TRACK_THREAD_STACK_SIZE=1024
endif

GIT_REVISION := $(shell git show -s --pretty=format:%h)
$(info Git Revision: $(GIT_REVISION))
CFLAGS += -DGIT_REVISION="$(GIT_REVISION)"

# CFLAGS += -I$(TOPDIR)/include/audioplayer/include
CFLAGS += -Dhttp_message_needs_eof=ls_http_message_needs_eof
CFLAGS += -Dhttp_should_keep_alive=ls_http_should_keep_alive
CFLAGS += -Dhttp_parser_execute=ls_http_parser_execute
CFLAGS += -Dhttp_method_str=ls_http_method_str
CFLAGS += -Dhttp_parser_init=ls_http_parser_init
CFLAGS += -Dhttp_errno_name=ls_http_errno_name
CFLAGS += -Dhttp_errno_description=ls_http_errno_description
CFLAGS += -Dhttp_parser_parse_url=ls_http_parser_parse_url
CFLAGS += -Dhttp_parser_pause=ls_http_parser_pause
CFLAGS += -Dhttp_body_is_final=ls_http_body_is_final
CFLAGS += -Dhttp_parser_set_max_header_size=ls_http_parser_set_max_header_size
CFLAGS += -Dhttp_parser_url_init=ls_http_parser_url_init
CFLAGS += -Dhttp_errno_description=ls_http_errno_description
CFLAGS += -Dhttp_errno_name=ls_http_errno_name
CFLAGS += -Dhttp_status_str=ls_http_status_str
CFLAGS += -Dhttp_parser_settings_init=ls_http_parser_settings_init
CFLAGS += -Dhttp_parser_version=ls_http_parser_version
CFLAGS += -I./avformat
CFLAGS += -I./
CFLAGS += -I./include
CFLAGS += -I./avformat
CFLAGS += -I./avformat/probe
CFLAGS += -I./avformat/demux
CFLAGS += -I./schedule
CFLAGS += -I./schedule/track
CFLAGS += -I./stream
CFLAGS += -I./utils
CFLAGS += -I$(TOPDIR)/include
CFLAGS += -I$(TOPDIR)/include/audioplayer
CFLAGS += -I$(TOPDIR)/include/lisa_porting/lisa_common
CFLAGS += -I$(TOPDIR)/include/lisa_porting/lisa_log
CFLAGS += -I$(TOPDIR)/include/lisa_porting/lisa_os
CFLAGS += -I$(TOPDIR)/include/third-party/libogg
CFLAGS += -I$(TOPDIR)/include/third-party/libvorbis
# 使用OGG时，启动下面的配置
# CFLAGS += -I$(TOPDIR)/modules/third-party/libogg
# CFLAGS += -I$(TOPDIR)/modules/third-party/libvorbis
CFLAGS += -I$(TOPDIR)/modules/fatfs
CFLAGS += -I$(TOPDIR)/modules/third-party/coreHTTP/source/include
CFLAGS += -I$(TOPDIR)/modules/third-party/coreHTTP/source/interface
CFLAGS += -I$(TOPDIR)/modules/third-party/coreHTTP/source/dependency/3rdparty/http_parser
CFLAGS += -I$(TOPDIR)/modules/third-party/http_ssl/include
CFLAGS += -I$(TOPDIR)/modules/third-party/mp3dec/include
CFLAGS += -I$(TOPDIR)/modules/third-party/mempool/include
CFLAGS += -I$(TOPDIR)/modules/third-party/speexdsp

CFLAGS += -I $(TOPDIR)/modules/tinyusb

CFLAGS += -I$(TOPDIR)/modules/driver/private_include \
		 -I$(TOPDIR)/modules/driver/private_include/usb \
		 $(shell find $(TOPDIR)/include $(TOPDIR)/src -type d -exec echo "-I{}/ " \;)

include $(TOPDIR)/rules.mk
