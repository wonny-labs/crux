# SPDX-License-Identifier: Apache-2.0

# The update commands of a framework image on native_sim (CONFIG_CRUX_FRAMEWORK_UPDATE), on the serial
# console and the Mbed profile, over six restarts. The framework is the Zephyr module of this
# repository, turned on in prj.conf, and this file names no source of it.
#
# There is no testcase.yaml: the scenario needs MCUboot (the west group crux-boot), which the job that
# runs Twister over tests/framework does not fetch. scripts/framework/check-update-image.sh builds and
# runs it.
#
# CRUX_UPDATE_SCENARIO_CALLS_AGENT=ON adds a source that calls the update agent as product code must
# not; the build must then fail (framework/cmake/update_callers.cmake). The compile database does not
# list the source, so the check has to find it in the link.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_update_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_UPDATE OR NOT CONFIG_NATIVE_SIM_REBOOT OR CONFIG_CRUX_IMAGE_STATE_BLINFO)
    message(FATAL_ERROR "The update scenario needs the update commands and a restart of the simulated "
                        "process, and supplies the boot data itself")
endif()
if(NOT IMGTOOL)
    message(FATAL_ERROR "The update scenario needs imgtool: enable the crux-boot west group")
endif()

set(repo "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(update_suite "${repo}/tests/update_agent/zephyr")

# Four images, signed while the scenario builds, each with a throwaway key of its own: the running
# one, two updates, whose public keys are the scenario's active and standby key, and one of a key that it
# does not trust.
# The slot size is that of native_sim's slots; the header size and the load address are in prj.conf.
set(images "${CMAKE_CURRENT_BINARY_DIR}/images")
set(image_files)
foreach(image IN ITEMS running:1.0.0 update:1.1.0 foreign:1.2.0 next:1.3.0)
    string(REPLACE ":" ";" image "${image}")
    list(GET image 0 name)
    list(GET image 1 version)
    set(outputs "${images}/${name}/image.inc" "${images}/${name}/public_key.inc")
    add_custom_command(OUTPUT ${outputs}
        COMMAND ${PYTHON_EXECUTABLE} "${update_suite}/imgtool_image.py"
                --imgtool ${IMGTOOL} --header-size ${CONFIG_CRUX_FRAMEWORK_UPDATE_HEADER_SIZE}
                --load-addr ${CONFIG_CRUX_FRAMEWORK_UPDATE_LOAD_ADDRESS} --slot-size 0x69000
                --version ${version} --security-counter 1 --body-size 4096
                --image-out "${images}/${name}/image.inc" --key-out "${images}/${name}/public_key.inc"
        DEPENDS "${update_suite}/imgtool_image.py"
        COMMENT "Signing the ${name} image of the scenario with a throwaway key"
        VERBATIM)
    list(APPEND image_files ${outputs})
endforeach()
add_custom_target(crux_update_scenario_images DEPENDS ${image_files})
add_dependencies(app crux_update_scenario_images)

# model.c is the hand model of the bootloader's selection that the update agent's own suite uses.
target_sources(app PRIVATE src/test_update.c src/product.c "${update_suite}/src/model.c"
    ../common/scenario.c ../common/retained_env.c ../common/reader_role.c)
if(CRUX_UPDATE_SCENARIO_CALLS_AGENT)
    add_library(refused_call OBJECT src/refused_call.c)
    set_target_properties(refused_call PROPERTIES EXPORT_COMPILE_COMMANDS OFF)
    target_link_libraries(refused_call PRIVATE zephyr_interface crux::update_agent)
    target_sources(app PRIVATE $<TARGET_OBJECTS:refused_call>)
endif()
# Test-only include directories: the scenario supplies the boot data through the private port of the
# image state, because no bootloader runs on native_sim, and logs in through the session creation of
# Crux Access for channel adapters. No product reaches either.
target_include_directories(app PRIVATE ../common "${images}" "${update_suite}/src"
    "${repo}/components/image_state/src")
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
target_link_libraries(app PRIVATE crux::framework crux::access crux::file_service crux::update_agent
    crux::update_agent_key_port MCUBOOT_BOOTUTIL)
# bootutil with the trailer of RAM load with revert, as the update agent's own suite builds it and for
# its reason (tests/update_agent/zephyr/CMakeLists.txt).
zephyr_compile_definitions(MCUBOOT_BOOTUTIL_LIB_FOR_REVERT)
crux_framework_image()
