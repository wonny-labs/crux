# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.28)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_syslog_tests LANGUAGES C)
target_sources(app PRIVATE src/main.c)
# The suite is the server: it implements the private transport of the output.
target_include_directories(app PRIVATE
  ../../../../components/logging/syslog/ports/zephyr ../../../../components/logging/syslog/src
  ../../../../components/logging/src)
target_link_libraries(app PRIVATE crux::syslog crux::logging_zephyr crux::time)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
