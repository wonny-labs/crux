# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
# The stack that Zephyr's network receive thread uses for an incoming TCP connection, on an emulated
# Cortex-M (QEMU). native_sim cannot measure it: its threads run on stacks of the host. The PSA Crypto
# provider comes from mbedtls.conf or wolfpsa.conf, projects of the crux-secure-management west group.
# The entropy device is the one of tests/native/tcp_isn.
set(tcp_isn_test "${CMAKE_CURRENT_LIST_DIR}/../../native/tcp_isn")
list(APPEND DTS_ROOT "${tcp_isn_test}")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_net_rx_stack C)
target_sources(app PRIVATE src/main.c "${tcp_isn_test}/src/test_entropy.c")
# The test builds a TCP packet with the stack's own helpers, internal headers of subsys/net/ip.
target_include_directories(app PRIVATE ${ZEPHYR_BASE}/subsys/net/ip "${tcp_isn_test}/src")
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
