# SPDX-License-Identifier: Apache-2.0

# The framework on native_sim on the Wolf profile, with SSH: the command line over SSH and SFTP
# (CONFIG_CRUX_FRAMEWORK_SSH). Built as a product builds it: the framework is the Zephyr module of this
# repository, turned on in prj.conf, and wolf.conf adds the Wolf profile. run_ssh.py drives the image
# with the OpenSSH client of the host. This file names no source and no include directory of the
# framework. No CI job runs this scenario: it has no testcase.yaml, and the CI job that runs Twister
# over tests/framework builds with the Mbed modules only. Run it by hand on Linux (run_ssh.py).

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_ssh_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK OR NOT CONFIG_CRUX_FRAMEWORK_ACCESS OR NOT CONFIG_CRUX_FRAMEWORK_SSH)
    message(FATAL_ERROR "The SSH scenario needs the framework with Access and SSH: build it with wolf.conf")
endif()
if(CONFIG_MBEDTLS OR CONFIG_CRUX_FRAMEWORK_MANAGEMENT)
    message(FATAL_ERROR "The SSH scenario runs on the Wolf profile with web management off")
endif()

target_sources(app PRIVATE src/test_ssh.c)
target_link_libraries(app PRIVATE crux::framework)
crux_framework_image()
