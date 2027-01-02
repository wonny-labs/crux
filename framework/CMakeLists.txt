# SPDX-License-Identifier: Apache-2.0

# The optional framework, added by the crux module (zephyr/CMakeLists.txt). With CONFIG_CRUX_FRAMEWORK on
# it builds:
#   - crux::framework, a CMake alias target (a target name, not a C++ namespace) of the interface
#     target crux_framework_api, that gives the interface headers of framework/include/ (<crux/framework.h>,
#     <crux/app.h>, <crux/app_management.h>), and that an image links to its target app;
#   - the library crux_framework, with the portable core (framework/src) and the
#     sources of the adapter zone (framework/ports/zephyr) of the services the build turns on;
#   - the library crux_framework_compose of the composition zone (framework/compose), linked by the framework
#     library only, so that no other target gets the composition interfaces of Crux from it. One exception:
#     the one of the serial console is also linked to crux_framework, for the record of the framework's commands
#     (framework/compose/CMakeLists.txt), and a product links it to the target of its own record file.
# The boundary check (scripts/framework/check_boundary.py) reads the includes of these trees; this file adds
# no include path to them beyond the interface headers, and a source includes the headers of the
# core with a relative quoted path.
#
# crux_framework_image() is defined whatever the configuration, and an image calls it
# from its own CMakeLists.txt: the route table and the packaged page of web management belong to the
# image's target app, because Crux generates the route table for the target that compiles the route
# sources, in that target's directory scope.

function(crux_framework_image)
    if(NOT CONFIG_CRUX_FRAMEWORK)
        message(FATAL_ERROR "crux_framework_image() needs CONFIG_CRUX_FRAMEWORK")
    endif()
    if(CONFIG_CRUX_FRAMEWORK_MANAGEMENT)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/management/management.cmake")
        # The generated route table includes <crux/web.h>, so the target that compiles it links the
        # public target of the web API, as the management configuration of app/ does.
        target_link_libraries(app PRIVATE crux::web)
        # A key made from a test source means nothing, so a board image refuses one. The
        # native_sim simulator has only its test source, and only the tests run there.
        if(NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
            include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/management/entropy.cmake")
        endif()
    endif()
endfunction()

if(CONFIG_CRUX_FRAMEWORK)
    get_filename_component(crux_framework_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

    include("${crux_framework_root}/framework/cmake/update.cmake")
    crux_framework_update_check()
    include("${crux_framework_root}/framework/cmake/reset_input.cmake")
    crux_framework_reset_input_check()
    if(CONFIG_CRUX_UPDATE_AGENT)
        include("${crux_framework_root}/framework/cmake/update_callers.cmake")
    endif()

    add_library(crux_framework_api INTERFACE)
    target_include_directories(crux_framework_api INTERFACE "${crux_framework_root}/framework/include")
    # The test-only <crux/framework_test.h> holds the fault injection controls of the native_sim
    # scenarios, so only an image built with them gets its directory (Crux CONTRIBUTING.md: test
    # controls stay outside public include roots).
    if(CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION)
        target_include_directories(crux_framework_api INTERFACE "${crux_framework_root}/framework/test/include")
    endif()
    add_library(crux::framework ALIAS crux_framework_api)
    # <crux/app_management.h> takes the Crux types of Access and of the status and configuration
    # services, so an image that includes it gets their public headers.
    if(CONFIG_CRUX_FRAMEWORK_ACCESS)
        target_link_libraries(crux_framework_api INTERFACE crux::access crux::mgmt_status crux::config_service)
    endif()

    zephyr_library_named(crux_framework)
    zephyr_library_sources(
        "${crux_framework_root}/framework/src/framework.c"
        "${crux_framework_root}/framework/src/startup.c")
    zephyr_library_compile_options(-Wall -Wextra -Werror)
    zephyr_library_link_libraries(crux_framework_api crux::time crux::logging)

    if(NOT KERNEL_VERSION_STRING)
        message(FATAL_ERROR "The framework reports the Zephyr version to the status service, "
                            "and the build gave none (KERNEL_VERSION_STRING)")
    endif()

    if(CONFIG_CRUX_FRAMEWORK_ACCESS)
        zephyr_library_sources(
            "${crux_framework_root}/framework/src/configuration_close.c"
            "${crux_framework_root}/framework/src/management_policy.c"
            "${crux_framework_root}/framework/src/reset_erase.c"
            "${crux_framework_root}/framework/src/root_clear.c"
            "${crux_framework_root}/framework/src/service_progress.c")
        # The roles of the product, whose table the image defines (<crux/app_management.h>).
        if(CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES)
            zephyr_library_sources("${crux_framework_root}/framework/src/product_roles.c")
        endif()
        zephyr_library_compile_definitions(
            CRUX_FRAMEWORK_PLATFORM_VERSION="zephyr-${KERNEL_VERSION_STRING}"
            CRUX_FRAMEWORK_PROJECT_VERSION="crux-framework")
        add_subdirectory("${crux_framework_root}/framework/compose" crux_framework_compose)
        # crux::security_event: the framework's own events (framework/src/framework_events.h).
        zephyr_library_link_libraries(crux_framework_compose crux::security_event)
    endif()

    # The reset record, in every image that mounts the volume of a device with its partition, and the
    # reset input.
    if(CONFIG_CRUX_FRAMEWORK_RESET_RECORD)
        zephyr_library_sources(
            "${crux_framework_root}/framework/src/reset_record.c"
            "${crux_framework_root}/framework/src/reset_report.c"
            "${crux_framework_root}/framework/ports/zephyr/reset_zephyr.c")
    endif()
    if(CONFIG_CRUX_FRAMEWORK_RESET_INPUT)
        zephyr_library_sources(
            "${crux_framework_root}/framework/src/reset_hold.c"
            "${crux_framework_root}/framework/src/reset_input.c")
    endif()
    # The choice of the command modules, over the public command table of Crux (<crux/cli.h>), and the same
    # rules for the build check of the commands.
    if(CONFIG_CRUX_FRAMEWORK_CLI_SERIAL)
        zephyr_library_sources("${crux_framework_root}/framework/src/cli_modules.c")
        zephyr_library_link_libraries(crux::cli)
        include("${crux_framework_root}/framework/cmake/cli_commands.cmake")
    endif()

    if(CONFIG_CRUX_FRAMEWORK_TIME_SYNC)
        zephyr_library_sources(
            "${crux_framework_root}/framework/src/time_sync.c"
            "${crux_framework_root}/framework/src/time_sync_policy.c"
            "${crux_framework_root}/framework/ports/zephyr/time_sync_zephyr.c")
        if(CONFIG_CRUX_SECURITY_EVENT)
            zephyr_library_link_libraries(crux::security_event)
        endif()
    endif()

    # Health supervision: the portable rules (boot record, supervision, states), the framework's
    # copy of the retained region, and the adapter zone's supervisor thread, retained region and
    # fatal error handler, and the application contract with its thread. The image identity is the
    # commit of this repository, the commit of the application's repository (the product's, whose
    # update may change only its application code) and the hash of the resolved configuration
    # without its comment lines and with the workspace directory mapped, so another image or another
    # configuration clears the boot counter, and the same sources and configuration built at another
    # path give the same image (project-specific workaround: the specification asks for an
    # identifier of the image and names no source for it; uncommitted changes do not change the
    # identity).
    if(CONFIG_CRUX_FRAMEWORK_SUPERVISION)
        zephyr_library_sources(
            "${crux_framework_root}/framework/src/app_commands.c"
            "${crux_framework_root}/framework/src/app_contract.c"
            "${crux_framework_root}/framework/src/app_requests.c"
            "${crux_framework_root}/framework/src/app_restart.c"
            "${crux_framework_root}/framework/src/boot_record.c"
            "${crux_framework_root}/framework/src/device_state.c"
            "${crux_framework_root}/framework/src/recovery.c"
            "${crux_framework_root}/framework/src/service_alarm.c"
            "${crux_framework_root}/framework/src/supervision.c"
            "${crux_framework_root}/framework/ports/zephyr/app_zephyr.c"
            "${crux_framework_root}/framework/ports/zephyr/fatal_zephyr.c"
            "${crux_framework_root}/framework/ports/zephyr/retained_zephyr.c"
            "${crux_framework_root}/framework/ports/zephyr/supervisor_zephyr.c")
        if(CONFIG_CRUX_FRAMEWORK_ACCESS)
            zephyr_library_sources("${crux_framework_root}/framework/ports/zephyr/storage_worker_zephyr.c")
        endif()
        if(CONFIG_CRUX_FRAMEWORK_CRASH_RECORD)
            zephyr_library_sources(
                "${crux_framework_root}/framework/src/crash_record.c"
                "${crux_framework_root}/framework/ports/zephyr/crash_area_zephyr.c")
        endif()
        if(CONFIG_CRUX_FRAMEWORK_CRASH_DUMP)
            zephyr_library_sources("${crux_framework_root}/framework/ports/zephyr/crash_zephyr.c")
        endif()
        zephyr_library_link_libraries(crux::system)
        # The network's health comes from Crux NetIf where the image has it (section 4.7).
        if(CONFIG_CRUX_NETIF)
            zephyr_library_link_libraries(crux::netif)
        endif()
        # A start prerequisite or runtime dependency on a service that the build leaves out fails
        # the build (section 7.1). Kconfig only warns about an assignment whose dependency is not
        # met, so the symbols have no dependency and the check is here, as Crux's testcases turn an
        # unsatisfied dependency into an error in CMake.
        set(crux_framework_services
            "NETWORK:CRUX_NETIF:network (Crux NetIf)"
            "STORAGE:CRUX_FRAMEWORK_ACCESS:storage (the framework's Access service)"
            "ACCESS:CRUX_FRAMEWORK_ACCESS:Access (the framework's Access service)"
            "CONFIGURATION:CRUX_FRAMEWORK_ACCESS:configuration (the framework's Access service)"
            "TIME:CRUX_FRAMEWORK_TIME_SYNC:time synchronisation"
            "WEB:CRUX_FRAMEWORK_MANAGEMENT:web management"
            "CLI:CRUX_FRAMEWORK_CLI_SERIAL:the serial command line")
        foreach(entry IN LISTS crux_framework_services)
            string(REPLACE ":" ";" parts "${entry}")
            list(GET parts 0 service)
            list(GET parts 1 needed)
            list(GET parts 2 words)
            foreach(kind PREREQUISITE DEPENDENCY)
                if(CONFIG_CRUX_FRAMEWORK_${kind}_${service} AND NOT CONFIG_${needed})
                    message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_${kind}_${service} needs ${words}, "
                                        "which this build leaves out (CONFIG_${needed} is not set)")
                endif()
            endforeach()
        endforeach()
        # The network settings service: the portable rules, and what the image must not set.
        if(CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS)
            include("${crux_framework_root}/framework/cmake/network_settings.cmake")
            crux_framework_network_settings_check()
            zephyr_library_sources("${crux_framework_root}/framework/src/network_settings_start.c")
            zephyr_library_link_libraries(crux::network_settings)
            if(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)
                zephyr_library_sources("${crux_framework_root}/framework/src/network_second_start.c")
            endif()
        endif()
        # The crash records as files on the volume.
        if(CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE)
            zephyr_library_sources("${crux_framework_root}/framework/src/crash_store.c")
            zephyr_library_link_libraries(crux::file)
        endif()
        # The log files on the volume: their start, their settings and their end.
        if(CONFIG_CRUX_FRAMEWORK_LOG_FILE)
            zephyr_library_sources("${crux_framework_root}/framework/src/log_file_start.c")
            zephyr_library_link_libraries(crux::log_file crux::file)
        endif()
        find_package(Git QUIET)
        set(crux_framework_commit "unknown")
        if(GIT_FOUND)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${crux_framework_root}" rev-parse HEAD
                OUTPUT_VARIABLE crux_framework_commit OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET RESULT_VARIABLE crux_framework_git_result)
            if(NOT crux_framework_git_result EQUAL 0)
                set(crux_framework_commit "unknown")
            endif()
        endif()
        set(crux_framework_application_commit "unknown")
        if(GIT_FOUND)
            execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${APPLICATION_SOURCE_DIR}" rev-parse HEAD
                OUTPUT_VARIABLE crux_framework_application_commit OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET RESULT_VARIABLE crux_framework_git_result)
            if(NOT crux_framework_git_result EQUAL 0)
                set(crux_framework_application_commit "unknown")
            endif()
        endif()
        # The configuration hash of crux-firmware-identity-v2, so that the image is the same when built at
        # another path (framework/cmake/image_identity.cmake).
        include("${crux_framework_root}/framework/cmake/image_identity.cmake")
        crux_framework_configuration_hash(crux_framework_config_hash "${crux_framework_root}" "${DOTCONFIG}" "${WEST_TOPDIR}")
        zephyr_library_compile_definitions(
            CRUX_FRAMEWORK_IMAGE_ID_TEXT="${crux_framework_commit}-${crux_framework_application_commit}-${crux_framework_config_hash}")
        if(CONFIG_CRUX_FRAMEWORK_REBOOT)
            zephyr_library_sources(
                "${crux_framework_root}/framework/src/factory_reset.c"
                "${crux_framework_root}/framework/src/reboot_policy.c"
                "${crux_framework_root}/framework/ports/zephyr/reboot_zephyr.c")
            zephyr_library_link_libraries(crux::reboot)
            if(CONFIG_CRUX_FRAMEWORK_ALARM_RESET)
                zephyr_library_sources("${crux_framework_root}/framework/src/alarm_reset.c")
            endif()
        endif()
        # The update agent: its start and its interlock with a restart, and the health check of a new image.
        if(CONFIG_CRUX_FRAMEWORK_UPDATE)
            zephyr_library_sources("${crux_framework_root}/framework/src/update_start.c")
            zephyr_library_link_libraries(crux::update_agent)
            if(CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM)
                zephyr_library_sources(
                    "${crux_framework_root}/framework/src/image_trial.c"
                    "${crux_framework_root}/framework/src/update_trial.c")
            endif()
        endif()
        if(CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION)
            if(NOT CONFIG_BOARD_NATIVE_SIM)
                message(FATAL_ERROR "fault injection is for the native_sim scenarios only")
            endif()
            zephyr_library_sources("${crux_framework_root}/framework/src/fault_injection.c")
        endif()
    endif()
endif()
