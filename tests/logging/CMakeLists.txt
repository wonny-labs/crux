# SPDX-License-Identifier: Apache-2.0
add_executable(crux_logging_common common.c ../../components/logging/src/logging.c)
target_include_directories(crux_logging_common PRIVATE ../../components/logging/src)
target_link_libraries(crux_logging_common PRIVATE crux_logging_api)
target_compile_options(crux_logging_common PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
foreach(case IN ITEMS validation filtering lifetime failures)
    add_test(NAME Logging.Common.${case} COMMAND crux_logging_common ${case})
    set_tests_properties(Logging.Common.${case} PROPERTIES TIMEOUT 10)
endforeach()
add_executable(crux_logging_host_test host.c)
target_link_libraries(crux_logging_host_test PRIVATE crux::logging Threads::Threads)
target_compile_options(crux_logging_host_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
foreach(case IN ITEMS output concurrent full broken pending)
    add_test(NAME Logging.Host.${case} COMMAND crux_logging_host_test ${case})
    set_tests_properties(Logging.Host.${case} PROPERTIES TIMEOUT 10)
endforeach()

# The file log: the queue's records, and the portable core over the in-memory File fake.
add_executable(crux_log_file_queue_test file/queue_test.c
    ../../components/logging/src/logging_console_queue.c)
add_executable(crux_log_file_core_test file/core_test.c
    ../../components/logging/file/src/log_file_core.c ../../components/logging/file/src/log_file_ring.c
    ../../components/logging/src/logging_console_queue.c ../../components/file/src/line_files.c)
target_include_directories(crux_log_file_core_test PRIVATE
    ../../components/logging/file/src ../../components/file/src)
target_link_libraries(crux_log_file_core_test PRIVATE crux_file_fake crux_logging_api crux_time_common)
# The ring of the last lines in memory that a reset keeps.
add_executable(crux_log_file_ring_test file/ring_test.c
    ../../components/logging/file/src/log_file_ring.c)
target_include_directories(crux_log_file_ring_test PRIVATE ../../components/logging/file/src)
target_link_libraries(crux_log_file_ring_test PRIVATE crux_file_fake crux_logging_api crux_time_common)
# Both together, over starts that a reset ends. It uses POSIX fork() and a shared mapping.
add_executable(crux_log_file_kept_test file/kept_test.c
    ../../components/logging/file/src/log_file_core.c ../../components/logging/file/src/log_file_ring.c
    ../../components/logging/src/logging_console_queue.c ../../components/file/src/line_files.c)
target_include_directories(crux_log_file_kept_test PRIVATE
    ../../components/logging/file/src ../../components/file/src)
target_link_libraries(crux_log_file_kept_test PRIVATE crux_file_fake crux_logging_api crux_time_common)
target_compile_definitions(crux_log_file_kept_test PRIVATE _DEFAULT_SOURCE)
foreach(test IN ITEMS queue core ring kept)
    target_include_directories(crux_log_file_${test}_test PRIVATE file ../../components/logging/src)
    target_compile_options(crux_log_file_${test}_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME Logging.File.${test} COMMAND crux_log_file_${test}_test)
    set_tests_properties(Logging.File.${test} PROPERTIES TIMEOUT 20)
endforeach()

# The remote syslog output: its frames, and the portable core over the real queue.
foreach(test IN ITEMS format core)
    add_executable(crux_syslog_${test}_test syslog/${test}_test.c
        ../../components/logging/syslog/src/syslog_format.c
        ../../components/logging/src/logging_console_queue.c)
    target_include_directories(crux_syslog_${test}_test PRIVATE file
        ../../components/logging/syslog/src ../../components/logging/src)
    target_link_libraries(crux_syslog_${test}_test PRIVATE crux_logging_api crux_time_common)
    target_compile_options(crux_syslog_${test}_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    add_test(NAME Logging.Syslog.${test} COMMAND crux_syslog_${test}_test)
    set_tests_properties(Logging.Syslog.${test} PROPERTIES TIMEOUT 20)
endforeach()
target_sources(crux_syslog_core_test PRIVATE ../../components/logging/syslog/src/syslog_core.c)
