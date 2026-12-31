# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.28)
# scripts/test-logging.sh gives Crux as the only module, so the file systems are added here, from the
# places where the west manifest puts them.
if(DEFINED ZEPHYR_MODULES)
  foreach(module IN ITEMS littlefs fatfs)
    get_filename_component(path "$ENV{ZEPHYR_BASE}/../modules/fs/${module}" ABSOLUTE)
    if(NOT EXISTS "${path}/zephyr/module.yml" AND NOT EXISTS "${path}/zephyr/CMakeLists.txt")
      message(FATAL_ERROR "This suite needs the west module ${module} at ${path}")
    endif()
    list(APPEND ZEPHYR_EXTRA_MODULES "${path}")
  endforeach()
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_log_file_tests LANGUAGES C)
target_sources(app PRIVATE src/main.c)
# crux::log_file alone gives what a composition needs; crux::file_zephyr binds the root.
target_link_libraries(app PRIVATE crux::log_file crux::logging_zephyr crux::file_zephyr crux::time)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
# Holds or fails the storage below the file system, counts the File calls of the file log, and makes
# Zephyr's count of waiting messages too low.
target_link_options(app PUBLIC -Wl,--wrap=disk_access_write,--wrap=crux_file_write
  -Wl,--wrap=crux_file_sync,--wrap=crux_file_close,--wrap=z_impl_log_buffered_cnt)
