# SPDX-License-Identifier: Apache-2.0
# Link only: the framework as the core dump backend of Zephyr (CONFIG_CRUX_FRAMEWORK_CRASH_DUMP), for the
# RT1060-EVKB Rev B. The configuration and the board parts are those of the base image
# (tests/framework/fixture/image), with the RAM of the crash record added. The CI check
# crash-dump-board-build builds it. Nothing is programmed, reset or run.
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
set(crux_base_image "${CRUX_ROOT}/tests/framework/fixture/image")
set(EXTRA_CONF_FILE
    "${crux_base_image}/conf/base.conf"
    "${CMAKE_CURRENT_LIST_DIR}/ram_disk.conf")
# crash.overlay comes last: like retained.overlay it sets the size of OCRAM2.
set(EXTRA_DTC_OVERLAY_FILE
    "${crux_base_image}/boards/mimxrt1060_evk_mimxrt1062_qspi.overlay"
    "${crux_base_image}/boards/net.overlay"
    "${crux_base_image}/boards/management.overlay"
    "${crux_base_image}/boards/retained.overlay"
    "${CMAKE_CURRENT_LIST_DIR}/crash.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_crash_dump_link C)
# An unsatisfied Kconfig dependency only warns, which would build an image without the backend.
if(NOT CONFIG_CRUX_FRAMEWORK_CRASH_DUMP)
    message(FATAL_ERROR "The link check needs the framework's core dump backend")
endif()
target_sources(app PRIVATE main.c)
target_link_libraries(app PRIVATE crux::framework)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
crux_framework_image()
