# SPDX-License-Identifier: Apache-2.0

# A factory reset of the framework on native_sim, beside the boot data of the device: the two image
# slots, the stored minimum and the attempt record of the update agent, each on a partition of its own
# of one eMMC. README.md lists what the reset erases and what it keeps.
#
# The devicetree, the volume helpers and the base configuration are those of
# tests/framework/persistent_volume. The image also links private sources of the update agent.

cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
set(crux_volume "${CRUX_ROOT}/tests/framework/persistent_volume")
set(CONF_FILE "${crux_volume}/prj.conf" "${crux_volume}/log_file.conf" "${CMAKE_CURRENT_LIST_DIR}/prj.conf")
set(DTC_OVERLAY_FILE "${crux_volume}/app.overlay")
include("${CRUX_ROOT}/tests/support/emmc_sim/emmc_sim.cmake")
list(APPEND DTS_ROOT "${CRUX_ROOT}/tests/support/emmc_sim")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_factory_reset_boot_data_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_REBOOT OR NOT CONFIG_CRUX_FRAMEWORK_LOG_FILE OR NOT CONFIG_SETTINGS_FILE)
    message(FATAL_ERROR "The scenario needs the framework's reboot service, the file log and the settings file")
endif()

target_sources(app PRIVATE src/test_factory_reset.c "${crux_volume}/src/volume_disk.c")
target_include_directories(app PRIVATE "${crux_volume}/src")

# The update agent's own stores of the minimum and the attempt record, without the agent: it needs
# MCUboot, which an ordinary workspace does not have.
set(crux_agent "${CRUX_ROOT}/components/update_agent")
target_sources(app PRIVATE
    "${crux_agent}/src/update_agent_attempt_store.c"
    "${crux_agent}/src/update_agent_counter_store.c"
    "${crux_agent}/src/update_agent_record_codec.c"
    "${crux_agent}/ports/zephyr/update_agent_counter_flash.c"
    "${crux_agent}/ports/zephyr/update_agent_record_flash.c")
target_include_directories(app PRIVATE "${crux_agent}/include" "${crux_agent}/src" "${crux_agent}/ports/zephyr"
    "${crux_agent}/ports/zephyr/include" "${CRUX_ROOT}/components/image_state/include")
target_compile_definitions(app PRIVATE CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH_NATIVE_UNIT=4096
    CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH_NATIVE_UNIT=4096)

# Test-only: the login, which only a channel adapter makes in a product, the call behind the factory reset
# command, and the format of the credential store.
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
target_include_directories(app PRIVATE "${CRUX_ROOT}/framework/src"
    "${CRUX_ROOT}/components/credential/adapter" "${CRUX_ROOT}/components/credential/src")
# The reset itself ends in the test, which then cuts the power of the eMMC model.
target_link_options(app PUBLIC -Wl,--wrap=crux_system_reset)
crux_emmc_sim_add(app)
target_link_libraries(app PRIVATE crux::framework crux::file crux::access crux::credential_store crux::system
    crux::reboot crux::log_file crux::logging)
crux_framework_image()
