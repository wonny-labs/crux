# SPDX-License-Identifier: Apache-2.0
# The product template's configuration with web management and SSH in one image (templates/product/app/prj_web_ssh.conf,
# ADR-0034), on native_sim for clients of the host: the sockets are the host's, and the image makes the first account
# itself. Its source and devicetree are those of tests/framework/ssh. scripts/test-template-web-ssh.sh builds it and runs
# driver.py. It is no Twister scenario, because it needs the optional wolfSSL and wolfSSH modules.
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(CONF_FILE "${CRUX_ROOT}/templates/product/app/prj_web_ssh.conf" "${CMAKE_CURRENT_LIST_DIR}/native_sim.conf")
set(DTC_OVERLAY_FILE "${CRUX_ROOT}/tests/framework/ssh/app.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_web_ssh_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This image is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_MANAGEMENT OR NOT CONFIG_CRUX_FRAMEWORK_SSH)
    message(FATAL_ERROR "This image needs the framework's web management and SSH")
endif()
include("${CRUX_ROOT}/tests/native/web_https/nsos_rdhup.cmake")

# The peaks of the heaps, the key slots and the SSH stacks, which the image reports on standard output.
include("${CRUX_ROOT}/components/ssh/ports/zephyr/wolf_ssh_settings.cmake")
crux_ssh_wolf_settings()
target_compile_definitions(crux_ssh_wolf_provider PRIVATE CRUX_SSH_WOLF_TESTING=1)
set(measure_dir "${CRUX_ROOT}/tests/native/management_composition/composition")
target_sources(app PRIVATE "${CRUX_ROOT}/tests/framework/ssh/src/test_ssh.c" src/report.c
    "${measure_dir}/crux_native_management_ssh_measure.c")
target_include_directories(app PRIVATE "${measure_dir}" "${CRUX_ROOT}/components/ssh/ports/zephyr")
target_compile_definitions(app PRIVATE CRUX_SSH_WOLF_TESTING=1)
target_link_options(app PUBLIC -Wl,--wrap=psa_import_key -Wl,--wrap=psa_generate_key)
target_link_libraries(app PRIVATE crux::framework crux::access)
crux_framework_image()
