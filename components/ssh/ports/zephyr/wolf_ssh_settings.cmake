# SPDX-License-Identifier: Apache-2.0
# The Zephyr composition of SSH. Call crux_ssh_wolf_settings() after find_package(Zephyr).
#
# It applies what wolfSSH needs from wolfCrypt to every translation unit, so that wolfSSL, the TLS socket
# backend and wolfSSH agree. The module's user_settings.h leaves each of these undefined, so none of them
# redefines a macro there. It also builds the entry points, the file port and the provider from the lists
# that each session owns, so that no session changes this file to add a source.
# An image that selects SSH with Kconfig (CONFIG_CRUX_SSH, zephyr/Kconfig) takes the command line and SFTP from
# CONFIG_CRUX_SSH_CLI and CONFIG_CRUX_SSH_SFTP, which have to be known before the lists below are read. An image
# that sets the variables itself, as the SSH test images do, has no CONFIG_CRUX_SSH and is unchanged.
if(CONFIG_CRUX_SSH_CLI)
    set(CRUX_SSH_CLI_COMMAND_LINE ON)
endif()
if(CONFIG_CRUX_SSH_SFTP)
    set(CRUX_SSH_SFTP_FILE_SERVICE ON)
endif()
# An image that selects SSH has the security event core, and records the adapter's reports through it. A
# test image that sets the variables itself drops them, as it has no event core.
if(CONFIG_CRUX_SSH)
    set(CRUX_SSH_ACCESS_SECURITY_EVENTS ON)
endif()
set(CRUX_SSH_WOLF_SETTINGS_DIR "${CMAKE_CURRENT_LIST_DIR}")
get_filename_component(CRUX_SSH_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
get_filename_component(CRUX_REPOSITORY_DIR "${CRUX_SSH_DIR}/../.." ABSOLUTE)
include("${CRUX_SSH_DIR}/access/sources.cmake")
include("${CRUX_SSH_DIR}/cli/sources.cmake")
include("${CRUX_SSH_DIR}/sftp/sources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/provider_sources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/composition.cmake")
# An image that selects SSH with Kconfig gets the public start (<crux/ssh_zephyr.h>), which reads the host key
# itself, so crux_ssh_wolf_settings() builds the host key source with it. A composition written before the start
# existed still adds CRUX_SSH_HOST_KEY_SOURCES to its application: the list is empty here, so that the source is
# not built twice. An image without CONFIG_CRUX_SSH, such as the provider suite, keeps the list as it was.
if(CONFIG_CRUX_SSH)
    set(CRUX_SSH_START_HOST_KEY_SOURCES ${CRUX_SSH_HOST_KEY_SOURCES})
    set(CRUX_SSH_HOST_KEY_SOURCES "")
endif()

# For a Crux library that includes wolfSSH headers, such as the provider. The module gives its definitions
# only to the app target, and wolfssh/settings.h reads the Crux settings only under WOLFSSH_ZEPHYR, so
# without this a library would see different wolfSSH settings, with no error.
function(crux_ssh_wolfssh_client target)
    target_compile_definitions(${target} PRIVATE
        WOLFSSH_ZEPHYR WOLFSSH_IGNORE_FILE_WARN WOLFSSH_NO_TIMESTAMP)
    target_include_directories(${target} PRIVATE
        "${CRUX_SSH_WOLF_SETTINGS_DIR}" "${CRUX_SSH_SFTP_PORT_INCLUDE}")
endfunction()

function(_crux_ssh_owned_objects target)
    add_library(${target} OBJECT ${ARGN})
    target_link_libraries(${target} PRIVATE zephyr_interface)
    add_dependencies(${target} zephyr_generated_headers)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    target_sources(app PRIVATE $<TARGET_OBJECTS:${target}>)
endfunction()

function(crux_ssh_wolf_settings)
    # Once per image: the module calls it for an image that selects SSH, and a composition may call it too.
    if(TARGET crux_ssh_entries)
        return()
    endif()
    if(NOT TARGET wolfSSL)
        message(FATAL_ERROR "The wolfSSH provider needs the crux-secure-management west group and "
                            "CONFIG_WOLFSSL=y")
    endif()
    target_compile_definitions(wolfSSL INTERFACE
        WOLFSSL_WOLFSSH                  # The SSH key formats and KDF in wolfCrypt
        WOLFSSL_AES_COUNTER              # aes128-ctr
        WOLFSSL_KEY_GEN                  # Host key generation
        WOLFSSL_ED25519_STREAMING_VERIFY # wolfSSH disables ssh-ed25519 without it
    )
    crux_ssh_crypto_profile(profile)
    # The type of a host key that the first start creates. A stored key keeps its type. TF-PSA-Crypto generates no
    # Ed25519 key (docs/psa-crypto-qualification.md).
    set(host_key_type CRUX_SSH_KEY_ED25519)
    if(profile STREQUAL "mbed")
        set(host_key_type CRUX_SSH_KEY_ECDSA_P256)
        # The wolfSSL module's user_settings.h sees Mbed TLS's PSA core and turns wolfCrypt's own generator off, but
        # its random.h does not see the replacement, which only wolfcrypt/port/psa/psa.h names. A source that misses
        # the definition does not compile. SSH keeps wolfCrypt's AES and hashes, as in the Wolf profile: through PSA
        # it would lose the constant-time AES core.
        target_compile_definitions(wolfSSL INTERFACE
            CUSTOM_RAND_GENERATE_BLOCK=wc_psa_get_random
            WOLFSSL_PSA_NO_AES
            WOLFSSL_PSA_NO_HASH
        )
        # An entropy device that fails must fail PSA, and so SSH. The module does this for every image that has it,
        # and a second call changes nothing.
        if(CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY AND NOT CRUX_MBEDTLS_ENTROPY_CONTROL)
            include("${CRUX_REPOSITORY_DIR}/cmake/CruxMbedtlsEntropy.cmake")
            crux_mbedtls_fail_closed_entropy()
        endif()
    endif()
    # The wolfSSH sources are in the app target, as its module adds them there.
    target_include_directories(app PRIVATE
        "${CRUX_SSH_WOLF_SETTINGS_DIR}"
        "${CRUX_SSH_SFTP_PORT_INCLUDE}"
        "${CRUX_SSH_DIR}/src"
        "${CRUX_REPOSITORY_DIR}/components/base/include"
    )

    # The entry points and the table. They use no wolfSSH header.
    _crux_ssh_owned_objects(crux_ssh_entries
        "${CRUX_SSH_DIR}/src/crux_ssh_callbacks.c"
        ${CRUX_SSH_ACCESS_SOURCES} ${CRUX_SSH_ACCESS_EVENT_SOURCES} ${CRUX_SSH_CLI_SOURCES}
        ${CRUX_SSH_SFTP_SOURCES})
    target_include_directories(crux_ssh_entries PRIVATE
        "${CRUX_SSH_DIR}/src" "${CRUX_SSH_DIR}/adapter"
        "${CRUX_REPOSITORY_DIR}/components/access/include"
        "${CRUX_REPOSITORY_DIR}/components/base/include"
        ${CRUX_SSH_ACCESS_INCLUDES} ${CRUX_SSH_ACCESS_EVENT_INCLUDES} ${CRUX_SSH_CLI_INCLUDES}
        ${CRUX_SSH_SFTP_INCLUDES})

    # The file port, built with the wolfSSH settings.
    _crux_ssh_owned_objects(crux_ssh_sftp_port ${CRUX_SSH_SFTP_PORT_SOURCES})
    crux_ssh_wolfssh_client(crux_ssh_sftp_port)

    # The provider, whose sources provider_sources.cmake lists.
    if(CRUX_SSH_PROVIDER_SOURCES)
        _crux_ssh_owned_objects(crux_ssh_wolf_provider ${CRUX_SSH_PROVIDER_SOURCES})
        crux_ssh_wolfssh_client(crux_ssh_wolf_provider)
        if(CONFIG_CRUX_SSH)
            # The sizes come from Kconfig, so that a composition sets them in one place. The provider's own
            # defaults are the same numbers. CRUX_SSH_WOLF_CONNECTIONS_MAX stays at its bound of 4, which the
            # range of CONFIG_CRUX_SSH_MAX_CONNECTIONS also holds.
            target_compile_definitions(crux_ssh_wolf_provider PRIVATE
                CRUX_SSH_WOLF_WORKER_STACK_BYTES=${CONFIG_CRUX_SSH_WORKER_STACK_BYTES}
                CRUX_SSH_WOLF_LISTENER_STACK_BYTES=${CONFIG_CRUX_SSH_LISTENER_STACK_BYTES}
                CRUX_SSH_WOLF_WINDOW_BYTES=${CONFIG_CRUX_SSH_WINDOW_BYTES})
            # The priorities (ADR-0002 P3). -1, their default, sets nothing, so the provider keeps the
            # lowest application priority, as before.
            if(CONFIG_CRUX_SSH_LISTENER_PRIORITY GREATER_EQUAL 0)
                target_compile_definitions(crux_ssh_wolf_provider PRIVATE
                    CRUX_SSH_WOLF_LISTENER_PRIORITY=${CONFIG_CRUX_SSH_LISTENER_PRIORITY})
            endif()
            if(CONFIG_CRUX_SSH_WORKER_PRIORITY GREATER_EQUAL 0)
                target_compile_definitions(crux_ssh_wolf_provider PRIVATE
                    CRUX_SSH_WOLF_WORKER_PRIORITY=${CONFIG_CRUX_SSH_WORKER_PRIORITY})
            endif()
        endif()
        target_include_directories(crux_ssh_wolf_provider PRIVATE
            "${CRUX_SSH_DIR}/src" "${CRUX_SSH_DIR}/adapter"
            "${CRUX_REPOSITORY_DIR}/components/access/include"
            "${CRUX_REPOSITORY_DIR}/components/base/include"
            ${CRUX_SSH_PROVIDER_INCLUDES})
        # The progress reports for the product's supervisor (<crux/service_priority_zephyr.h>). A test image
        # that builds the provider itself has no such service, and the provider then reports nothing.
        if(CONFIG_CRUX_SSH AND CONFIG_CRUX_THREAD)
            target_link_libraries(crux_ssh_wolf_provider PRIVATE crux_service_priority_placement)
        endif()
    endif()

    if(CONFIG_CRUX_SSH)
        # The public start (<crux/ssh_zephyr.h>): the server, its settings from Kconfig and the host key from the
        # credential store. The application links crux::ssh_zephyr for the header, which the composition target
        # gives, and the store, Access and the security event core, which the image already has.
        crux_ssh_zephyr_composition()
        _crux_ssh_owned_objects(crux_ssh_start
            "${CRUX_SSH_DIR}/src/crux_ssh_server.c"
            "${CRUX_SSH_WOLF_SETTINGS_DIR}/crux_ssh_zephyr.c"
            ${CRUX_SSH_START_HOST_KEY_SOURCES})
        target_include_directories(crux_ssh_start PRIVATE
            "${CRUX_SSH_DIR}/src" "${CRUX_SSH_DIR}/access" "${CRUX_SSH_DIR}/cli" "${CRUX_SSH_WOLF_SETTINGS_DIR}"
            "${CRUX_SSH_WOLF_SETTINGS_DIR}/include"
            "${CRUX_REPOSITORY_DIR}/components/base/include"
            "${CRUX_REPOSITORY_DIR}/components/file/include"
            ${CRUX_SSH_HOST_KEY_INCLUDES})
        target_compile_definitions(crux_ssh_start PRIVATE CRUX_SSH_START_HOST_KEY_TYPE=${host_key_type})
        target_link_libraries(app PRIVATE crux::ssh_zephyr)

        # The wolfSSH module adds its sources to `app`. They are upstream code at a pin, and unedited, so they
        # keep their own warnings: an application that builds `app` with -Werror still builds, and Crux's own
        # sources, which are built apart above, keep their -Werror. One warning stays an error: wolfSSH calls
        # strtok_r and localtime_r, which a C library declares under Zephyr's strict C standard only with a
        # POSIX feature macro, and an undeclared function returns int, which cuts a pointer to 32 bits on a
        # 64-bit target. So the sources get _POSIX_C_SOURCE=200809L, as Zephyr's 3.6 migration guide asks of a
        # library that needs POSIX declarations, and a C library that still lacks one stops the build.
        get_target_property(app_sources app SOURCES)
        set(wolfssh_sources)
        foreach(source IN LISTS app_sources)
            if(source MATCHES "/wolfssh/src/[^/]+\\.c$")
                list(APPEND wolfssh_sources "${source}")
            endif()
        endforeach()
        if(NOT wolfssh_sources)
            message(FATAL_ERROR "No wolfSSH source is in the application: is CONFIG_WOLFSSH on and the module found?")
        endif()
        set_source_files_properties(${wolfssh_sources} TARGET_DIRECTORY app PROPERTIES
            COMPILE_OPTIONS "-Wno-error;-Werror=implicit-function-declaration"
            COMPILE_DEFINITIONS "_POSIX_C_SOURCE=200809L")
    endif()
endfunction()
