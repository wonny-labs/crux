cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_networking_integration LANGUAGES C ASM)
target_sources(app PRIVATE src/main.c src/hostname_probe.c src/assembly_probe.S
    ../networking/stack_scenario.c ../networking/runtime_port.c
    ../../samples/networking/echo_client/common/client.c)
target_include_directories(app PRIVATE ../networking ../../samples/networking/echo_client/common)
target_link_libraries(app PRIVATE crux::sockets crux::netif)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
