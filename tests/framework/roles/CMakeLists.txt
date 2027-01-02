# SPDX-License-Identifier: Apache-2.0

# The roles of a product on native_sim (CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES, <crux/app_management.h>), built as
# a product builds them: the image defines the table, and this file names no source or include directory of
# the framework.
#
# CRUX_ROLES_SCENARIO, set by testcase.yaml, picks the case: product for a valid table, administrator for an
# image without one, invalid for a table that the framework refuses, refused_by_access for one that Access
# refuses, and template for the application of templates/product.

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_roles_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_CLI_SERIAL OR NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION
   OR NOT CONFIG_CRUX_FRAMEWORK_PREREQUISITE_ACCESS OR NOT CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG)
    message(FATAL_ERROR "The roles scenario needs the serial command line, supervision, and an application "
                        "that waits for Access and not for the watchdog")
endif()
if(CRUX_ROLES_SCENARIO STREQUAL "administrator")
    if(CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES)
        message(FATAL_ERROR "The administrator case needs an image without the roles of a product")
    endif()
elseif(NOT CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES)
    message(FATAL_ERROR "This case needs CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES")
endif()

target_sources(app PRIVATE ../common/scenario.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework)
if(CRUX_ROLES_SCENARIO STREQUAL "template")
    target_sources(app PRIVATE src/test_template.c "${ZEPHYR_CRUX_MODULE_DIR}/templates/product/app/src/app.c")
    target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/templates/product/app/src")
    target_link_libraries(app PRIVATE crux::logging)
    crux_framework_image()
    return()
endif()

target_sources(app PRIVATE src/device.c)
target_link_libraries(app PRIVATE crux::access crux::mgmt_status)
# Test-only: the session creation of Crux Access for channel adapters, which no product reaches, for
# the logins of the test. PRIVATE to this test image, as in the storage scenario.
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
if(CRUX_ROLES_SCENARIO STREQUAL "product")
    target_sources(app PRIVATE src/test_product.c src/table.c)
elseif(CRUX_ROLES_SCENARIO STREQUAL "administrator")
    target_sources(app PRIVATE src/test_administrator.c src/administrator_only.c)
elseif(CRUX_ROLES_SCENARIO STREQUAL "invalid")
    target_sources(app PRIVATE src/test_invalid.c src/administrator_only.c src/table.c)
    target_compile_definitions(app PRIVATE ROLES_INVALID=1)
elseif(CRUX_ROLES_SCENARIO STREQUAL "refused_by_access")
    target_sources(app PRIVATE src/test_refused_by_access.c src/administrator_only.c src/table.c)
    # Test-only: the start of Access resolves to __wrap_crux_access_init in src/test_refused_by_access.c.
    # GNU ld's --wrap, as the application scenario wraps the TLS start.
    target_link_options(app PUBLIC -Wl,--wrap=crux_access_init)
else()
    message(FATAL_ERROR "Unknown CRUX_ROLES_SCENARIO: ${CRUX_ROLES_SCENARIO}")
endif()
crux_framework_image()
