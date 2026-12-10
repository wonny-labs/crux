# SPDX-License-Identifier: Apache-2.0
# The update agent's ZMS record provider (CONFIG_CRUX_UPDATE_AGENT_RECORD_ZMS), linked through the
# agent's Zephyr library as a composition links it, on native_sim/native/64: the record partition
# on the flash-disk driver over the eMMC model (512-byte write block, explicit erase), or on the
# flash simulator built without explicit erase (configuration ramlike), or on a partition of two
# erase pages (configuration twopage). The agent itself is not started. Software evidence only: no
# board, no eMMC device.
#
# Needs the mcuboot project (crux-boot west group) and TF-PSA-Crypto (crux-secure-management west
# group), which the agent's library links; scripts/test-update-agent-native.sh runs it.
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
include(${CRUX_ROOT}/tests/support/emmc_sim/emmc_sim.cmake)
list(APPEND DTS_ROOT "${CRUX_ROOT}/tests/support/emmc_sim")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_update_agent_zms_record LANGUAGES C)

target_sources(app PRIVATE src/main.c)
crux_emmc_sim_add(app)
# The private record port, the record codec and the providers' composition header, as the
# native_sim suite of the agent names them.
target_include_directories(app PRIVATE
    ${CRUX_ROOT}/components/image_state/src
    ${CRUX_ROOT}/components/update_agent/src
    ${CRUX_ROOT}/components/update_agent/ports/zephyr)
target_link_libraries(app PRIVATE crux::update_agent)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
# A failing delete and an erase that leaves data, for one case of src/main.c. GNU ld's --wrap, as
# Zephyr's own native-based tests use it (tests/bsim/bluetooth/host/iso/frag).
target_link_options(app PUBLIC -Wl,--wrap=zms_delete -Wl,--wrap=flash_area_erase)
