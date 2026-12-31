# SPDX-License-Identifier: Apache-2.0
# The boot protection report of the update agent in one image: the eMMC model, the MMC disk, the
# crux,flash-disk driver, the provider of the read, the agent and the log report. The configuration
# and the partitions are those of the agent's own native_sim suite (tests/update_agent/zephyr, emmc
# configuration), and prj.conf adds the option. Software evidence only: the model holds a register
# and no boot partitions.
#
# Needs the mcuboot project (crux-boot west group) and TF-PSA-Crypto (crux-secure-management west
# group), as that suite does.
cmake_minimum_required(VERSION 3.20.0)
set(repo "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(suite "${CMAKE_CURRENT_LIST_DIR}/../zephyr")
include(${repo}/tests/support/emmc_sim/emmc_sim.cmake)
list(APPEND DTS_ROOT "${repo}/tests/support/emmc_sim")
set(CONF_FILE "${suite}/prj.conf;${suite}/tf-psa-crypto.conf;${suite}/emmc.conf;${CMAKE_CURRENT_LIST_DIR}/prj.conf")
set(DTC_OVERLAY_FILE "${suite}/app.overlay;${suite}/emmc.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_update_agent_boot_protection_native LANGUAGES C)

target_sources(app PRIVATE main.c)
crux_emmc_sim_add(app)
target_include_directories(app PRIVATE ${repo}/components/image_state/src)
target_link_libraries(app PRIVATE crux::update_agent crux::update_agent_key_port)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
# As in the agent's own suite, whose CMakeLists.txt gives the reason.
zephyr_compile_definitions(MCUBOOT_BOOTUTIL_LIB_FOR_REVERT)
