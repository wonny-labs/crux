# SPDX-License-Identifier: Apache-2.0
# When the provider reports that SSH makes progress: components/ssh/src/crux_ssh_progress.c.
add_executable(ssh_progress_test progress_test.c)
target_link_libraries(ssh_progress_test PRIVATE crux_ssh_progress)
target_include_directories(ssh_progress_test PRIVATE ..)
target_compile_options(ssh_progress_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
target_compile_features(ssh_progress_test PRIVATE c_std_17)
add_test(NAME Ssh.progress COMMAND ssh_progress_test)
set_tests_properties(Ssh.progress PROPERTIES TIMEOUT 30)
