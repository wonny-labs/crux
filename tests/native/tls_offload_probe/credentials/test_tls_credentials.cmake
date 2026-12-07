# SPDX-License-Identifier: Apache-2.0
# The TLS test credentials of a native_sim image. Include this after find_package(Zephyr) and call
# crux_test_tls_credentials(<target>) for the target whose sources include test_tls_credentials.h.
# tls_test_credentials.py generates a self-signed certificate and its key once per build, in
# ${APPLICATION_BINARY_DIR}/tls_test_credentials: no private key is committed. See README.md here.
include_guard(GLOBAL)
set(CRUX_TEST_TLS_CREDENTIALS_DIR "${CMAKE_CURRENT_LIST_DIR}")

function(crux_test_tls_credentials target)
    if(NOT CONFIG_BOARD_NATIVE_SIM)
        message(FATAL_ERROR "The TLS test credentials are restricted to native_sim: their key is not protected")
    endif()
    find_program(CRUX_OPENSSL openssl)
    if(NOT CRUX_OPENSSL)
        message(FATAL_ERROR "The TLS test credentials need the openssl command: install OpenSSL. "
                            "See tests/native/tls_offload_probe/credentials/README.md")
    endif()
    set(folder "${APPLICATION_BINARY_DIR}/tls_test_credentials")
    set(generated "${folder}/test-server.crt" "${folder}/test-server.crt.inc" "${folder}/test-server.key.inc")
    add_custom_command(
        OUTPUT ${generated}
        COMMAND "${PYTHON_EXECUTABLE}" "${CRUX_TEST_TLS_CREDENTIALS_DIR}/tls_test_credentials.py"
                --openssl "${CRUX_OPENSSL}" "${folder}"
        DEPENDS "${CRUX_TEST_TLS_CREDENTIALS_DIR}/tls_test_credentials.py"
        COMMENT "Generating the TLS test certificate and key"
        VERBATIM)
    add_custom_target(${target}_tls_test_credentials DEPENDS ${generated})
    add_dependencies(${target} ${target}_tls_test_credentials)
    target_include_directories(${target} PRIVATE "${CRUX_TEST_TLS_CREDENTIALS_DIR}" "${folder}")
endfunction()
