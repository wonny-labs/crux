# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_security_event_store_native C)
if(NOT CONFIG_BOARD_NATIVE_SIM)
  message(FATAL_ERROR "This suite is restricted to native_sim, and it operates no hardware")
endif()
if(NOT CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV)
  message(FATAL_ERROR "The LittleFS block device File provider is not selected")
endif()
# The security event core with its test hooks, and the store, over the real Zephyr Thread, Sync,
# Time and File providers. Access and Logging are not in the image: main.c answers the two calls the
# core makes to them. The store keeps its default sizes. The drain places itself at
# CONFIG_CRUX_SECURITY_EVENT_DRAIN_PRIORITY, as in a product image.
target_sources(app PRIVATE
  main.c
  ${CRUX_ROOT}/components/security_event/src/security_event.c
  ${CRUX_ROOT}/components/security_event/src/security_event_drain.c
  ${CRUX_ROOT}/components/security_event/src/security_event_fields.c
  ${CRUX_ROOT}/components/security_event/src/security_event_line.c
  ${CRUX_ROOT}/components/security_event/store/src/security_event_store.c
  ${CRUX_ROOT}/components/file/src/line_files.c)
target_include_directories(app PRIVATE
  ${CRUX_ROOT}/components/security_event/include
  ${CRUX_ROOT}/components/security_event/src
  ${CRUX_ROOT}/components/security_event/store/include
  ${CRUX_ROOT}/components/file/src
  ${CRUX_ROOT}/components/access/include
  ${CRUX_ROOT}/components/logging/include
  ${CRUX_ROOT}/components/interrupt/src)
target_link_libraries(app PRIVATE crux::file crux::file_zephyr crux::sync crux::thread crux::time
  crux_interrupt crux_service_priority_placement)
target_compile_definitions(app PRIVATE CRUX_SECURITY_EVENT_TESTING=1)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
