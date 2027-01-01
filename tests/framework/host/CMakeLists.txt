# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20)
project(crux_framework_host_tests C)

option(WORKLOAD_SANITIZE "Build with the address and undefined-behaviour sanitizers" OFF)
# The coverage of criterion 41: --coverage, read by gcovr in scripts/coverage-host.sh, which holds
# the one coverage gate of the repository (tests/suites.md#test-coverage).
option(CRUX_HOST_COVERAGE "Build with coverage instrumentation" OFF)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(CRUX_HOST_COVERAGE)
    # Atomic counter updates: crux_framework_service_progress_test runs threads, and plain
    # updates from several threads can leave negative counts that gcovr refuses (GCC manual,
    # -fprofile-update). Clang 18 accepts the option too (the coverage-host job builds with it).
    add_compile_options(--coverage -O0 -fprofile-update=atomic)
    add_link_options(--coverage)
endif()

if(WORKLOAD_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)
enable_testing()

# The time synchronisation policy of the framework: ISO C only, so it builds here without Crux or Zephyr
# headers. The glue that calls the Crux Time authority and the adapter that calls Zephyr's SNTP
# library are not built on the host.
add_executable(crux_framework_time_sync_policy_test test_time_sync_policy.c ../../../framework/src/time_sync_policy.c)
target_include_directories(crux_framework_time_sync_policy_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_time_sync_policy_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME time_sync_policy COMMAND crux_framework_time_sync_policy_test)

# The rounds of time synchronisation over that policy, against fakes of the port and of Crux Time: the
# health that they leave. The settings are test values.
add_executable(crux_framework_time_sync_test test_time_sync.c ../../../framework/src/time_sync.c
    ../../../framework/src/time_sync_policy.c ../../../components/time/src/time_types.c)
target_include_directories(crux_framework_time_sync_test PRIVATE ../../../framework/src
    ../../../components/base/include ../../../components/logging/include
    ../../../components/time/include)
target_compile_definitions(crux_framework_time_sync_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_TIME_SERVER="192.0.2.1" CONFIG_CRUX_FRAMEWORK_TIME_INTERVAL_S=16
    CONFIG_CRUX_FRAMEWORK_TIME_TIMEOUT_MS=600 CONFIG_CRUX_FRAMEWORK_TIME_STALE_AGE_S=60
    CONFIG_CRUX_FRAMEWORK_TIME_THRESHOLD_MS=100 CONFIG_CRUX_FRAMEWORK_TIME_MAX_STEP_MS=5000)
target_compile_options(crux_framework_time_sync_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME time_sync COMMAND crux_framework_time_sync_test)

# The startup step table and the role policy of web management: ISO C only, so they build here
# without Crux or Zephyr headers.
add_executable(crux_framework_startup_test test_startup.c ../../../framework/src/startup.c)
target_include_directories(crux_framework_startup_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_startup_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME startup COMMAND crux_framework_startup_test)

add_executable(crux_framework_management_policy_test test_management_policy.c ../../../framework/src/management_policy.c)
target_include_directories(crux_framework_management_policy_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_management_policy_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME management_policy COMMAND crux_framework_management_policy_test)

# The roles of a product, over the public type (<crux/app_management.h>).
add_executable(crux_framework_product_roles_test test_product_roles.c
    ../../../framework/src/product_roles.c ../../../framework/src/management_policy.c)
target_include_directories(crux_framework_product_roles_test PRIVATE ../../../framework/src
    ../../../framework/include ../../../components/access/include
    ../../../components/config_service/include ../../../components/configuration/include
    ../../../components/mgmt_status/include ../../../components/system/include
    ../../../components/base/include)
target_compile_options(crux_framework_product_roles_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME product_roles COMMAND crux_framework_product_roles_test)

# The factory reset of a root's directory, against a fake storage port in the test.
add_executable(crux_framework_root_clear_test test_root_clear.c ../../../framework/src/root_clear.c)
target_include_directories(crux_framework_root_clear_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_root_clear_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME root_clear COMMAND crux_framework_root_clear_test)

# The reset record: its two copies on a medium in the test, which can fail and lose its power.
add_executable(crux_framework_reset_record_test test_reset_record.c ../../../framework/src/reset_record.c)
target_include_directories(crux_framework_reset_record_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_reset_record_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME reset_record COMMAND crux_framework_reset_record_test)

# The hold rule of the reset input: ISO C only.
add_executable(crux_framework_reset_hold_test test_reset_hold.c ../../../framework/src/reset_hold.c)
target_include_directories(crux_framework_reset_hold_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_reset_hold_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME reset_hold COMMAND crux_framework_reset_hold_test)

# The order in which a factory reset removes what is on the volume.
add_executable(crux_framework_reset_erase_test test_reset_erase.c ../../../framework/src/reset_erase.c)
target_include_directories(crux_framework_reset_erase_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_reset_erase_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME reset_erase COMMAND crux_framework_reset_erase_test)

# The factory reset by the physical input, over the record and the hold rule above. Each case is a child
# process, so the program uses POSIX fork().
add_executable(crux_framework_reset_input_test test_reset_input.c ../../../framework/src/reset_input.c
    ../../../framework/src/reset_hold.c ../../../framework/src/reset_record.c)
target_include_directories(crux_framework_reset_input_test PRIVATE ../../../framework/src
    ../../../framework/include ../../../components/logging/include ../../../components/base/include)
target_compile_definitions(crux_framework_reset_input_test PRIVATE _DEFAULT_SOURCE
    CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S=10)
target_compile_options(crux_framework_reset_input_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
if(APPLE)
    # child_exit.h names a function that only a coverage build has. Apple's linker needs to be told.
    target_link_options(crux_framework_reset_input_test PRIVATE -Wl,-U,___gcov_dump)
endif()
add_test(NAME reset_input COMMAND crux_framework_reset_input_test)

# The check of the record at a start, its report and its guard of the volume.
add_executable(crux_framework_reset_report_test test_reset_report.c ../../../framework/src/reset_report.c
    ../../../framework/src/reset_record.c)
target_include_directories(crux_framework_reset_report_test PRIVATE ../../../framework/src
    ../../../components/logging/include ../../../components/security_event/include
    ../../../components/access/include ../../../components/base/include)
target_compile_definitions(crux_framework_reset_report_test PRIVATE CONFIG_CRUX_FRAMEWORK_RESET_RECORD=1)
target_compile_options(crux_framework_reset_report_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME reset_report COMMAND crux_framework_reset_report_test)

# The retained region, the reset classification, the boot counter and safe mode of the framework's
# health supervision: ISO C only. The glue that reads the reset cause and the retained region is not
# built on the host.
add_executable(crux_framework_boot_record_test test_boot_record.c ../../../framework/src/boot_record.c)
target_include_directories(crux_framework_boot_record_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_boot_record_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME boot_record COMMAND crux_framework_boot_record_test)

# The crash record: ISO C only, over an area in the test that a reset can cut at every byte.
add_executable(crux_framework_crash_record_test test_crash_record.c ../../../framework/src/crash_record.c)
target_include_directories(crux_framework_crash_record_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_crash_record_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME crash_record COMMAND crux_framework_crash_record_test)

# The framework's copy of the retained region over the rules above (recovery.h), against a fake
# retained port in the test. recovery.c includes <crux/system.h> for its reset cause flags only;
# fakes/ gives those flags, as the host build has no Crux tree.
add_executable(crux_framework_recovery_test test_recovery.c ../../../framework/src/recovery.c
    ../../../framework/src/boot_record.c)
target_include_directories(crux_framework_recovery_test PRIVATE ../../../framework/src fakes)
target_compile_options(crux_framework_recovery_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME recovery COMMAND crux_framework_recovery_test)

# Faults before startup step 1 and the first cause of a boot. Each boot is a child process, so the
# program uses POSIX fork() and a shared mapping.
add_executable(crux_framework_recovery_early_test test_recovery_early.c ../../../framework/src/recovery.c
    ../../../framework/src/boot_record.c)
target_include_directories(crux_framework_recovery_early_test PRIVATE ../../../framework/src fakes)
target_compile_definitions(crux_framework_recovery_early_test PRIVATE _DEFAULT_SOURCE)
target_compile_options(crux_framework_recovery_early_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME recovery_early COMMAND crux_framework_recovery_early_test)

# The fatal error handler of the adapter zone over the real recovery.c: fatal_stand_in/ holds what it
# needs of the Zephyr headers. One program per value of CONFIG_CRUX_FRAMEWORK_FATAL_RESET.
foreach(end reset halt)
    set(target crux_framework_fatal_handler_${end}_test)
    add_executable(${target} test_fatal_handler.c ../../../framework/ports/zephyr/fatal_zephyr.c
        ../../../framework/src/recovery.c ../../../framework/src/boot_record.c)
    target_include_directories(${target} PRIVATE fatal_stand_in fakes ../../../framework/src)
    target_compile_definitions(${target} PRIVATE CONFIG_THREAD_NAME=1
        CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD=3 CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT=2
        CRUX_FRAMEWORK_IMAGE_ID_TEXT="host-test")
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME fatal_handler_${end} COMMAND ${target})
endforeach()
target_compile_definitions(crux_framework_fatal_handler_reset_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_FATAL_RESET=1)

# The core dump backend and the fatal error handler with the crash record, over the real crash_record.c
# and recovery.c. crash_stand_in/ holds what the two need of the Zephyr headers.
add_executable(crux_framework_crash_dump_test test_crash_dump.c
    ../../../framework/ports/zephyr/crash_area_zephyr.c
    ../../../framework/ports/zephyr/crash_zephyr.c ../../../framework/ports/zephyr/fatal_zephyr.c
    ../../../framework/src/crash_record.c ../../../framework/src/recovery.c
    ../../../framework/src/boot_record.c)
target_include_directories(crux_framework_crash_dump_test PRIVATE crash_stand_in fatal_stand_in fakes
    ../../../framework/src)
target_compile_definitions(crux_framework_crash_dump_test PRIVATE _DEFAULT_SOURCE
    CONFIG_THREAD_NAME=1 CONFIG_CPU_CORTEX_M=1 CONFIG_EXTRA_EXCEPTION_INFO=1
    CONFIG_CRUX_FRAMEWORK_CRASH_DUMP=1
    CONFIG_CRUX_FRAMEWORK_FATAL_RESET=1 CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD=3
    CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT=2 CRUX_FRAMEWORK_IMAGE_ID_TEXT="host-test")
target_compile_options(crux_framework_crash_dump_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME crash_dump COMMAND crux_framework_crash_dump_test)

# The crash record as files, over the real crash_record.c and Crux File's common layer on its in-memory
# fake: in an image that keeps its volume, and in one on a RAM disk. Each start of the device is a child
# process, so the program uses POSIX fork() and a shared mapping.
foreach(image keep ram_disk)
    set(target crux_framework_crash_store_${image}_test)
    add_executable(${target} test_crash_store.c ../../../framework/src/crash_store.c
        ../../../framework/src/crash_record.c ../../file/fake_file.c
        ../../../components/file/src/file.c)
    target_include_directories(${target} PRIVATE ../../../framework/src ../../file
        ../../../components/file/include ../../../components/file/src
        ../../../components/logging/include ../../../components/base/include)
    target_compile_definitions(${target} PRIVATE _DEFAULT_SOURCE CONFIG_CRUX_LOG_TEXT_MAX=128
        CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES=3 CRUX_FILE_POOL_SIZE=4 CRUX_FILE_DIR_POOL_SIZE=2)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(APPLE)
        # child_exit.h names a function that only a coverage build has. Apple's linker needs to be told.
        target_link_options(${target} PRIVATE -Wl,-U,___gcov_dump)
    endif()
    add_test(NAME crash_store_${image} COMMAND ${target})
endforeach()
target_compile_definitions(crux_framework_crash_store_keep_test PRIVATE CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=1)

# The restart that an application asks for, over the real recovery.c and against fakes of its ports.
add_executable(crux_framework_app_restart_test test_app_restart.c ../../../framework/src/app_restart.c
    ../../../framework/src/recovery.c ../../../framework/src/boot_record.c)
target_include_directories(crux_framework_app_restart_test PRIVATE ../../../framework/src
    ../../../framework/include ../../../components/base/include
    ../../../components/logging/include ../../../components/system/include)
target_compile_options(crux_framework_app_restart_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
# nanosleep() is POSIX and not ISO C.
target_compile_definitions(crux_framework_app_restart_test PRIVATE _POSIX_C_SOURCE=200809L)
target_link_libraries(crux_framework_app_restart_test PRIVATE Threads::Threads)
add_test(NAME app_restart COMMAND crux_framework_app_restart_test)

# The retained region of the adapter zone, over fakes of Zephyr's retention calls.
add_executable(crux_framework_retained_zephyr_test test_retained_zephyr.c
    ../../../framework/ports/zephyr/retained_zephyr.c)
target_include_directories(crux_framework_retained_zephyr_test PRIVATE fatal_stand_in ../../../framework/src)
target_compile_definitions(crux_framework_retained_zephyr_test PRIVATE CONFIG_RETENTION=1)
target_compile_options(crux_framework_retained_zephyr_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME retained_zephyr COMMAND crux_framework_retained_zephyr_test)

# The supervisor's decisions, the device and application states and the operator reset marker
# rule of the framework's health supervision: ISO C only. The supervisor thread, the task watchdog
# and the reboot thread that carry them out are not built on the host.
add_executable(crux_framework_supervision_test test_supervision.c ../../../framework/src/supervision.c)
target_include_directories(crux_framework_supervision_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_supervision_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME supervision COMMAND crux_framework_supervision_test)

add_executable(crux_framework_device_state_test test_device_state.c ../../../framework/src/device_state.c)
target_include_directories(crux_framework_device_state_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_device_state_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME device_state COMMAND crux_framework_device_state_test)

add_executable(crux_framework_reboot_policy_test test_reboot_policy.c ../../../framework/src/reboot_policy.c)
target_include_directories(crux_framework_reboot_policy_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_reboot_policy_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME reboot_policy COMMAND crux_framework_reboot_policy_test)

# The application contract of delivery stage 3: registrations, the channel lifecycle and the order
# of the application's calls with the clean-up of each failure. ISO C only; the framework thread,
# the task watchdog and the composition that carry it out are not built on the host.
add_executable(crux_framework_app_contract_test test_app_contract.c ../../../framework/src/app_contract.c
    ../../../framework/src/app_commands.c ../../../framework/src/device_state.c)
target_include_directories(crux_framework_app_contract_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_app_contract_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME app_contract COMMAND crux_framework_app_contract_test)

# The operator requests of the application thread and the gate of a planned reset: ISO C only.
add_executable(crux_framework_app_requests_test test_app_requests.c ../../../framework/src/app_requests.c)
target_include_directories(crux_framework_app_requests_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_app_requests_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME app_requests COMMAND crux_framework_app_requests_test)

# The guard of the application's commands: the decision only, ISO C only. The command line that asks it
# and the atomics that it reads are not built on the host.
add_executable(crux_framework_app_commands_test test_app_commands.c ../../../framework/src/app_commands.c)
target_include_directories(crux_framework_app_commands_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_app_commands_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME app_commands COMMAND crux_framework_app_commands_test)

# The choice of the command modules that join the command line, against a fake check of the Crux
# registry: the public headers of this repository only.
add_executable(crux_framework_cli_modules_test test_cli_modules.c ../../../framework/src/cli_modules.c)
target_include_directories(crux_framework_cli_modules_test PRIVATE ../../../framework/src
    ../../../framework/include ../../../components/cli/include ../../../components/access/include
    ../../../components/config_service/include ../../../components/configuration/include
    ../../../components/mgmt_status/include ../../../components/system/include
    ../../../components/base/include)
target_compile_definitions(crux_framework_cli_modules_test PRIVATE CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX=4)
target_compile_options(crux_framework_cli_modules_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME cli_modules COMMAND crux_framework_cli_modules_test)

# The start of the serial command line over the records of an image, against fakes of the Crux command
# line and Logging. <crux/cli_zephyr.h> is the real header; zephyr_stand_in/ holds what it needs of
# three Zephyr headers. One program per case, because the start runs once: an image without SSH, one
# with the command line over SSH, and one that also lets product commands run over it.
foreach(image serial ssh ssh_commands)
    set(target crux_framework_cli_start_${image}_test)
    add_executable(${target} test_cli_start.c ../../../framework/compose/cli_start.c
        ../../../framework/src/cli_modules.c)
    target_include_directories(${target} PRIVATE zephyr_stand_in ../../../framework/src
        ../../../framework/include ../../../components/cli/include
        ../../../components/cli/ports/zephyr/include ../../../components/access/include
        ../../../components/config_service/include ../../../components/configuration/include
        ../../../components/logging/include ../../../components/mgmt_status/include
        ../../../components/system/include ../../../components/base/include)
    target_compile_definitions(${target} PRIVATE CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX=4
        CONFIG_CRUX_FRAMEWORK_SUPERVISION=1 CONFIG_CRUX_LOG_TEXT_MAX=128)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME cli_start_${image} COMMAND ${target})
endforeach()
target_compile_definitions(crux_framework_cli_start_ssh_test PRIVATE CONFIG_CRUX_SSH_CLI=1)
target_compile_definitions(crux_framework_cli_start_ssh_commands_test PRIVATE CONFIG_CRUX_SSH_CLI=1
    CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH=1)

# The start of the file area, against fakes of the File service, the SSH server and Logging: an image
# with the area and no SSH, one whose SSH step starts the area for SFTP, and one with SSH and no SFTP.
# The headers of the services are the real ones. Each scenario is a run of its own, because the start
# runs once.
foreach(image alone alone_log alone_crash ssh_sftp ssh_sftp_update ssh)
    set(target crux_framework_file_area_${image}_test)
    add_executable(${target} test_file_area_start.c)
    target_include_directories(${target} PRIVATE ../../../framework/src
        ../../../components/access/include ../../../components/base/include
        ../../../components/file/include ../../../components/file_service/include
        ../../../components/logging/include ../../../components/ssh/ports/zephyr/include)
    target_compile_definitions(${target} PRIVATE CONFIG_CRUX_LOG_TEXT_MAX=128)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    foreach(scenario started area_refused)
        add_test(NAME file_area_${image}_${scenario} COMMAND ${target} ${scenario})
    endforeach()
endforeach()
foreach(image alone alone_log alone_crash ssh_sftp ssh_sftp_update)
    target_sources(crux_framework_file_area_${image}_test PRIVATE
        ../../../framework/compose/file_area_start.c)
    target_compile_definitions(crux_framework_file_area_${image}_test PRIVATE
        CONFIG_CRUX_FRAMEWORK_FILE_AREA=1 CONFIG_CRUX_FRAMEWORK_SFTP_FILE_MAX_BYTES=2048
        CONFIG_CRUX_FRAMEWORK_SFTP_AREA_MAX_BYTES=8192 CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES=3)
    foreach(scenario area_not_opened area_not_read area_not_closed area_not_read_or_closed area_full
            area_without_an_end area_not_bound)
        add_test(NAME file_area_${image}_${scenario}
            COMMAND crux_framework_file_area_${image}_test ${scenario})
    endforeach()
endforeach()
foreach(image ssh_sftp ssh_sftp_update ssh)
    target_sources(crux_framework_file_area_${image}_test PRIVATE ../../../framework/compose/ssh_start.c)
    target_compile_definitions(crux_framework_file_area_${image}_test PRIVATE
        CONFIG_CRUX_FRAMEWORK_SSH=1 CONFIG_CRUX_SSH_PORT=22)
    add_test(NAME file_area_${image}_server_refused
        COMMAND crux_framework_file_area_${image}_test server_refused)
endforeach()
foreach(image alone_log alone_crash)
    target_compile_definitions(crux_framework_file_area_${image}_test PRIVATE
        CONFIG_CRUX_FRAMEWORK_LOG_FILE=1 CONFIG_CRUX_LOG_FILE_FILES=4
        CONFIG_CRUX_LOG_FILE_FILE_BYTES=1024)
endforeach()
target_compile_definitions(crux_framework_file_area_alone_crash_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE=1 CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES=5)
target_compile_definitions(crux_framework_file_area_ssh_sftp_test PRIVATE CONFIG_CRUX_SSH_SFTP=1)
target_compile_definitions(crux_framework_file_area_ssh_sftp_update_test PRIVATE CONFIG_CRUX_SSH_SFTP=1
    CONFIG_CRUX_FRAMEWORK_UPDATE=1)

# The mount of the framework's volume, against a fake file system: an image that keeps a volume that
# does not mount (CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP), and images without the option on LittleFS and
# on FatFs, and one on Reliance Edge, and both kinds with LittleFS on a whole disk. storage_stand_in/ holds
# what the source needs of two Zephyr headers.
foreach(image keep format format_fatfs format_reliance_edge keep_littlefs_disk format_littlefs_disk)
    set(target crux_framework_storage_mount_${image}_test)
    add_executable(${target} test_storage_mount.c ../../../framework/compose/storage_mount.c)
    target_include_directories(${target} PRIVATE storage_stand_in ../../../framework/src
        ../../../components/file/include ../../../components/file/ports/zephyr/include)
    target_compile_definitions(${target} PRIVATE CONFIG_FILE_SYSTEM_MKFS=1)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME storage_mount_${image} COMMAND ${target})
endforeach()
target_compile_definitions(crux_framework_storage_mount_keep_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=1)
target_compile_definitions(crux_framework_storage_mount_format_fatfs_test PRIVATE STAND_IN_FATFS=1)
target_compile_definitions(crux_framework_storage_mount_format_reliance_edge_test PRIVATE
    STAND_IN_RELIANCE_EDGE=1)
target_compile_definitions(crux_framework_storage_mount_keep_littlefs_disk_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=1 STAND_IN_LITTLEFS_DISK=1)
target_compile_definitions(crux_framework_storage_mount_format_littlefs_disk_test PRIVATE
    STAND_IN_LITTLEFS_DISK=1)

# The root of the file log on that volume, whether the volume is large enough, and the path that a factory
# reset empties, in an image with Access.
add_executable(crux_framework_storage_logs_test test_storage_logs.c
    ../../../framework/compose/storage_mount.c)
target_include_directories(crux_framework_storage_logs_test PRIVATE storage_stand_in
    ../../../framework/src ../../../components/file/include
    ../../../components/file/ports/zephyr/include)
target_compile_definitions(crux_framework_storage_logs_test PRIVATE CONFIG_CRUX_FRAMEWORK_ACCESS=1
    CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=1)
target_compile_options(crux_framework_storage_logs_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME storage_logs COMMAND crux_framework_storage_logs_test)

# The framework's part of the file log, against fakes of the file log, the configuration and Crux File.
add_executable(crux_framework_log_file_start_test test_log_file_start.c
    ../../../framework/src/log_file_start.c)
target_include_directories(crux_framework_log_file_start_test PRIVATE ../../../framework/src
    ../../../components/logging/include
    ../../../components/file/include ../../../components/config_service/include
    ../../../components/configuration/include ../../../components/access/include
    ../../../components/system/include ../../../components/base/include)
target_compile_definitions(crux_framework_log_file_start_test PRIVATE CONFIG_CRUX_LOG_FILE_FILES=8
    CONFIG_CRUX_LOG_FILE_FILE_BYTES=65536)
target_compile_options(crux_framework_log_file_start_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME log_file_start COMMAND crux_framework_log_file_start_test)

# The commands over it, against fakes of the part above, of the command line and of Access.
add_executable(crux_framework_log_file_commands_test test_log_file_commands.c
    ../../../framework/src/log_file_commands.c)
target_include_directories(crux_framework_log_file_commands_test PRIVATE ../../../framework/src
    ../../../components/logging/include
    ../../../components/file/include ../../../components/config_service/include
    ../../../components/configuration/include ../../../components/access/include
    ../../../components/cli/include ../../../components/security_event/include
    ../../../components/base/include)
target_compile_definitions(crux_framework_log_file_commands_test PRIVATE CONFIG_CRUX_LOG_FILE_FILES=8
    CONFIG_CRUX_LOG_FILE_FILE_BYTES=65536 CONFIG_CRUX_LOG_FILE_QUEUE_BYTES=8192)
target_compile_options(crux_framework_log_file_commands_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME log_file_commands COMMAND crux_framework_log_file_commands_test)

# The commands of the stored crash records, against a fake of the store.
add_executable(crux_framework_crash_commands_test test_crash_commands.c
    ../../../framework/src/crash_commands.c)
target_include_directories(crux_framework_crash_commands_test PRIVATE ../../../framework/src
    ../../../components/cli/include ../../../components/access/include
    ../../../components/security_event/include ../../../components/base/include)
target_compile_definitions(crux_framework_crash_commands_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_FILES=5)
target_compile_options(crux_framework_crash_commands_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME crash_commands COMMAND crux_framework_crash_commands_test)

# The framework's part of the network settings, over Crux's own address rules and against a fake
# settings service.
add_executable(crux_framework_network_settings_start_test test_network_settings_start.c
    ../../../framework/src/network_settings_start.c ../../../framework/src/management_policy.c
    ../../../components/network_settings/src/network_settings_check.c)
target_include_directories(crux_framework_network_settings_start_test PRIVATE ../../../framework/src
    ../../../components/network_settings/include ../../../components/access/include
    ../../../components/config_service/include ../../../components/configuration/include
    ../../../components/logging/include ../../../components/base/include)
target_compile_definitions(crux_framework_network_settings_start_test PRIVATE
    CONFIG_CRUX_NETWORK_SETTINGS_DHCP=1)
target_compile_options(crux_framework_network_settings_start_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME network_settings_start COMMAND crux_framework_network_settings_start_test)

# The second network interface, without and with management on it, and in an image without DHCP.
foreach(suite IN ITEMS network_second_start network_second_management network_second_static)
    set(target crux_framework_${suite}_test)
    add_executable(${target} test_network_second_start.c
        ../../../framework/src/network_second_start.c ../../../framework/src/network_settings_start.c
        ../../../framework/src/management_policy.c
        ../../../components/network_settings/src/network_settings_check.c)
    target_include_directories(${target} PRIVATE ../../../framework/src
        ../../../components/network_settings/include ../../../components/access/include
        ../../../components/config_service/include ../../../components/configuration/include
        ../../../components/logging/include ../../../components/base/include)
    target_compile_definitions(${target} PRIVATE CONFIG_CRUX_NETWORK_SETTINGS_SECOND=1)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME ${suite} COMMAND ${target})
endforeach()
target_compile_definitions(crux_framework_network_second_start_test PRIVATE
    CONFIG_CRUX_NETWORK_SETTINGS_DHCP=1
    CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_FILTER=1 CONFIG_CRUX_WEB_PORT=443 CONFIG_CRUX_SSH_PORT=22)
target_compile_definitions(crux_framework_network_second_management_test PRIVATE
    CONFIG_CRUX_NETWORK_SETTINGS_DHCP=1 CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT=1)
target_compile_definitions(crux_framework_network_second_static_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_FILTER=1 CONFIG_CRUX_WEB_PORT=443 CONFIG_CRUX_SSH_PORT=22)

# The framework's part of the update agent. The start, against a fake agent: the permissions, the log and the
# event of the last update's outcome. crux/update_agent_cli.h gives the permission texts of the commands,
# which the framework repeats.
add_executable(crux_framework_update_start_test test_update_start.c
    ../../../framework/src/update_start.c ../../../framework/src/management_policy.c
    ../../../components/time/src/time_types.c)
target_include_directories(crux_framework_update_start_test PRIVATE ../../../framework/src
    ../../../components/update_agent/include ../../../components/update_agent/management/include
    ../../../components/image_state/include ../../../components/cli/include
    ../../../components/access/include ../../../components/security_event/include
    ../../../components/logging/include ../../../components/time/include
    ../../../components/base/include)
target_compile_options(crux_framework_update_start_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME update_start COMMAND crux_framework_update_start_test)
# The interlock between an update and a restart, over the update agent's own core and Crux's own reboot
# service, with the Host fakes of the slots, the record and the bootloader of tests/update_agent.
add_executable(crux_framework_update_interlock_test test_update_interlock.c
    ../../../framework/src/update_start.c ../../../framework/src/reboot_policy.c
    ../../../framework/src/management_policy.c ../../config_service/fake_lock.c
    ../../update_agent/harness.c ../../update_agent/medium.c
    ../../../components/image_state/ports/host/image_state_host.c
    ../../../components/image_state/src/image_state.c
    ../../../components/image_state/src/image_state_pure.c
    ../../../components/image_state/src/image_state_slot.c
    ../../../components/update_agent/src/update_agent.c
    ../../../components/update_agent/src/update_agent_attempt_store.c
    ../../../components/update_agent/src/update_agent_counter_store.c
    ../../../components/update_agent/src/update_agent_der.c
    ../../../components/update_agent/src/update_agent_image.c
    ../../../components/update_agent/src/update_agent_keys.c
    ../../../components/update_agent/src/update_agent_record_codec.c
    ../../../components/reboot/src/reboot.c ../../../components/time/src/time_types.c
    ../../../components/configuration/src/configuration_text.c)
# components/image_state/src comes before framework/src: both have an image_state_port.h, and the fakes
# need the component's.
target_include_directories(crux_framework_update_interlock_test PRIVATE
    ../../../components/image_state/src ../../../components/image_state/ports/host
    ../../../framework/src ../../update_agent ../../config_service
    ../../../components/image_state/include
    ../../../components/update_agent/src ../../../components/update_agent/include
    ../../../components/reboot/src ../../../components/reboot/include
    ../../../components/access/include ../../../components/base/include
    ../../../components/configuration/include ../../../components/logging/include
    ../../../components/security_event/include ../../../components/sync/include
    ../../../components/thread/include ../../../components/time/include)
target_compile_options(crux_framework_update_interlock_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME update_interlock COMMAND crux_framework_update_interlock_test)
# The health check of a new image, over the update agent's own core, the framework's interlock and its
# trial reset, with the same Host fakes.
add_executable(crux_framework_update_trial_test test_update_trial.c
    ../../../framework/src/image_trial.c ../../../framework/src/update_trial.c
    ../../../framework/src/update_start.c ../../../framework/src/reboot_policy.c
    ../../../framework/src/management_policy.c ../../config_service/fake_lock.c
    ../../update_agent/harness.c ../../update_agent/medium.c
    ../../../components/image_state/ports/host/image_state_host.c
    ../../../components/image_state/src/image_state.c
    ../../../components/image_state/src/image_state_pure.c
    ../../../components/image_state/src/image_state_slot.c
    ../../../components/update_agent/src/update_agent.c
    ../../../components/update_agent/src/update_agent_attempt_store.c
    ../../../components/update_agent/src/update_agent_counter_store.c
    ../../../components/update_agent/src/update_agent_der.c
    ../../../components/update_agent/src/update_agent_image.c
    ../../../components/update_agent/src/update_agent_keys.c
    ../../../components/update_agent/src/update_agent_record_codec.c
    ../../../components/time/src/time_types.c)
# components/image_state/src comes before framework/src: both have an image_state_port.h, and the fakes
# need the component's.
target_include_directories(crux_framework_update_trial_test PRIVATE
    ../../../components/image_state/src ../../../components/image_state/ports/host
    ../../../framework/src ../../update_agent ../../config_service
    ../../../components/image_state/include
    ../../../components/update_agent/src ../../../components/update_agent/include
    ../../../components/access/include ../../../components/base/include
    ../../../components/configuration/include ../../../components/logging/include
    ../../../components/security_event/include ../../../components/sync/include
    ../../../components/thread/include ../../../components/time/include)
target_compile_options(crux_framework_update_trial_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(crux_framework_update_trial_test PRIVATE Threads::Threads)
add_test(NAME update_trial COMMAND crux_framework_update_trial_test)

# The framework's commands that ask for a restart, against fakes of Crux Reboot and the command line.
# The factory reset from the command to the reset: the same commands with Crux's own reboot service, the
# pass of the reboot thread and a second thread that types, with a fake lock and fake reboot ports.
add_executable(crux_framework_supervision_commands_test test_supervision_commands.c supervision_fakes.c
    ../../../framework/compose/supervision_start.c)
add_executable(crux_framework_supervision_commands_sftp_test test_supervision_commands.c
    supervision_fakes.c ../../../framework/compose/supervision_start.c
    ../../../framework/src/service_alarm.c)
add_executable(crux_framework_supervision_commands_update_test test_supervision_commands.c
    supervision_fakes.c ../../../framework/compose/supervision_start.c)
add_executable(crux_framework_supervision_commands_fault_test test_supervision_commands.c
    supervision_fakes.c ../../../framework/compose/supervision_start.c)
add_executable(crux_framework_factory_reset_test test_factory_reset.c supervision_fakes.c
    ../../config_service/fake_lock.c
    ../../../framework/compose/supervision_start.c ../../../framework/src/factory_reset.c
    ../../../framework/src/reboot_policy.c ../../../components/configuration/src/configuration_text.c
    ../../../components/reboot/src/reboot.c)
foreach(target crux_framework_supervision_commands_test
        crux_framework_supervision_commands_sftp_test
        crux_framework_supervision_commands_update_test
        crux_framework_supervision_commands_fault_test crux_framework_factory_reset_test)
    target_include_directories(${target} PRIVATE ../../../framework/src
        ../../../framework/compose ../../../components/access/include ../../../components/base/include
        ../../../components/cli/include ../../../components/config_service/include
        ../../../components/configuration/include ../../../components/logging/include
        ../../../components/mgmt_status/include ../../../components/network_settings/include
        ../../../components/reboot/include ../../../components/security_event/include
        ../../../components/system/include)
    target_compile_definitions(${target} PRIVATE
        CONFIG_CRUX_FRAMEWORK_REBOOT=1 CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI=1
        CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS=1 CONFIG_CRUX_FRAMEWORK_APP_STATUS_ITEMS=8)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endforeach()
target_include_directories(crux_framework_factory_reset_test PRIVATE ../../../components/reboot/src
    ../../../components/sync/include ../../../components/thread/include
    ../../../components/time/include)
target_link_libraries(crux_framework_factory_reset_test PRIVATE Threads::Threads)
target_include_directories(crux_framework_supervision_commands_sftp_test PRIVATE
    ../../../components/service_priority/ports/zephyr/include)
target_compile_definitions(crux_framework_supervision_commands_sftp_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_ACCESS=1 CONFIG_CRUX_THREAD=1 CONFIG_CRUX_FRAMEWORK_SSH=1 CONFIG_CRUX_SSH_SFTP=1)
target_include_directories(crux_framework_supervision_commands_update_test PRIVATE
    ../../../components/image_state/include ../../../components/update_agent/include
    ../../../components/service_priority/ports/zephyr/include)
target_compile_definitions(crux_framework_supervision_commands_update_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_ACCESS=1 CONFIG_CRUX_THREAD=1 CONFIG_CRUX_FRAMEWORK_UPDATE=1)
target_compile_definitions(crux_framework_supervision_commands_fault_test PRIVATE
    CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND=1)
add_test(NAME supervision_commands COMMAND crux_framework_supervision_commands_test)
add_test(NAME supervision_commands_update COMMAND crux_framework_supervision_commands_update_test)
add_test(NAME supervision_commands_sftp COMMAND crux_framework_supervision_commands_sftp_test)
add_test(NAME supervision_commands_fault COMMAND crux_framework_supervision_commands_fault_test)
add_test(NAME factory_reset COMMAND crux_framework_factory_reset_test)

# The end of saving before a factory reset, over Crux's own configuration service with a fake lock and
# record store. The withdrawal of a parameter is one-way, so each scenario is a run of its own.
add_executable(crux_framework_configuration_close_test test_configuration_close.c
    ../../config_service/fake_lock.c
    ../../../framework/src/configuration_close.c
    ../../../components/config_service/src/config_service.c
    ../../../components/configuration/src/configuration.c ../../../components/configuration/src/configuration_text.c
    ../../../components/time/src/time_types.c)
target_include_directories(crux_framework_configuration_close_test PRIVATE ../../../framework/src
    ../../../components/config_service/src ../../../components/configuration/src ../../config_service
    ../../../components/access/include ../../../components/base/include
    ../../../components/config_service/include ../../../components/configuration/include
    ../../../components/logging/include ../../../components/sync/include
    ../../../components/thread/include ../../../components/time/include)
target_compile_options(crux_framework_configuration_close_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
foreach(scenario RANGE 11)
    add_test(NAME configuration_close_${scenario}
        COMMAND crux_framework_configuration_close_test ${scenario})
endforeach()

# The health verdict and the trial deadline of a test image (criterion 25, delivery stage 4), against
# a fake image state port in the test. ISO C only; update_trial above runs it over the update agent.
add_executable(crux_framework_image_trial_test test_image_trial.c ../../../framework/src/image_trial.c)
target_include_directories(crux_framework_image_trial_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_image_trial_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME image_trial COMMAND crux_framework_image_trial_test)

# The alarm for a service whose hang does not reset the device (specification section 4.3): ISO C only.
add_executable(crux_framework_service_alarm_test test_service_alarm.c ../../../framework/src/service_alarm.c)
target_include_directories(crux_framework_service_alarm_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_service_alarm_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME service_alarm COMMAND crux_framework_service_alarm_test)
# The reset after an alarm that lasts, over the real alarm and the real steps of the reset.
add_executable(crux_framework_alarm_reset_test test_alarm_reset.c ../../../framework/src/alarm_reset.c
    ../../../framework/src/reboot_policy.c ../../../framework/src/service_alarm.c)
target_include_directories(crux_framework_alarm_reset_test PRIVATE ../../../framework/src
    ../../../components/logging/include ../../../components/base/include)
target_compile_options(crux_framework_alarm_reset_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME alarm_reset COMMAND crux_framework_alarm_reset_test)

# Supervision of the Crux service threads by their progress reports (specification sections 4.3 and
# 4.4, gap C8; criterion 33, host part), against a fake channel port, with concurrent reporters.
add_executable(crux_framework_service_progress_test test_service_progress.c ../../../framework/src/service_progress.c)
target_include_directories(crux_framework_service_progress_test PRIVATE ../../../framework/src)
target_compile_options(crux_framework_service_progress_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(crux_framework_service_progress_test PRIVATE Threads::Threads)
add_test(NAME service_progress COMMAND crux_framework_service_progress_test)

# The fuzz targets of criterion 41 (delivery stage 4), in fuzz/. Every build links each target with
# fuzz/fuzz_driver.c and runs it over its seed corpus in fuzz/corpus/NAME (hexadecimal text, as the
# repository keeps no binary file) as a test. With
# CRUX_HOST_FUZZ, which needs Clang with libFuzzer, each target is also built as fuzz_NAME with
# -fsanitize=fuzzer; the check host-fuzz of scripts/ci/checks.toml runs boot_record and management_text
# in the nightly tier. crash_record runs over its seed corpus only.
option(CRUX_HOST_FUZZ "Build the fuzz targets with libFuzzer (Clang only)" OFF)
set(fuzz_sources_boot_record fuzz/fuzz_boot_record.c ../../../framework/src/boot_record.c)
set(fuzz_sources_crash_record fuzz/fuzz_crash_record.c ../../../framework/src/crash_record.c)
set(fuzz_sources_management_text fuzz/fuzz_management_text.c ../../../framework/src/management_policy.c)
if(CRUX_HOST_FUZZ)
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS -fsanitize=fuzzer)
    set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=fuzzer)
    check_c_source_compiles([=[
#include <stddef.h>
#include <stdint.h>
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) { (void)data; (void)size; return 0; }
]=] CRUX_HAVE_LIBFUZZER)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CRUX_HAVE_LIBFUZZER)
        message(FATAL_ERROR "CRUX_HOST_FUZZ needs Clang with libFuzzer (-fsanitize=fuzzer); "
                            "${CMAKE_C_COMPILER} has none. On Ubuntu install clang-18 and libclang-rt-18-dev, "
                            "then configure with -DCMAKE_C_COMPILER=clang-18.")
    endif()
endif()
foreach(name boot_record crash_record management_text)
    add_executable(crux_framework_fuzz_${name}_corpus fuzz/fuzz_driver.c ${fuzz_sources_${name}})
    target_include_directories(crux_framework_fuzz_${name}_corpus PRIVATE ../../../framework/src fuzz)
    target_compile_options(crux_framework_fuzz_${name}_corpus PRIVATE -Wall -Wextra -Wpedantic -Werror)
    file(GLOB fuzz_seeds CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/${name}/*.hex)
    add_test(NAME crux_framework_fuzz_${name}_corpus COMMAND crux_framework_fuzz_${name}_corpus ${fuzz_seeds})
    if(CRUX_HOST_FUZZ)
        add_executable(crux_framework_fuzz_${name} ${fuzz_sources_${name}})
        target_include_directories(crux_framework_fuzz_${name} PRIVATE ../../../framework/src fuzz)
        target_compile_options(crux_framework_fuzz_${name} PRIVATE -Wall -Wextra -Wpedantic -Werror -g
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
        target_link_options(crux_framework_fuzz_${name} PRIVATE -fsanitize=fuzzer,address,undefined)
    endif()
endforeach()
