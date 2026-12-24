cmake_minimum_required(VERSION 3.20)
project(aes67_daemon C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/W4 /WX /D_CRT_SECURE_NO_WARNINGS /DWIN32_LEAN_AND_MEAN)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /SUBSYSTEM:CONSOLE")
else()
    add_compile_options(-Wall -Wextra -Werror -std=c11 -D_CRT_SECURE_NO_WARNINGS)
endif()

add_subdirectory(vendor/cjson)

add_executable(aes67-daemon
    src/main.c
    src/config.c
    src/log.c
    src/ring_buffer.c
    src/audio.c
    src/rtp.c
    src/rtcp.c
    src/net.c
    src/ptp.c
    src/clock.c
    src/discovery.c
    src/control.c
    src/control_tcp.c
)

target_link_libraries(aes67-daemon PRIVATE cJSON ws2_32 iphlpapi)
target_include_directories(aes67-daemon PRIVATE src vendor/cjson)

enable_testing()
add_executable(test_config tests/test_config.c src/config.c src/log.c)
target_link_libraries(test_config PRIVATE cJSON ws2_32 iphlpapi)
target_include_directories(test_config PRIVATE src vendor/cjson)
add_test(NAME test_config COMMAND test_config)

add_executable(test_ring_buffer tests/test_ring_buffer.c src/ring_buffer.c)
target_link_libraries(test_ring_buffer PRIVATE ws2_32 iphlpapi)
target_include_directories(test_ring_buffer PRIVATE src vendor/cjson)
add_test(NAME test_ring_buffer COMMAND test_ring_buffer)

add_executable(test_rtp tests/test_rtp.c src/rtp.c)
target_link_libraries(test_rtp PRIVATE ws2_32 iphlpapi)
target_include_directories(test_rtp PRIVATE src vendor/cjson)
add_test(NAME test_rtp COMMAND test_rtp)

add_executable(test_rtcp tests/test_rtcp.c src/rtcp.c)
target_link_libraries(test_rtcp PRIVATE ws2_32 iphlpapi)
target_include_directories(test_rtcp PRIVATE src vendor/cjson)
add_test(NAME test_rtcp COMMAND test_rtcp)

add_executable(test_clock tests/test_clock.c src/clock.c src/ptp.c)
target_link_libraries(test_clock PRIVATE ws2_32 iphlpapi)
target_include_directories(test_clock PRIVATE src vendor/cjson)
add_test(NAME test_clock COMMAND test_clock)

add_executable(test_control_tcp tests/test_control_tcp.c src/control_tcp.c src/control.c)
target_link_libraries(test_control_tcp PRIVATE ws2_32 iphlpapi)
target_include_directories(test_control_tcp PRIVATE src vendor/cjson)
add_test(NAME test_control_tcp COMMAND test_control_tcp)

add_executable(test_discovery tests/test_discovery.c src/discovery.c)
target_link_libraries(test_discovery PRIVATE ws2_32 iphlpapi)
target_include_directories(test_discovery PRIVATE src vendor/cjson)
add_test(NAME test_discovery COMMAND test_discovery)
