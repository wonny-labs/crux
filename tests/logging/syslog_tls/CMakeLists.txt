# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.28)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_syslog_tls_tests LANGUAGES C)
if(NOT DEFINED TEST_CERTIFICATES)
  message(FATAL_ERROR "Run scripts/test-syslog-tls.sh, which makes the certificates and starts the servers")
endif()
target_sources(app PRIVATE src/main.c)
target_include_directories(app PRIVATE "${TEST_CERTIFICATES}")
target_link_libraries(app PRIVATE crux::syslog crux::time wolfSSL)
# test_k makes the socket refuse to send.
target_link_options(app PUBLIC "LINKER:--wrap=z_impl_zsock_sendto")
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
