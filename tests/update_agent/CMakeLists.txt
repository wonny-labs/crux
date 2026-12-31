# SPDX-License-Identifier: Apache-2.0
# The update agent on the Host: the checks and staging path, the transition table, and the
# power-interruption table, the negative cases, the security counter check (on and off) and the
# power-cut replay over several slot geometries, the trusted key rule, over the Host fakes of the ports and the image state contract's Host
# double; the usage-target checks and the boundary check. The fakes, the double and the private
# ports are named only by the test targets that need them. Every executable fails closed.
set(UPDATE_AGENT_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/update_agent)
set(UPDATE_AGENT_IMAGE_STATE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../components/image_state)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/CruxConsumerBoundary.cmake)
find_package(Threads REQUIRED)
# The suites of the default core expect the security counter check off; the suites with the check
# on build their own core below.
if(CRUX_UPDATE_AGENT_COUNTER)
    message(FATAL_ERROR "The update agent Host suites build the counter check both ways themselves; "
                        "configure them with CRUX_UPDATE_AGENT_COUNTER=OFF")
endif()
if(CRUX_UPDATE_AGENT_BOOT_PROTECTION)
    message(FATAL_ERROR "The update agent Host suites build the boot protection report both ways "
                        "themselves; configure them with CRUX_UPDATE_AGENT_BOOT_PROTECTION=OFF")
endif()

add_library(update_agent_test_medium STATIC harness.c medium.c
    $<TARGET_OBJECTS:crux_image_state_host>)
target_include_directories(update_agent_test_medium PUBLIC ${CMAKE_CURRENT_LIST_DIR}
    ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
    ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
target_link_libraries(update_agent_test_medium PUBLIC crux::update_agent)
target_compile_options(update_agent_test_medium PRIVATE -Wall -Wextra -Wpedantic -Werror)

foreach(suite IN ITEMS gates table power_cut negative counter_off reset_interlock previous)
    add_executable(update_agent_${suite} test_${suite}.c)
    target_link_libraries(update_agent_${suite} PRIVATE update_agent_test_medium Threads::Threads)
    target_compile_options(update_agent_${suite} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME UpdateAgent.${suite} COMMAND update_agent_${suite})
endforeach()
target_compile_definitions(update_agent_table PRIVATE _POSIX_C_SOURCE=200809L)
# The power-cut suites run twice: as they are, over a bootloader model that erases a slot it
# refuses, and with the argument "keep", over one that leaves the slot as it is.
add_test(NAME UpdateAgent.power_cut.keep COMMAND update_agent_power_cut keep)
set_tests_properties(UpdateAgent.gates UpdateAgent.table UpdateAgent.power_cut
    UpdateAgent.power_cut.keep UpdateAgent.negative UpdateAgent.counter_off
    UpdateAgent.reset_interlock UpdateAgent.previous PROPERTIES TIMEOUT 60)

# The core with the security counter check and the service functions built in
# (CRUX_UPDATE_AGENT_COUNTER, CRUX_UPDATE_AGENT_SERVICE), and the suites that run over it: the
# counter suite, and the power-cut table and the reset interlock with the check on. Each links its own copy of the medium,
# because the medium library above links the default core. The suites that call the service functions
# get the definition of crux::update_agent_service here, because they link a core of their own. The
# fuzz targets below build the check without the service functions, as an image for the field does,
# and tests/build/test_update_agent_service.py checks the real target and both options.
add_library(update_agent_core_counter STATIC ${CRUX_UPDATE_AGENT_CORE_SOURCES})
target_include_directories(update_agent_core_counter PRIVATE ${UPDATE_AGENT_DIR}/src)
target_compile_definitions(update_agent_core_counter PRIVATE CRUX_UPDATE_AGENT_COUNTER=1
    CRUX_UPDATE_AGENT_SERVICE=1)
target_link_libraries(update_agent_core_counter PUBLIC crux_update_agent_api crux_image_state_core)
target_compile_options(update_agent_core_counter PRIVATE -Wall -Wextra -Wpedantic -Werror)

foreach(suite IN ITEMS counter power_cut reset_interlock previous)
    set(target update_agent_${suite}_counter_on)
    add_executable(${target} test_${suite}.c harness.c medium.c
        $<TARGET_OBJECTS:crux_image_state_host>)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_LIST_DIR}
        ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
        ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
    target_link_libraries(${target} PRIVATE update_agent_core_counter Threads::Threads)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endforeach()
target_compile_definitions(update_agent_counter_counter_on PRIVATE CRUX_UPDATE_AGENT_SERVICE=1)
target_compile_definitions(update_agent_reset_interlock_counter_on PRIVATE
    CRUX_UPDATE_AGENT_SERVICE=1)
add_test(NAME UpdateAgent.counter COMMAND update_agent_counter_counter_on)
add_test(NAME UpdateAgent.power_cut.counter_on COMMAND update_agent_power_cut_counter_on)
add_test(NAME UpdateAgent.power_cut.counter_on.keep COMMAND update_agent_power_cut_counter_on keep)
add_test(NAME UpdateAgent.reset_interlock.counter_on
    COMMAND update_agent_reset_interlock_counter_on)
add_test(NAME UpdateAgent.previous.counter_on COMMAND update_agent_previous_counter_on)
set_tests_properties(UpdateAgent.counter UpdateAgent.power_cut.counter_on
    UpdateAgent.power_cut.counter_on.keep UpdateAgent.reset_interlock.counter_on
    UpdateAgent.previous.counter_on PROPERTIES TIMEOUT 60)

# The core with the counter check and the provisioned-product option
# (CRUX_UPDATE_AGENT_COUNTER_PROVISIONED): an empty or damaged store refuses every update, and
# provisioning refuses an empty store. A second core adds the manufacturing build
# (CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING), whose provisioning writes an empty store. The
# provisioned suite runs over both; the counter recovery suite runs over every counter core.
foreach(variant IN ITEMS provisioned manufacturing)
    set(core update_agent_core_counter_${variant})
    set(definitions CRUX_UPDATE_AGENT_COUNTER=1 CRUX_UPDATE_AGENT_COUNTER_PROVISIONED=1
        CRUX_UPDATE_AGENT_SERVICE=1)
    if(variant STREQUAL "manufacturing")
        list(APPEND definitions CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING=1)
    endif()
    add_library(${core} STATIC ${CRUX_UPDATE_AGENT_CORE_SOURCES})
    target_include_directories(${core} PRIVATE ${UPDATE_AGENT_DIR}/src)
    target_compile_definitions(${core} PRIVATE ${definitions})
    target_link_libraries(${core} PUBLIC crux_update_agent_api crux_image_state_core)
    target_compile_options(${core} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endforeach()

foreach(variant IN ITEMS counter_on provisioned manufacturing)
    if(variant STREQUAL "counter_on")
        set(core update_agent_core_counter)
        set(suites counter_recovery)
        set(definitions CRUX_UPDATE_AGENT_COUNTER=1 CRUX_UPDATE_AGENT_SERVICE=1)
    else()
        set(core update_agent_core_counter_${variant})
        set(suites counter_provisioned counter_recovery)
        set(definitions CRUX_UPDATE_AGENT_COUNTER=1 CRUX_UPDATE_AGENT_COUNTER_PROVISIONED=1
            CRUX_UPDATE_AGENT_SERVICE=1)
        if(variant STREQUAL "manufacturing")
            list(APPEND definitions CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING=1)
        endif()
    endif()
    foreach(suite IN LISTS suites)
        set(target update_agent_${suite}_${variant})
        add_executable(${target} test_${suite}.c harness.c medium.c
            $<TARGET_OBJECTS:crux_image_state_host>)
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_LIST_DIR}
            ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
            ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
        target_compile_definitions(${target} PRIVATE ${definitions})
        target_link_libraries(${target} PRIVATE ${core} Threads::Threads)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endforeach()
endforeach()
add_test(NAME UpdateAgent.counter_provisioned
    COMMAND update_agent_counter_provisioned_provisioned)
add_test(NAME UpdateAgent.counter_recovery COMMAND update_agent_counter_recovery_counter_on)
add_test(NAME UpdateAgent.counter_recovery.provisioned
    COMMAND update_agent_counter_recovery_provisioned)
add_test(NAME UpdateAgent.counter_provisioned.manufacturing
    COMMAND update_agent_counter_provisioned_manufacturing)
add_test(NAME UpdateAgent.counter_recovery.manufacturing
    COMMAND update_agent_counter_recovery_manufacturing)
set_tests_properties(UpdateAgent.counter_provisioned UpdateAgent.counter_recovery
    UpdateAgent.counter_recovery.provisioned UpdateAgent.counter_provisioned.manufacturing
    UpdateAgent.counter_recovery.manufacturing PROPERTIES TIMEOUT 60)

# The boot protection report: over a core built with CRUX_UPDATE_AGENT_BOOT_PROTECTION, and over the
# default core, which calls none of its ports.
add_library(update_agent_core_boot_protection STATIC ${CRUX_UPDATE_AGENT_CORE_SOURCES})
target_include_directories(update_agent_core_boot_protection PRIVATE ${UPDATE_AGENT_DIR}/src)
target_compile_definitions(update_agent_core_boot_protection PRIVATE
    CRUX_UPDATE_AGENT_BOOT_PROTECTION=1)
target_link_libraries(update_agent_core_boot_protection PUBLIC crux_update_agent_api
    crux_image_state_core)
target_compile_options(update_agent_core_boot_protection PRIVATE -Wall -Wextra -Wpedantic -Werror)
foreach(variant IN ITEMS on off)
    set(target update_agent_boot_protection_${variant})
    add_executable(${target} test_boot_protection.c harness.c medium.c
        $<TARGET_OBJECTS:crux_image_state_host>)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_LIST_DIR}
        ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
        ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(variant STREQUAL "on")
        target_compile_definitions(${target} PRIVATE CRUX_UPDATE_AGENT_BOOT_PROTECTION=1)
        target_link_libraries(${target} PRIVATE update_agent_core_boot_protection Threads::Threads)
    else()
        target_link_libraries(${target} PRIVATE crux::update_agent Threads::Threads)
    endif()
    add_test(NAME UpdateAgent.boot_protection.${variant} COMMAND ${target})
    set_tests_properties(UpdateAgent.boot_protection.${variant} PROPERTIES TIMEOUT 20)
endforeach()

# A cancel against the end of its attempt and the begin of the next one, over the default core and
# over the core with the security counter check. The core is compiled again with a hook after each
# atomic load, so that the suite chooses the interleaving.
foreach(variant IN ITEMS default counter_on)
    set(target update_agent_cancel_race_${variant})
    add_library(${target}_core STATIC ${CRUX_UPDATE_AGENT_CORE_SOURCES})
    target_include_directories(${target}_core PRIVATE ${UPDATE_AGENT_DIR}/src)
    target_link_libraries(${target}_core PUBLIC crux_update_agent_api crux_image_state_core)
    target_compile_options(${target}_core PRIVATE -Wall -Wextra -Wpedantic -Werror
        -include ${CMAKE_CURRENT_LIST_DIR}/atomic_load_hook.h)
    if(variant STREQUAL "counter_on")
        target_compile_definitions(${target}_core PRIVATE CRUX_UPDATE_AGENT_COUNTER=1)
    endif()
    add_executable(${target} test_cancel_race.c harness.c medium.c
        $<TARGET_OBJECTS:crux_image_state_host>)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_LIST_DIR}
        ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
        ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
    target_link_libraries(${target} PRIVATE ${target}_core Threads::Threads)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endforeach()
add_test(NAME UpdateAgent.cancel_race COMMAND update_agent_cancel_race_default)
add_test(NAME UpdateAgent.cancel_race.counter_on COMMAND update_agent_cancel_race_counter_on)
set_tests_properties(UpdateAgent.cancel_race UpdateAgent.cancel_race.counter_on
    PROPERTIES TIMEOUT 20)

# The power-cut replay, once per slot geometry, over the default core and over the core with the
# security counter check. Each geometry builds its own copy of the medium, because the medium's
# sizes are compile-time values. The values are provisional until the secure boot development plan
# fixes the slot layout: sector size, sector count, trailer size, header size, write block.
set(UPDATE_AGENT_REPLAY_GEOMETRIES
    "sector512:512:32:512:256:1"
    "sector4k:4096:8:4096:512:8"
    "emmc512:512:64:1024:512:512")
foreach(geometry IN LISTS UPDATE_AGENT_REPLAY_GEOMETRIES)
    string(REPLACE ":" ";" fields "${geometry}")
    list(GET fields 0 name)
    list(GET fields 1 sector_size)
    list(GET fields 2 sector_count)
    list(GET fields 3 trailer_size)
    list(GET fields 4 header_size)
    list(GET fields 5 write_block)
    foreach(variant IN ITEMS default counter_on)
        if(variant STREQUAL "default")
            set(target update_agent_power_cut_replay_${name})
            set(test_name UpdateAgent.power_cut_replay.${name})
            set(core crux::update_agent)
        else()
            set(target update_agent_power_cut_replay_${name}_counter_on)
            set(test_name UpdateAgent.power_cut_replay.${name}.counter_on)
            set(core update_agent_core_counter)
        endif()
        add_executable(${target} test_power_cut_replay.c harness.c medium.c
            $<TARGET_OBJECTS:crux_image_state_host>)
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_LIST_DIR}
            ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
            ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
        target_compile_definitions(${target} PRIVATE MEDIUM_SECTOR_SIZE=${sector_size}u
            MEDIUM_SECTOR_COUNT=${sector_count}u MEDIUM_TRAILER_SIZE=${trailer_size}u
            MEDIUM_HEADER_SIZE=${header_size}u REPLAY_WRITE_BLOCK=${write_block}u
            REPLAY_LABEL="${name}")
        target_link_libraries(${target} PRIVATE ${core} Threads::Threads)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
        add_test(NAME ${test_name} COMMAND ${target})
        add_test(NAME ${test_name}.keep COMMAND ${target} keep)
        set_tests_properties(${test_name} ${test_name}.keep PROPERTIES TIMEOUT 120)
    endforeach()
endforeach()

# The record encoding and the signature conversion that the Zephyr providers use. Pure functions
# of the core library; no fake is needed.
add_executable(update_agent_encoding test_encoding.c harness.c)
target_include_directories(update_agent_encoding PRIVATE ${CMAKE_CURRENT_LIST_DIR}
    ${UPDATE_AGENT_DIR}/src)
target_link_libraries(update_agent_encoding PRIVATE crux::update_agent)
target_compile_options(update_agent_encoding PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME UpdateAgent.encoding COMMAND update_agent_encoding)
set_tests_properties(UpdateAgent.encoding PROPERTIES TIMEOUT 20)

# The two-copy security counter store that the Zephyr flash-area provider uses, over a fake medium
# that cuts the power at every write and erase. Pure functions of the core library.
# The attempt record store over the same record slots, the record provider for a medium with a
# 512-byte write block, where NVS cannot run. Both suites share the fake medium.
foreach(suite IN ITEMS counter_store attempt_store)
    add_executable(update_agent_${suite} test_${suite}.c fake_slot_medium.c harness.c)
    target_include_directories(update_agent_${suite} PRIVATE ${CMAKE_CURRENT_LIST_DIR}
        ${UPDATE_AGENT_DIR}/src)
    target_link_libraries(update_agent_${suite} PRIVATE crux::update_agent)
    target_compile_options(update_agent_${suite} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME UpdateAgent.${suite} COMMAND update_agent_${suite})
    set_tests_properties(UpdateAgent.${suite} PROPERTIES TIMEOUT 60)
endforeach()

# MCUboot's security counter functions over the same store (CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE),
# with stand-ins for the headers of MCUboot and Zephyr.
add_executable(update_agent_boot_counter test_boot_counter.c fake_slot_medium.c harness.c
    ${CMAKE_CURRENT_LIST_DIR}/../../zephyr/boot/counter/security_counter_agent_store.c)
target_include_directories(update_agent_boot_counter PRIVATE ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/boot_counter_stand_ins ${UPDATE_AGENT_DIR}/src)
target_link_libraries(update_agent_boot_counter PRIVATE crux::update_agent)
target_compile_options(update_agent_boot_counter PRIVATE -Wall -Wextra -Wpedantic -Werror
    -Wno-ignored-qualifiers)
add_test(NAME UpdateAgent.boot_counter COMMAND update_agent_boot_counter)
set_tests_properties(UpdateAgent.boot_counter PROPERTIES TIMEOUT 20)

# The trusted key rule of the PSA verify provider (active and standby key, fail closed), over a fake
# verify function. A pure function of the core library.
add_executable(update_agent_keys test_keys.c harness.c)
target_include_directories(update_agent_keys PRIVATE ${CMAKE_CURRENT_LIST_DIR}
    ${UPDATE_AGENT_DIR}/src)
target_link_libraries(update_agent_keys PRIVATE crux::update_agent)
target_compile_options(update_agent_keys PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME UpdateAgent.keys COMMAND update_agent_keys)
set_tests_properties(UpdateAgent.keys PROPERTIES TIMEOUT 20)

# The progress port that the module builds on Zephyr in an image without the update commands. The one
# of an image with the commands runs in management/.
add_executable(update_agent_progress test_progress.c harness.c
    ${UPDATE_AGENT_DIR}/ports/zephyr/update_agent_progress.c
    ${UPDATE_AGENT_DIR}/../service_priority/src/service_progress.c)
target_include_directories(update_agent_progress PRIVATE ${CMAKE_CURRENT_LIST_DIR}
    ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_DIR}/../service_priority/src
    ${UPDATE_AGENT_DIR}/../service_priority/ports/zephyr/include)
target_link_libraries(update_agent_progress PRIVATE crux_update_agent_api crux::base)
target_compile_options(update_agent_progress PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME UpdateAgent.progress COMMAND update_agent_progress)
set_tests_properties(UpdateAgent.progress PROPERTIES TIMEOUT 20)

# Usage target: a C and a C++17 consumer name crux::update_agent alone, and the build asserts that
# the target carries no native include directory, definition or link requirement.
add_library(update_agent_consumer_c OBJECT consumer.c)
add_library(update_agent_consumer_cpp OBJECT consumer.cpp)
foreach(consumer IN ITEMS update_agent_consumer_c update_agent_consumer_cpp)
    target_link_libraries(${consumer} PRIVATE crux::update_agent)
    target_compile_options(${consumer} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    crux_assert_portable_consumer(${consumer})
endforeach()
set_target_properties(update_agent_consumer_cpp PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)

# A result that is ignored must warn. The probe is not a CMake target, so that no compile database
# names it: the test runs the compiler on it directly and expects that to fail.
add_test(NAME UpdateAgent.nodiscard
    COMMAND ${CMAKE_COMMAND} -DC_COMPILER=${CMAKE_C_COMPILER}
        -DINCLUDE_DIR=${UPDATE_AGENT_DIR}/include
        -DIMAGE_STATE_INCLUDE_DIR=${UPDATE_AGENT_IMAGE_STATE_DIR}/include
        -DPROBE=${CMAKE_CURRENT_LIST_DIR}/probe/nodiscard_probe.c
        -P ${CMAKE_CURRENT_LIST_DIR}/check_nodiscard.cmake)
add_test(NAME UpdateAgent.service_nodiscard
    COMMAND ${CMAKE_COMMAND} -DC_COMPILER=${CMAKE_C_COMPILER}
        -DINCLUDE_DIR=${UPDATE_AGENT_DIR}/include
        -DIMAGE_STATE_INCLUDE_DIR=${UPDATE_AGENT_IMAGE_STATE_DIR}/include
        -DPROBE=${CMAKE_CURRENT_LIST_DIR}/probe/service_nodiscard_probe.c
        -DDEFINITION=CRUX_UPDATE_AGENT_SERVICE=1
        -DFUNCTIONS=crux_update_counter_provision,crux_update_counter_recovery_check,crux_update_counter_recovery_finish
        -P ${CMAKE_CURRENT_LIST_DIR}/check_nodiscard.cmake)
set_tests_properties(UpdateAgent.nodiscard UpdateAgent.service_nodiscard PROPERTIES TIMEOUT 60)

add_test(NAME UpdateAgent.boundary
    COMMAND ${CMAKE_COMMAND} -DCOMPONENT_DIR=${UPDATE_AGENT_DIR}
        -P ${CMAKE_CURRENT_LIST_DIR}/check_boundary.cmake)
set_tests_properties(UpdateAgent.boundary PROPERTIES TIMEOUT 20)

# The security event providers of the counter check and of the boot protection report, against the recording fake of the contract.
# Both exist only when Crux builds the security event component and its tests.
if(TARGET crux_update_agent_security_events AND TARGET crux_security_event_fake)
    add_executable(update_agent_security_events test_security_events.c harness.c)
    target_include_directories(update_agent_security_events PRIVATE ${CMAKE_CURRENT_LIST_DIR}
        ${UPDATE_AGENT_DIR}/src)
    target_link_libraries(update_agent_security_events PRIVATE crux_update_agent_security_events
        crux_update_agent_boot_protection_events crux_security_event_fake crux_update_agent_api
        Threads::Threads)
    target_compile_options(update_agent_security_events PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME UpdateAgent.security_events COMMAND update_agent_security_events)
    set_tests_properties(UpdateAgent.security_events PROPERTIES TIMEOUT 20)
endif()

# The fuzz targets of the image parser, their corpus replay and the corpus check.
add_subdirectory(fuzz)

# The update commands of components/update_agent/management.
add_subdirectory(management)
