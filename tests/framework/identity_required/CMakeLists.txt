# SPDX-License-Identifier: Apache-2.0

# The framework on native_sim with CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY on a blank volume,
# built as a product builds it: the framework is the Zephyr module of this repository, turned on by
# CONFIG_CRUX_FRAMEWORK in prj.conf. This file names no source and no include directory of the
# framework.
#
# CRUX_IDENTITY_SCENARIO, set by testcase.yaml, picks the test source: empty for a store without the
# identity, store_unusable for a credential store that cannot start (src/test_store_unusable.c),
# certificate_unread for an identity check that cannot read the store
# (src/test_certificate_unread.c).
#
# scripts/test-ssh-mbedtls.sh builds two more, which testcase.yaml does not name because they need the optional
# wolfSSL and wolfSSH modules: ssh, the same blank volume with SSH beside web management (ADR-0034), and
# ssh_first_start, its control without the option (src/test_ssh.c).

cmake_minimum_required(VERSION 3.20.0)
if(CRUX_IDENTITY_SCENARIO MATCHES "^ssh")
    set(ssh_port "${CMAKE_CURRENT_LIST_DIR}/../../../components/ssh/ports/zephyr")
    list(APPEND EXTRA_CONF_FILE "${ssh_port}/wolf-ssh.conf" "${ssh_port}/wolf-ssh-mbedtls.conf"
        "${CMAKE_CURRENT_LIST_DIR}/ssh.conf")
endif()
if(CRUX_IDENTITY_SCENARIO STREQUAL "ssh_first_start")
    list(APPEND EXTRA_CONF_FILE "${CMAKE_CURRENT_LIST_DIR}/ssh-first-start.conf")
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_identity_required_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK OR NOT CONFIG_CRUX_FRAMEWORK_MANAGEMENT
   OR NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION OR NOT CONFIG_CRUX_FRAMEWORK_CLI_SERIAL
   OR (NOT CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY
       AND NOT CRUX_IDENTITY_SCENARIO STREQUAL "ssh_first_start"))
    message(FATAL_ERROR "The identity scenario needs web management, supervision, the serial command "
                        "line and the option that requires an existing device identity")
endif()

if(CRUX_IDENTITY_SCENARIO STREQUAL "store_unusable")
    target_sources(app PRIVATE src/test_store_unusable.c)
    # crux::credential_store: the result that the wrapped start returns.
    target_link_libraries(app PRIVATE crux::framework crux::credential_store)
    # Test-only: Crux's credential store start resolves to __wrap_crux_credential_start in
    # src/test_store_unusable.c, which answers that the store is unusable. GNU ld's --wrap, as the
    # application scenario uses it.
    target_link_options(app PUBLIC -Wl,--wrap=crux_credential_start)
elseif(CRUX_IDENTITY_SCENARIO STREQUAL "certificate_unread")
    target_sources(app PRIVATE src/test_certificate_unread.c)
    # crux::tls_certificate: the result that the wrapped start returns.
    target_link_libraries(app PRIVATE crux::framework crux::tls_certificate)
    # Test-only: Crux's TLS certificate start resolves to __wrap_crux_tls_certificate_start in
    # src/test_certificate_unread.c, which answers that the store could not be read.
    target_link_options(app PUBLIC -Wl,--wrap=crux_tls_certificate_start)
elseif(CRUX_IDENTITY_SCENARIO MATCHES "^ssh")
    if(NOT CONFIG_CRUX_FRAMEWORK_SSH)
        message(FATAL_ERROR "The SSH identity scenario needs CONFIG_CRUX_FRAMEWORK_SSH")
    endif()
    target_sources(app PRIVATE src/test_ssh.c)
    target_link_libraries(app PRIVATE crux::framework crux::credential_store)
elseif(NOT CRUX_IDENTITY_SCENARIO)
    target_sources(app PRIVATE src/test_identity_required.c)
    # crux::credential_store and crux::tls_certificate: the test reads the store's state and the
    # active certificate through their public headers after the framework's start.
    target_link_libraries(app PRIVATE crux::framework crux::credential_store crux::tls_certificate)
    # Test-only: Crux's TLS certificate start resolves to __wrap_crux_tls_certificate_start in
    # src/test_identity_required.c, which records the options and the result and calls Crux's start.
    # GNU ld's --wrap, as the application scenario uses it.
    target_link_options(app PUBLIC -Wl,--wrap=crux_tls_certificate_start)
else()
    message(FATAL_ERROR "Unknown CRUX_IDENTITY_SCENARIO: ${CRUX_IDENTITY_SCENARIO}")
endif()
crux_framework_image()
