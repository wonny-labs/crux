# SPDX-License-Identifier: Apache-2.0
# Link only: the framework with its volume on Reliance Edge, on a partition of an eMMC beside two image
# slots, for the RT1060-EVKB Rev B, which has no eMMC. The board parts are the overlays of the base image
# (tests/framework/fixture/image). scripts/test-file-emmc-compile.sh builds it, checks what is linked and
# reports the flash and the RAM. Nothing is programmed, reset or run. The image links GPLv2 source: it is a
# test image, and nobody uploads or keeps it.
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
set(crux_base_boards "${CRUX_ROOT}/tests/framework/fixture/image/boards")
set(EXTRA_DTC_OVERLAY_FILE
    "${crux_base_boards}/mimxrt1060_evk_mimxrt1062_qspi.overlay"
    "${crux_base_boards}/net.overlay"
    "${crux_base_boards}/retained.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_reliance_link C)
# An unsatisfied Kconfig dependency only warns, which would build another image.
if(NOT CONFIG_CRUX_FRAMEWORK_FILE_AREA OR NOT CONFIG_CRUX_FILE_RELIANCE_EDGE
   OR NOT CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
    message(FATAL_ERROR "The link check needs the framework's file area on Reliance Edge, and the volume kept")
endif()
target_sources(app PRIVATE main.c)
target_link_libraries(app PRIVATE crux::framework)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
crux_framework_image()
