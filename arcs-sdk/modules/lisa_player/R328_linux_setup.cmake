set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(TOOLCHAIN_PATH /home/mokee/code/r328/haier-ac/prebuilt/gcc/linux-x86/arm/toolchain-sunxi-musl/toolchain)
set(STAGING_DIR /home/mokee/code/r328/haier-ac/out/cowbell-perf2_xr829/staging_dir/target)
set(CMAKE_C_COMPILER ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-g++)
set(CMAKE_AR ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-ar CACHE FILEPATH "Archiver")
set(CMAKE_LINKER ${TOOLCHAIN_PATH}/bin/arm-openwrt-linux-ld)

add_definitions(-fPIC)

set(CROSS_PLATFORM_NAME R328-LINUX)
# For Platform time.h
set(CMAKE_C_FLAGS "-DR328_PLATFORM")

# 是否支持 OGG 格式
# set(LISA_PLAYER_OGG_ENABLE yes)

# 需要编译Player Demo
set(LISA_PLAYER_DEMO yes)
# 需要测试Demo
# set(LISA_PLAYER_TEST_DEMO yes)

# 设置Decode Prepare Count
add_definitions(-DDECODE_PREPARED_COUNT=4)
# MP3解码使用miniMP3 or helix
# set(LISA_PLAYER_DECODE_MP3_TYPE minimp3)
set(LISA_PLAYER_DECODE_MP3_TYPE helix)

# # 只支持离线播放
# set(LISA_PLAYER_ONLY_OFFLINE false)