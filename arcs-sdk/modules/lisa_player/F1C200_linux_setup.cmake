set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(TOOLCHAIN_PATH /home/mokee/code/bull/toolchains/allwinner)
# set(STAGING_DIR /home/mokee/code/csk6/r528/staging_dir/target)
# 暂用R528的目录
set(STAGING_DIR /home/mokee/code/csk6/r528/staging_dir)
set(CMAKE_C_COMPILER ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-g++)
set(CMAKE_AR ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-ar CACHE FILEPATH "Archiver")
set(CMAKE_LINKER ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-ld)

add_definitions(-fPIC)

set(CROSS_PLATFORM_NAME F1C200-LINUX)
# For Platform time.h
set(CMAKE_C_FLAGS "-DLINUX_PLATFORM")
# 需要Player Demo
set(LISA_PLAYER_DEMO yes)
# 需要Player Loop Demo
# set(LISA_PLAYER_LOOP_DEMO yes)
# 需要Player Fixbug Test
# set(LISA_PLAYER_FIXBUG_TEST yes)
# 需要测试Demo
# set(LISA_PLAYER_TEST_DEMO yes)

# 设置Decode Prepare Count
add_definitions(-DDECODE_PREPARED_COUNT=4)
# 设置MBEDTLS版本, V2和V3接口不同
# add_definitions(-DMBEDTLS_V3)

# MP3解码使用miniMP3 or helix
# set(LISA_PLAYER_DECODE_MP3_TYPE minimp3)
set(LISA_PLAYER_DECODE_MP3_TYPE helix)

# 是否支持 OGG 格式
# set(LISA_PLAYER_OGG_ENABLE yes)

# 是否只支持离线播放
# set(LISA_PLAYER_ONLY_OFFLINE yes)