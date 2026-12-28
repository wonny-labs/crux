# SPDX-License-Identifier: Apache-2.0
# Access, the credential store and the security events from the Zephyr module under CONFIG_CRUX_ACCESS, on the
# Wolf profile's PSA Crypto provider, wolfPSA over the wolfSSL module. The application compiles none of the cores:
# it names CONFIG_CRUX_ACCESS and the provider in its configuration, as a product does. Compare
# tests/native/management_module, the same route on the Mbed profile.
#
# Run it with tests/native/access_wolfpsa/run_access_wolfpsa.py, in a Linux workspace with the
# crux-secure-management west group. It builds with:
#   -DEXTRA_CONF_FILE=wolf.conf
# The image is crypto only: it has no TLS socket backend, so it needs no patched Zephyr.
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_access_wolfpsa LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This fixture is restricted to native_sim: its entropy is test-only")
endif()
if(NOT CONFIG_WOLFPSA OR CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)
    message(FATAL_ERROR "This fixture is the Wolf profile: add wolf.conf to EXTRA_CONF_FILE")
endif()
# As tests/native/management_module: the service symbol selects Thread, Sync and Time (ADR-0004 C6).
file(READ "${CMAKE_CURRENT_LIST_DIR}/prj.conf" fixture_conf)
if(fixture_conf MATCHES "CONFIG_CRUX_(THREAD|SYNC|TIME)[A-Z_]*=")
    message(FATAL_ERROR "prj.conf must not name a CONFIG_CRUX_THREAD, CONFIG_CRUX_SYNC or CONFIG_CRUX_TIME symbol: the service symbol selects them")
endif()
if(NOT CONFIG_CRUX_THREAD OR NOT CONFIG_CRUX_SYNC OR NOT CONFIG_CRUX_TIME)
    message(FATAL_ERROR "CONFIG_CRUX_ACCESS did not select Thread, Sync and Time")
endif()

target_sources(app PRIVATE src/main.c)
# The first-account call has no public header by decision (ADR-0004 section 2), so the fixture reaches the
# Access adapter directory, as tests/native/management_module does.
target_include_directories(app PRIVATE
    "${CRUX_ROOT}/components/access/include" "${CRUX_ROOT}/components/access/adapter"
    "${CRUX_ROOT}/components/credential/include" "${CRUX_ROOT}/components/credential/adapter"
    "${CRUX_ROOT}/components/security_event/include")
target_link_libraries(app PRIVATE crux::file_zephyr crux::credential_store_zephyr crux::time)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
