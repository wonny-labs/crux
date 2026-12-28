# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
# CRUX_RELIANCE_CASES picks the program: conformance (the default), layout and layout_volume_table
# (volume_layout.c), or large_file.
if(CRUX_RELIANCE_CASES STREQUAL "layout_volume_table")
  # The configuration folder as it was when the volume table gave the place of the volume. The adapter
  # then has the whole disk, by the values 0 and 0 of its options.
  set(old_config "${CMAKE_CURRENT_BINARY_DIR}/old_config")
  file(COPY "${CRUX_ROOT}/zephyr/fs/reliance_edge/config/" DESTINATION "${old_config}")
  file(READ "${old_config}/redconf.c" volume_table)
  string(REPLACE "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT" "4096" changed_table "${volume_table}")
  string(REPLACE ".ullSectorOffset = 0U" ".ullSectorOffset = 128U" changed_table "${changed_table}")
  if(NOT changed_table MATCHES "ullSectorOffset = 128U" OR NOT changed_table MATCHES "ullSectorCount = 4096")
    message(FATAL_ERROR "redconf.c does not have the volume table that this case changes")
  endif()
  file(WRITE "${old_config}/redconf.c" "${changed_table}")
  set(CRUX_RELIANCE_EDGE_CONFIG_DIR "${old_config}" CACHE PATH "The configuration of this case" FORCE)
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_file_reliance C)
if(NOT CONFIG_BOARD_NATIVE_SIM)
  message(FATAL_ERROR "This fixture operates a RAM disk on native_sim only")
endif()
if(CRUX_RELIANCE_CASES MATCHES "^layout")
  target_sources(app PRIVATE volume_layout.c)
elseif(CRUX_RELIANCE_CASES STREQUAL "large_file")
  target_sources(app PRIVATE large_file.c)
elseif(NOT CRUX_RELIANCE_CASES OR CRUX_RELIANCE_CASES STREQUAL "conformance")
  target_sources(app PRIVATE main.c ${CRUX_ROOT}/tests/file/conformance.c)
  # Faults are injected below the file system, at the disk access calls the adapter makes. The task
  # identifier service is wrapped too, to see which threads Reliance Edge asks about.
  target_link_options(app PUBLIC -Wl,--wrap=disk_access_read -Wl,--wrap=disk_access_write
    -Wl,--wrap=disk_access_ioctl -Wl,--wrap=RedOsTaskId)
else()
  message(FATAL_ERROR "Unknown CRUX_RELIANCE_CASES: ${CRUX_RELIANCE_CASES}")
endif()
target_link_libraries(app PRIVATE crux::file crux::file_zephyr)
target_include_directories(app PRIVATE ${CRUX_ROOT}/zephyr/fs/reliance_edge
  ${CRUX_ROOT}/components/file/src ${CRUX_ROOT}/components/file/ports/zephyr
  ${CRUX_ROOT}/tests/file)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
# How many option bits of the stored format, from the lowest, the Reliance Edge source of this build
# checks at a mount. The default in main.c is right for the source of the west group. The case prints
# "option bit N ...: refused" or "MOUNTED" for each of the eight bits: the number is one more than the
# highest refused bit. A lower bit that prints MOUNTED is a failure, not a smaller number.
if(DEFINED CRUX_RELIANCE_OPTION_BITS)
  if(NOT CRUX_RELIANCE_OPTION_BITS MATCHES "^[1-8]$")
    message(FATAL_ERROR "CRUX_RELIANCE_OPTION_BITS is a number from 1 to 8, not \"${CRUX_RELIANCE_OPTION_BITS}\"")
  endif()
  target_compile_definitions(app PRIVATE MASTER_OPTIONS_USED=${CRUX_RELIANCE_OPTION_BITS}U)
endif()
