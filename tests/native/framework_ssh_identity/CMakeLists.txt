# SPDX-License-Identifier: Apache-2.0
# tests/framework/identity_required with SSH beside web management, on Mbed TLS with wolfCrypt for SSH (ADR-0034): the
# same framework image on the same blank volume. It is not a Twister scenario of tests/framework, because it needs the
# optional wolfSSL and wolfSSH modules. scripts/test-ssh-mbedtls.sh builds and runs it, twice: as it is, and with
# CRUX_IDENTITY_FIRST_START=ON, its control.
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(base_dir "${CRUX_ROOT}/tests/framework/identity_required")
set(ssh_port_dir "${CRUX_ROOT}/components/ssh/ports/zephyr")
set(CONF_FILE "${base_dir}/prj.conf")
set(DTC_OVERLAY_FILE "${base_dir}/app.overlay")
list(APPEND EXTRA_CONF_FILE "${ssh_port_dir}/wolf-ssh.conf" "${ssh_port_dir}/wolf-ssh-mbedtls.conf"
    "${CMAKE_CURRENT_LIST_DIR}/prj.conf")
option(CRUX_IDENTITY_FIRST_START "The control: the first start may make the device identity" OFF)
if(CRUX_IDENTITY_FIRST_START)
    list(APPEND EXTRA_CONF_FILE "${CMAKE_CURRENT_LIST_DIR}/first-start.conf")
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_ssh_identity_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This image is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_MANAGEMENT OR NOT CONFIG_CRUX_FRAMEWORK_SSH)
    message(FATAL_ERROR "This image needs the framework's web management and SSH")
endif()
if((CRUX_IDENTITY_FIRST_START AND CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY)
   OR (NOT CRUX_IDENTITY_FIRST_START AND NOT CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY))
    message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY is on, except in the control")
endif()
target_sources(app PRIVATE src/test_ssh.c)
target_link_libraries(app PRIVATE crux::framework crux::credential_store)
crux_framework_image()
