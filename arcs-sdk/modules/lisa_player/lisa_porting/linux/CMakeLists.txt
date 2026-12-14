cmake_minimum_required(VERSION 3.5.0)
project(lisa_porting)

# Build lisa_porting
file(GLOB_RECURSE LISA_OS_SRC "./src/lisa_os/*.c")
file(GLOB_RECURSE LISA_LOG_SRC "./src/lisa_log/*.c")
file(GLOB_RECURSE QUEUE_SRC "./src/queue/*.c")

include_directories(./include/queue)
include_directories(./include/lisa_os)
include_directories(./include/lisa_log)
include_directories(./include/lisa_common)

add_library(
    ${PROJECT_NAME} STATIC
    ${LISA_OS_SRC}
    ${LISA_LOG_SRC}
    ${QUEUE_SRC}
)

target_link_libraries(
    ${PROJECT_NAME}
    pthread
)

# install(TARGETS ${PROJECT_NAME} ARCHIVE DESTINATION lib)
install(DIRECTORY ./include DESTINATION include/lisa_porting)