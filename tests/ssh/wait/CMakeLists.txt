# SPDX-License-Identifier: Apache-2.0
# How long a provider's loop waits for a client: components/ssh/src/crux_ssh_wait.c.
add_executable(ssh_wait_test wait_test.c)
target_link_libraries(ssh_wait_test PRIVATE crux_ssh_wait)
target_include_directories(ssh_wait_test PRIVATE ..)
target_compile_options(ssh_wait_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
target_compile_features(ssh_wait_test PRIVATE c_std_17)
add_test(NAME Ssh.wait COMMAND ssh_wait_test)
set_tests_properties(Ssh.wait PROPERTIES TIMEOUT 30)
