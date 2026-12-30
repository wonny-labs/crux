# SPDX-License-Identifier: Apache-2.0
# The network settings service on the real Access core and the real Configuration service, over the
# fake Configuration provider, a fake apply port and a recording event port. All of these exist only
# when Crux builds its own tests. The Configuration service is compiled here, as its own suites do, so
# that a save waits 50 ms for the service lock and not the 5 s of a product, and this service waits
# 400 ms for a busy service, not the seconds of a product.
find_package(Threads REQUIRED)

add_library(network_settings_test_logic STATIC ${CRUX_NETWORK_SETTINGS_SOURCES}
    ../../components/config_service/src/config_service.c)
target_include_directories(network_settings_test_logic PUBLIC
    ../../components/network_settings/src ../../components/config_service/src)
target_compile_definitions(network_settings_test_logic PUBLIC CRUX_NETWORK_SETTINGS_TESTING=1
    CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=50u CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS=400u
    CRUX_NETWORK_SETTINGS_BUSY_STEP_MS=10u)
target_link_libraries(network_settings_test_logic PUBLIC crux_network_settings_api
    crux_access_test_composition crux_config_service_fake_events crux::sync crux::thread
    crux::configuration Threads::Threads)
target_compile_options(network_settings_test_logic PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(network_settings_test_fixture OBJECT net_test.c fake_port.c)
target_include_directories(network_settings_test_fixture PUBLIC . ../configuration)
target_link_libraries(network_settings_test_fixture PUBLIC network_settings_test_logic)
target_compile_options(network_settings_test_fixture PRIVATE -Wall -Wextra -Wpedantic -Werror)

function(crux_network_settings_suite suite)
    add_executable(network_settings_${suite} ${suite}.c $<TARGET_OBJECTS:network_settings_test_fixture>)
    target_link_libraries(network_settings_${suite} PRIVATE network_settings_test_fixture
        crux_configuration_fake_provider)
    target_compile_options(network_settings_${suite} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    target_compile_definitions(network_settings_${suite} PRIVATE _GNU_SOURCE)
    add_test(NAME NetworkSettings.${suite} COMMAND network_settings_${suite})
    set_tests_properties(NetworkSettings.${suite} PROPERTIES TIMEOUT 240)
endfunction()

foreach(suite IN ITEMS validation boot service power_loss foreign_save busy concurrency lock_faults)
    crux_network_settings_suite(${suite})
endforeach()
# The address loop of the validation suite goes round the 32-bit range many times, nearly 500 million
# steps, and passed the limit of 240 s on a loaded machine. -O1 shortens it and keeps every step and
# the sanitizers. The rest is processor time, so it also gets a longer limit.
set_tests_properties(NetworkSettings.validation PROPERTIES TIMEOUT 600)
target_compile_options(network_settings_validation PRIVATE -O1)
set_source_files_properties(../../components/network_settings/src/network_settings_check.c
    PROPERTIES COMPILE_OPTIONS -O1)
target_compile_definitions(network_settings_validation PRIVATE
    NETWORK_VECTORS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/validation-vectors.tsv")
target_link_options(network_settings_foreign_save PRIVATE
    -Wl,--wrap=crux_config_service_try_update)
target_link_options(network_settings_lock_faults PRIVATE -Wl,--wrap=crux_mutex_lock)

# The worker as a Zephyr image builds it, with its placement and its progress reports, which the test
# records in place of components/service_priority.
add_executable(network_settings_progress progress.c net_test.c fake_port.c
    ${CRUX_NETWORK_SETTINGS_SOURCES} ../../components/config_service/src/config_service.c)
target_include_directories(network_settings_progress PRIVATE . ../configuration
    ../../components/network_settings/src ../../components/config_service/src
    ../../components/service_priority/src ../../components/service_priority/ports/zephyr/include)
target_compile_definitions(network_settings_progress PRIVATE CRUX_NETWORK_SETTINGS_TESTING=1
    CRUX_SERVICE_PRIORITY_PLACEMENT=1 CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=1000u
    CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS=1000u CRUX_NETWORK_SETTINGS_BUSY_STEP_MS=10u _GNU_SOURCE)
target_link_libraries(network_settings_progress PRIVATE crux_network_settings_api
    crux_access_test_composition crux_config_service_fake_events crux_configuration_fake_provider
    crux::sync crux::thread crux::configuration Threads::Threads)
target_compile_options(network_settings_progress PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
add_test(NAME NetworkSettings.progress COMMAND network_settings_progress)
# scripts/test-network-settings.sh runs every NetworkSettings suite and builds the targets that it
# names, of which this is none: the busy suite brings it.
add_dependencies(network_settings_busy network_settings_progress)
set_tests_properties(NetworkSettings.progress PROPERTIES TIMEOUT 60)

# The service as an image with DHCP builds it, over the same fixture and a fake DHCP port.
add_executable(network_settings_dhcp dhcp.c net_test.c fake_port.c ${CRUX_NETWORK_SETTINGS_SOURCES}
    ../../components/config_service/src/config_service.c)
target_include_directories(network_settings_dhcp PRIVATE . ../configuration
    ../../components/network_settings/src ../../components/config_service/src)
target_compile_definitions(network_settings_dhcp PRIVATE CRUX_NETWORK_SETTINGS_TESTING=1
    CRUX_NETWORK_SETTINGS_DHCP=1 CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=50u
    CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS=400u CRUX_NETWORK_SETTINGS_BUSY_STEP_MS=10u _GNU_SOURCE)
target_link_libraries(network_settings_dhcp PRIVATE crux_network_settings_api
    crux_access_test_composition crux_config_service_fake_events crux_configuration_fake_provider
    crux::sync crux::thread crux::configuration Threads::Threads)
target_compile_options(network_settings_dhcp PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
add_test(NAME NetworkSettings.dhcp COMMAND network_settings_dhcp)
set_tests_properties(NetworkSettings.dhcp PROPERTIES TIMEOUT 240)
# As the progress suite: scripts/test-network-settings.sh builds it with the boot suite.
add_dependencies(network_settings_boot network_settings_dhcp)

# The second interface, as an image with it builds the service, with DHCP and without it, and the
# suite of DHCP on the first interface once more in such an image.
function(crux_network_settings_second_suite suite source)
    add_executable(network_settings_${suite} ${source} net_test.c fake_port.c fake_second_port.c
        ${CRUX_NETWORK_SETTINGS_SOURCES} ${CRUX_NETWORK_SETTINGS_SECOND_SOURCES}
        ../../components/config_service/src/config_service.c)
    target_include_directories(network_settings_${suite} PRIVATE . ../configuration
        ../../components/network_settings/src ../../components/config_service/src)
    target_compile_definitions(network_settings_${suite} PRIVATE CRUX_NETWORK_SETTINGS_TESTING=1
        CRUX_NETWORK_SETTINGS_SECOND=1 CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=50u
        CRUX_NETWORK_SETTINGS_BUSY_WAIT_MS=400u CRUX_NETWORK_SETTINGS_BUSY_STEP_MS=10u _GNU_SOURCE
        ${ARGN})
    target_link_libraries(network_settings_${suite} PRIVATE crux_network_settings_api
        crux_access_test_composition crux_config_service_fake_events crux_configuration_fake_provider
        crux::sync crux::thread crux::configuration Threads::Threads)
    target_compile_options(network_settings_${suite} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME NetworkSettings.${suite} COMMAND network_settings_${suite})
    set_tests_properties(NetworkSettings.${suite} PROPERTIES TIMEOUT 240)
    # As the progress suite: scripts/test-network-settings.sh builds it with the boot suite.
    add_dependencies(network_settings_boot network_settings_${suite})
endfunction()
crux_network_settings_second_suite(second second.c CRUX_NETWORK_SETTINGS_DHCP=1)
crux_network_settings_second_suite(second_static second.c)
crux_network_settings_second_suite(dhcp_second dhcp.c CRUX_NETWORK_SETTINGS_DHCP=1)

# On the no-provider port, as a composition selects it while no Configuration provider exists.
add_executable(network_settings_no_provider no_provider.c
    $<TARGET_OBJECTS:network_settings_test_fixture>)
target_link_libraries(network_settings_no_provider PRIVATE network_settings_test_fixture
    crux_configuration_no_provider)
target_compile_options(network_settings_no_provider PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
add_test(NAME NetworkSettings.no_provider COMMAND network_settings_no_provider)
set_tests_properties(NetworkSettings.no_provider PROPERTIES TIMEOUT 60)

# On the apply port that applies nothing, which a composition links by name, in place of the fake one.
add_library(network_settings_test_fixture_no_apply OBJECT net_test.c fake_port.c)
target_include_directories(network_settings_test_fixture_no_apply PUBLIC . ../configuration)
target_compile_definitions(network_settings_test_fixture_no_apply PRIVATE NET_TEST_REAL_APPLY_PORT=1)
target_link_libraries(network_settings_test_fixture_no_apply PUBLIC network_settings_test_logic)
target_compile_options(network_settings_test_fixture_no_apply PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_executable(network_settings_no_apply no_apply.c
    $<TARGET_OBJECTS:network_settings_test_fixture_no_apply>
    $<TARGET_OBJECTS:crux_network_settings_no_apply>)
target_link_libraries(network_settings_no_apply PRIVATE network_settings_test_fixture_no_apply
    crux_configuration_fake_provider)
target_compile_options(network_settings_no_apply PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
target_compile_definitions(network_settings_no_apply PRIVATE _GNU_SOURCE)
add_test(NAME NetworkSettings.no_apply COMMAND network_settings_no_apply)
set_tests_properties(NetworkSettings.no_apply PROPERTIES TIMEOUT 60)

# Every public declaration must also compile for a C++ consumer.
add_library(network_settings_cpp_headers OBJECT cpp_headers.cpp)
target_link_libraries(network_settings_cpp_headers PRIVATE crux_network_settings_api)
target_compile_options(network_settings_cpp_headers PRIVATE -Wall -Wextra -Wpedantic -Werror)

# The recovery command on the real registry, with the scripted access control of the command line suites.
if(TARGET cli_test_scripted)
    add_executable(network_settings_cli cli.c ${CRUX_NETWORK_SETTINGS_SOURCES}
        ../../components/network_settings/src/network_settings_cli.c
        ../../components/config_service/src/config_service.c)
    target_include_directories(network_settings_cli PRIVATE ../../components/network_settings/src
        ../../components/config_service/src ../configuration)
    target_compile_definitions(network_settings_cli PRIVATE CRUX_NETWORK_SETTINGS_TESTING=1
        CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=50u _GNU_SOURCE)
    target_link_libraries(network_settings_cli PRIVATE cli_test_scripted crux_network_settings_api
        crux_config_service_fake_events crux_configuration_fake_provider crux::configuration
        crux::sync crux::thread Threads::Threads)
    target_compile_options(network_settings_cli PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME NetworkSettings.cli COMMAND network_settings_cli)
    set_tests_properties(NetworkSettings.cli PROPERTIES TIMEOUT 60)

    # The same commands in an image with DHCP.
    add_executable(network_settings_cli_dhcp cli_dhcp.c ${CRUX_NETWORK_SETTINGS_SOURCES}
        ../../components/network_settings/src/network_settings_cli.c
        ../../components/config_service/src/config_service.c)
    target_include_directories(network_settings_cli_dhcp PRIVATE ../../components/network_settings/src
        ../../components/config_service/src ../configuration)
    target_compile_definitions(network_settings_cli_dhcp PRIVATE CRUX_NETWORK_SETTINGS_TESTING=1
        CRUX_NETWORK_SETTINGS_DHCP=1 CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=50u _GNU_SOURCE)
    target_link_libraries(network_settings_cli_dhcp PRIVATE cli_test_scripted
        crux_network_settings_api crux_config_service_fake_events crux_configuration_fake_provider
        crux::configuration crux::sync crux::thread Threads::Threads)
    target_compile_options(network_settings_cli_dhcp PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME NetworkSettings.cli_dhcp COMMAND network_settings_cli_dhcp)
    set_tests_properties(NetworkSettings.cli_dhcp PROPERTIES TIMEOUT 60)
    add_dependencies(network_settings_cli network_settings_cli_dhcp)

    # The same commands in an image with a second interface, and with DHCP.
    add_executable(network_settings_cli_second cli_second.c ${CRUX_NETWORK_SETTINGS_SOURCES}
        ${CRUX_NETWORK_SETTINGS_SECOND_SOURCES}
        ../../components/network_settings/src/network_settings_cli.c
        ../../components/config_service/src/config_service.c)
    target_include_directories(network_settings_cli_second PRIVATE
        ../../components/network_settings/src ../../components/config_service/src ../configuration)
    target_compile_definitions(network_settings_cli_second PRIVATE CRUX_NETWORK_SETTINGS_TESTING=1
        CRUX_NETWORK_SETTINGS_DHCP=1 CRUX_NETWORK_SETTINGS_SECOND=1
        CRUX_CONFIG_SERVICE_SAVE_WAIT_MS=50u _GNU_SOURCE)
    target_link_libraries(network_settings_cli_second PRIVATE cli_test_scripted
        crux_network_settings_api crux_config_service_fake_events crux_configuration_fake_provider
        crux::configuration crux::sync crux::thread Threads::Threads)
    target_compile_options(network_settings_cli_second PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME NetworkSettings.cli_second COMMAND network_settings_cli_second)
    set_tests_properties(NetworkSettings.cli_second PROPERTIES TIMEOUT 60)
    add_dependencies(network_settings_cli network_settings_cli_second)
endif()
