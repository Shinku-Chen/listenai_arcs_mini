cmake_minimum_required(VERSION 3.16)
project(test_lwip_checksum_selection C)
set(CMAKE_C_STANDARD 99)
list(APPEND CMAKE_PREFIX_PATH "/usr/local/lib/cmake")
find_package(unity REQUIRED)
add_executable(tests test_lwip_checksum_selection.c)
target_include_directories(tests PRIVATE
    ../../test/utils/unity_config
    ../../chip/arcs/include
    ../../chip/arcs/lwip/port/include)
target_link_libraries(tests PRIVATE unity::framework)
enable_testing()
add_test(NAME test_lwip_checksum_selection COMMAND tests)
