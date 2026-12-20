# SPDX-License-Identifier: Apache-2.0
# The update agent on native_sim over the real providers: MCUboot's bootutil library for the image
# state, flash areas on Zephyr's flash simulator for the staging slot, NVS or record slots for the attempt record and
# TF-PSA-Crypto for the digest and the signature. No bootloader runs on native_sim, so the suite
# supplies the boot data and a hand model of the bootloader's select and erase rules between two
# simulated boots (src/model.c). Software evidence only (ADR-0005): it says nothing about a board.
#
# Needs the mcuboot project (crux-boot west group) and TF-PSA-Crypto (crux-secure-management west
# group); scripts/test-update-agent-native.sh runs it. The counter configuration adds the security
# counter check (CONFIG_CRUX_UPDATE_AGENT_COUNTER) with a fake counter store (src/counter_store.c).
#
# The emmc configuration (testcase.yaml) puts the slots on Crux's eMMC model through the
# crux,flash-disk driver (emmc.overlay, emmc.conf); the binding and the model come from
# tests/support/emmc_sim, as in tests/native/emmc_flash_disk. The emmc_counter_store configuration
# adds the counter store, the attempt record and a data partition on the same model
# (emmc_counter_store.overlay, emmc_counter_store.conf).
cmake_minimum_required(VERSION 3.20.0)
set(repo "${CMAKE_CURRENT_LIST_DIR}/../../..")
include(${repo}/tests/support/emmc_sim/emmc_sim.cmake)
list(APPEND DTS_ROOT "${repo}/tests/support/emmc_sim")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_update_agent_native LANGUAGES C)

target_sources(app PRIVATE src/main.c src/image.c src/model.c src/composition.c src/flash_cut.c)
# The counter store: the suite's RAM fake, or the flash-area provider on the eMMC model with the
# suite's helpers over it and the data partition beside it (emmc_counter_store configuration).
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER AND CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH)
  target_sources(app PRIVATE src/counter_store_flash.c src/data_partition.c)
elseif(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
  target_sources(app PRIVATE src/counter_store.c)
endif()
if(CONFIG_CRUX_EMMC_SIM)
  crux_emmc_sim_add(app)
endif()
# The private ports and the providers' composition header, as the Host suites name them, and the
# version vectors of case V1 (tests/image_state/version_vectors.h) for case V2.
target_include_directories(app PRIVATE src
    ${repo}/components/image_state/src
    ${repo}/components/update_agent/src
    ${repo}/components/update_agent/ports/zephyr
    ${repo}/tests/image_state)
target_link_libraries(app PRIVATE crux::update_agent MCUBOOT_BOOTUTIL)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
# Build bootutil, the image state provider and the suite as an application of RAM load with revert
# builds them: with MCUBOOT_BOOTUTIL_LIB_FOR_REVERT, so boot_set_next is the revert variant. A real
# application gets the define from mcuboot_config.h when Zephyr selects
# CONFIG_MCUBOOT_BOOTUTIL_LIB_FOR_REVERT for CONFIG_MCUBOOT_BOOTLOADER_MODE_RAM_LOAD_WITH_REVERT.
# That mode cannot be selected here: Zephyr's dfu/boot/mcuboot.c then reads the running slot through
# blinfo_lookup(), which reads the boot information a bootloader leaves in retained memory, and no
# bootloader runs on native_sim.
zephyr_compile_definitions(MCUBOOT_BOOTUTIL_LIB_FOR_REVERT)
