# SPDX-License-Identifier: Apache-2.0
# Which connection makes room for a new client: components/ssh/src/crux_ssh_admission.c.
add_executable(ssh_admission_test admission_test.c)
target_link_libraries(ssh_admission_test PRIVATE crux_ssh_admission)
target_include_directories(ssh_admission_test PRIVATE ..)
target_compile_options(ssh_admission_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
target_compile_features(ssh_admission_test PRIVATE c_std_17)
add_test(NAME Ssh.admission COMMAND ssh_admission_test)
set_tests_properties(Ssh.admission PROPERTIES TIMEOUT 120)
