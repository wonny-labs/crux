cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_portable_networking LANGUAGES C)
# Reuse the board-qualified opt-in correction without altering upstream sources. It corrects the native
# NXP ENET MDIO driver, so it is selected by that driver and the single-core conditions of its review,
# not by a SoC or board name.
if(CONFIG_MDIO_NXP_ENET AND NOT CONFIG_SMP AND NOT CONFIG_ZERO_LATENCY_IRQS)
    include(../../../../tests/board_images/integration_probe/mdio_completion.cmake)
endif()
target_sources(app PRIVATE src/main.c ../common/client.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::sockets crux::netif)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
