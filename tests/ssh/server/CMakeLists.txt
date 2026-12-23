# SPDX-License-Identifier: Apache-2.0
# The start and stop of the SSH server on the fake provider. It compiles the server's own source with its test
# seam, the buffer that a start loads the host key into, so that the library that images use has no seam.
add_executable(ssh_server_test server_test.c ../../../components/ssh/src/crux_ssh_server.c)
target_compile_definitions(ssh_server_test PRIVATE CRUX_SSH_SERVER_TESTING=1)
target_include_directories(ssh_server_test PRIVATE .. ../../../components/ssh/src
    ../../../components/ssh/access)
target_link_libraries(ssh_server_test PRIVATE crux_ssh_fake crux_ssh_provider)
target_compile_options(ssh_server_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
target_compile_features(ssh_server_test PRIVATE c_std_17)
add_test(NAME Ssh.server COMMAND ssh_server_test)
set_tests_properties(Ssh.server PROPERTIES TIMEOUT 30)
