# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
include(${CRUX_ROOT}/tests/support/emmc_sim/emmc_sim.cmake)
list(APPEND DTS_ROOT "${CRUX_ROOT}/tests/support/emmc_sim")
# The two slots of the driver's own suite.
set(DTC_OVERLAY_FILE "${CRUX_ROOT}/tests/native/emmc_flash_disk/app.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_emmc_boot_protection C)
target_sources(app PRIVATE main.c)
target_include_directories(app PRIVATE "${CRUX_ROOT}/zephyr/drivers/flash")
crux_emmc_sim_add(app)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
