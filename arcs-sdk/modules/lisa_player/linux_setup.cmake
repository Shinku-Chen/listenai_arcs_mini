set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(CMAKE_C_COMPILER gcc)
set(CMAKE_CXX_COMPILER g++)
set(CMAKE_AR ar CACHE FILEPATH "Archiver")
set(CMAKE_LINKER ld)

add_definitions(-fPIC)

# set(CROSS_PLATFORM_NAME LINUX)
# For Platform time.h
set(CMAKE_C_FLAGS "-DLINUX_PLATFORM")

# 是否支持 OGG 格式
# set(LISA_PLAYER_OGG_ENABLE yes)

# 需要编译Player Demo
set(LISA_PLAYER_DEMO yes)
# 需要测试Demo
# set(LISA_PLAYER_TEST_DEMO yes)

# MP3解码使用miniMP3 or helix
# set(LISA_PLAYER_DECODE_MP3_TYPE minimp3)
set(LISA_PLAYER_DECODE_MP3_TYPE helix)