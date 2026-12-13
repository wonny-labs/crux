# SPDX-License-Identifier: Apache-2.0

# Start-up with the Ethernet link down on native_sim: the network configuration lines of the base
# image (tests/framework/fixture/image/conf/base.conf) on Zephyr's loopback interface, whose carrier
# the test turns off before Zephyr's network configuration library runs. The test checks that
# main() is not delayed and that the static address is usable. It needs no source of this
# repository.

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_link_down_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim")
endif()

target_sources(app PRIVATE src/test_link_down.c)
