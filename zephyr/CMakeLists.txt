# SPDX-License-Identifier: Apache-2.0
message(STATUS "Crux Zephyr integration module discovered")

# Crux's own targets are not product code. This directory definition reaches the targets that
# the module creates and no usage requirement, so the application does not inherit it. It keeps
# the opt-in frozen header warning (CRUX_WARN_FROZEN_HEADERS) out of Crux's own sources.
add_compile_definitions(CRUX_INTERNAL_BUILD)

# Rule L5 of the command line contract applies to every image, including one with no management.
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CruxManagementShell.cmake")
crux_check_management_shell()

# SEGGER RTT only in an image marked CONFIG_CRUX_DEVELOPMENT_IMAGE. Like rule L5, this applies to every
# image in a workspace with Crux, so an image without the Crux module cannot set the mark or use RTT.
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CruxDevelopmentRtt.cmake")
crux_check_development_rtt()

# CONFIG_CRUX_ACCESS needs hwinfo for the credential store's device ID. This is checked here, before the
# System selection's own check of the same symbol, so that the refusal names the symbol that was set.
if(CONFIG_CRUX_ACCESS AND NOT CONFIG_HWINFO)
    message(FATAL_ERROR "CONFIG_CRUX_ACCESS needs CONFIG_HWINFO: the credential store's device ID "
                        "comes from it")
endif()

if(CONFIG_CRUX_MODULE)
    include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CruxZephyrBaseline.cmake")
    crux_check_zephyr_baseline()

    add_library(crux_base INTERFACE)
    target_include_directories(crux_base INTERFACE
        "${CMAKE_CURRENT_LIST_DIR}/../components/base/include"
    )
    add_library(crux::base ALIAS crux_base)
endif()

# The per-service priority placement of the services' workers (ADR-0002 P3). It exposes nothing by
# itself: a composition links crux_service_priority_placement to the target that compiles a worker.
if(CONFIG_CRUX_MODULE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/service_priority"
        "${CMAKE_CURRENT_BINARY_DIR}/service_priority")
endif()

if(CONFIG_CRUX_TIME OR CONFIG_CRUX_THREAD OR CONFIG_CRUX_SYNC OR CONFIG_CRUX_SYSTEM)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/interrupt"
        "${CMAKE_CURRENT_BINARY_DIR}/interrupt")
endif()

if(CONFIG_CRUX_THREAD)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/thread/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/thread")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::thread)
endif()
if(CONFIG_CRUX_SYNC)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/sync/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/sync")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::sync)
endif()


if(CONFIG_CRUX_TIME)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/time/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/time")
endif()


include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CruxConsumerBoundary.cmake")
if(CONFIG_CRUX_MODULE)
    cmake_language(DEFER CALL crux_assert_portable_usage crux::base)
endif()
if(CONFIG_CRUX_TIME)
    cmake_language(DEFER CALL crux_assert_portable_usage crux::time)
endif()

if(CONFIG_CRUX_SOCKETS)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/sockets/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/sockets")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::sockets)
endif()
if(CONFIG_CRUX_NETIF)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/netif/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/netif")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::netif)
endif()


if(CONFIG_CRUX_SERIAL)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/serial/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/serial")
endif()

if(CONFIG_CRUX_CLI)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/cli/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/cli")
endif()

if(CONFIG_CRUX_I2C)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/i2c/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/i2c")
endif()

if(CONFIG_CRUX_SPI)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/spi/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/spi")
endif()

if(CONFIG_CRUX_LOGGING)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/logging/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/logging")
endif()

if(CONFIG_CRUX_GPIO)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/gpio/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/gpio")
endif()

if(CONFIG_CRUX_SYSTEM)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/system/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/system")
endif()

if(CONFIG_CRUX_IMAGE_STATE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/image_state/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/image_state")
endif()

# Kconfig drops a symbol with an unmet dependency and only warns, so these combinations are refused here.
if(CONFIG_CRUX_UPDATE_AGENT_SERVICE AND NOT (CONFIG_CRUX_UPDATE_AGENT AND CONFIG_CRUX_UPDATE_AGENT_COUNTER))
    message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT_SERVICE needs CONFIG_CRUX_UPDATE_AGENT_COUNTER: the service "
                        "functions provision and recover the security counter store")
endif()
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING AND NOT CONFIG_CRUX_UPDATE_AGENT_SERVICE)
    message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING needs CONFIG_CRUX_UPDATE_AGENT_SERVICE: "
                        "it acts only inside the provisioning function")
endif()
if(CONFIG_CRUX_UPDATE_AGENT)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/update_agent/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/update_agent")
endif()
# MCUboot's security counter check over the update agent's counter store, in the MCUboot image only.
if(CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/boot/counter"
        "${CMAKE_CURRENT_BINARY_DIR}/boot_counter")
endif()

if(CONFIG_CRUX_FILE_SIMULATOR OR CONFIG_CRUX_FILE_FATFS_SIMULATOR OR
   CONFIG_CRUX_FILE_FATFS_SDMMC OR CONFIG_CRUX_FILE_FATFS_RAM_DISK OR
   CONFIG_CRUX_FILE_FATFS_SDMMC_COMPILE_CHECK OR CONFIG_CRUX_FILE_RELIANCE_EDGE OR
   CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV OR
   CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK)
    # The guard of the eMMC flush correction for every File composition on an MMC disk. A File
    # sync is the provider's flush, and without the correction a disk sync does not flush a
    # turned-on eMMC cache, whatever the file system. An image with Reliance Edge is refused by the
    # adapter's own guard (fs/reliance_edge), with its own message, so this one leaves it to that.
    # CRUX_EMMC_FLUSH_CONTROL is the same test-fixture variable, honoured on native_sim only.
    set(CRUX_EMMC_FLUSH_CONTROL OFF CACHE BOOL
        "Test fixtures only: allow an MMC disk without the cache flush correction on native_sim")
    if(CRUX_EMMC_FLUSH_CONTROL AND NOT CONFIG_BOARD_NATIVE_SIM)
        message(FATAL_ERROR "CRUX_EMMC_FLUSH_CONTROL is a native_sim test fixture setting and is "
            "refused on any other board")
    endif()
    if(CONFIG_DISK_DRIVER_MMC AND NOT CONFIG_CRUX_MMC_CACHE_FLUSH AND
       NOT CRUX_EMMC_FLUSH_CONTROL AND NOT CONFIG_CRUX_FS_RELIANCE_EDGE)
        message(FATAL_ERROR "A Crux File composition on an MMC disk requires "
            "CONFIG_CRUX_MMC_CACHE_FLUSH=y, because without it a File sync does not flush the "
            "eMMC cache")
    endif()
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/file/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/file")
    if(CONFIG_CRUX_FILE_SIMULATOR OR CONFIG_CRUX_FILE_FATFS_SIMULATOR OR
       CONFIG_CRUX_FILE_FATFS_SDMMC OR CONFIG_CRUX_FILE_FATFS_RAM_DISK OR
       CONFIG_CRUX_FILE_RELIANCE_EDGE OR CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV OR
       CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK)
        cmake_language(DEFER CALL crux_assert_portable_usage crux::file)
    endif()
endif()

if(CONFIG_CRUX_MMC_CACHE_FLUSH)
    include("${CMAKE_CURRENT_LIST_DIR}/mmc_cache_flush.cmake")
endif()

# Every image with Zephyr's own TCP and the RFC 6528 initial sequence number gets the build-local tcp.c
# that refuses a connection when the key read or the hash fails, instead of falling back to
# sys_rand32_get(). There is no option: a tcp.c it does not know stops the configuration.
if(CONFIG_NET_NATIVE_TCP AND CONFIG_NET_TCP_ISN_RFC6528)
    include("${CMAKE_CURRENT_LIST_DIR}/tcp_isn_fail_closed.cmake")
endif()

# Every image with the i.MX RT TRNG driver gets the build-local driver whose entropy reads and
# power-management re-initialisation hold one mutex, as the entropy API's thread-safety note requires.
# There is no option: a driver it does not know stops the configuration.
if(CONFIG_ENTROPY_MCUX_TRNG)
    include("${CMAKE_CURRENT_LIST_DIR}/entropy_mcux_trng_lock.cmake")
endif()

# Every image whose PSA random source is the legacy RNG over the entropy driver gets the build-local copy of
# Zephyr's Mbed TLS entropy glue, which returns the error of a failed read. A source it does not know stops the
# configuration. The call runs at the end of the application's directory, because a workspace may add the Mbed TLS
# module after this one. CRUX_MBEDTLS_ENTROPY_CONTROL keeps Zephyr's source, for the negative control of
# tests/psa_entropy/zephyr only.
if(CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY)
    if(CRUX_MBEDTLS_ENTROPY_CONTROL)
        if(NOT CONFIG_BOARD_NATIVE_SIM)
            message(FATAL_ERROR "CRUX_MBEDTLS_ENTROPY_CONTROL is a native_sim test fixture setting "
                "and is refused on any other board")
        endif()
    else()
        # Only a warning, because PSA hash functions work without psa_crypto_init().
        if(NOT CONFIG_ENTROPY_HAS_DRIVER)
            message(WARNING "The image has no entropy driver (CONFIG_ENTROPY_HAS_DRIVER), so every entropy read "
                "of Mbed TLS fails and psa_crypto_init() returns an error. Only PSA functions that need no "
                "initialisation, such as hashing, work in it")
        endif()
        include("${CMAKE_CURRENT_LIST_DIR}/../cmake/CruxMbedtlsEntropy.cmake")
        cmake_language(EVAL CODE
            "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL crux_mbedtls_fail_closed_entropy)")
    endif()
endif()

if(CONFIG_DT_HAS_CRUX_FSTAB_LITTLEFS_DISK_ENABLED)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/fs/littlefs_disk"
        "${CMAKE_CURRENT_BINARY_DIR}/fs_littlefs_disk")
endif()

if(CONFIG_CRUX_FS_RELIANCE_EDGE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/fs/reliance_edge"
        "${CMAKE_CURRENT_BINARY_DIR}/fs_reliance_edge")
endif()

if(CONFIG_CRUX_FLASH_DISK)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/drivers/flash"
        "${CMAKE_CURRENT_BINARY_DIR}/drivers_flash")
endif()

if(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY OR CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE OR
        CONFIG_CRUX_BOOT_WATCHDOG)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/boot/hooks" "${CMAKE_CURRENT_BINARY_DIR}/boot_hooks")
endif()

# Either Settings File selection of Configuration: on Reliance Edge (CRUX_CONFIGURATION_SETTINGS_FILE)
# or on another mounted file system, never FatFs (CRUX_CONFIGURATION_SETTINGS_FILE_ANY_FS).
if(CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/configuration/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/configuration")
    # The Settings File backend of the pinned Zephyr hides I/O faults. The provider is built with
    # the corrected build-local copies of its sources (settings_file.cmake, patches/zephyr).
    # CRUX_SETTINGS_FILE_CONTROL keeps the unpatched backend, for the negative controls of the
    # test fixtures only.
    if(CRUX_SETTINGS_FILE_CONTROL)
        if(NOT CONFIG_BOARD_NATIVE_SIM)
            message(FATAL_ERROR "CRUX_SETTINGS_FILE_CONTROL is a native_sim test fixture setting "
                "and is refused on any other board")
        endif()
    else()
        include("${CMAKE_CURRENT_LIST_DIR}/settings_file.cmake")
    endif()
endif()

if(CONFIG_CRUX_WEB)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/web/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/web")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::web)
endif()

# The locks of TF-PSA-Crypto's core (Experimental). The option sets CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE to the
# module's header, so a product that names another file there cannot also take these locks.
if(CONFIG_CRUX_PSA_THREADING)
    if(NOT "${CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE}" STREQUAL "crux_tf_psa_user_config.h")
        message(FATAL_ERROR "CONFIG_CRUX_PSA_THREADING provides the locks through "
                            "crux_tf_psa_user_config.h, but CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE is "
                            "'${CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE}': leave one of the two out")
    endif()
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/psa_threading"
        "${CMAKE_CURRENT_BINARY_DIR}/psa_threading")
endif()

# ADR-0004 phase 0: Access, the credential store and the security events, which are wired to each
# other, so one symbol builds the three. Off by default, and an image without the symbol is unchanged.
# Each library is registered with the Zephyr link. The portable targets crux::access,
# crux::credential_store and crux::security_event are defined in the port directories: see
# components/access/ports/zephyr/CMakeLists.txt. What the three need from the rest of the image is
# refused here, at configuration, with the missing piece named.
if(CONFIG_CRUX_ACCESS)
    # The provider: the Mbed profile or wolfPSA, each with what locks it (access_psa_profile.cmake).
    include("${CMAKE_CURRENT_LIST_DIR}/access_psa_profile.cmake")
    crux_access_psa_profile(crux_access_profile)
    # wolfPSA's multipart AES-GCM, which the credential store uses, is NOT_SUPPORTED unless wolfCrypt has its
    # streaming API, and the wolfSSL module's Kconfig has no option for it. Image-wide, so that every translation
    # unit that includes wolfCrypt's AES header sees the same structure.
    if(crux_access_profile STREQUAL "wolf")
        zephyr_compile_definitions(WOLFSSL_AESGCM_STREAM)
        # A SINGLE_THREADED that no Kconfig value shows is refused when the two wolf libraries compile.
        include("${CMAKE_CURRENT_LIST_DIR}/access_psa_lock.cmake")
        crux_access_psa_lock_check()
    endif()
    if(crux_access_profile STREQUAL "mbed" AND NOT CONFIG_TF_PSA_CRYPTO_USER_CONFIG)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS needs the locks that the Mbed profile's core calls "
                            "(CONFIG_TF_PSA_CRYPTO_USER_CONFIG): set CONFIG_CRUX_PSA_THREADING=y, or "
                            "give the core locks of your own through CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE")
    endif()
    if(NOT TARGET crux::file)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS needs a Crux File provider for the credential store's "
                            "two roots: set one of the CONFIG_CRUX_FILE_* selections")
    endif()
    if(NOT CONFIG_CRUX_LOGGING)
        message(FATAL_ERROR "CONFIG_CRUX_ACCESS needs CONFIG_CRUX_LOGGING: the security events "
                            "write their records through it")
    endif()
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/access/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/access")
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/credential/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/credential")
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/security_event/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/security_event")
endif()

# Lines in a bounded set of files, a private part of File: a library of its own, so that an image
# holds it once whatever the number of its users. It is built only for a user.
if(CONFIG_CRUX_SECURITY_EVENT_STORE OR CONFIG_CRUX_LOG_FILE)
    if(NOT TARGET crux::file)
        message(FATAL_ERROR "CONFIG_CRUX_LOG_FILE and CONFIG_CRUX_SECURITY_EVENT_STORE need a Crux File "
                            "provider: set one of the CONFIG_CRUX_FILE_* selections")
    endif()
    zephyr_library_named(crux_file_lines)
    zephyr_library_sources(../components/file/src/line_files.c)
    zephyr_library_link_libraries(crux::file)
endif()

# The queue of log text, a private part of Logging whose users can be in one image: a library of its
# own, so that the image holds it once.
if(CONFIG_CRUX_LOGGING_CONSOLE_BACKEND OR CONFIG_CRUX_LOG_FILE OR CONFIG_CRUX_SYSLOG)
    zephyr_library_named(crux_log_queue)
    zephyr_library_sources(../components/logging/src/logging_console_queue.c)
    if(CONFIG_CRUX_LOG_FILE OR CONFIG_CRUX_SYSLOG)
        zephyr_library_sources(../components/logging/ports/zephyr/log_message.c)
        zephyr_library_include_directories(../components/logging/src)
    endif()
    zephyr_library_link_libraries(crux::logging)
    zephyr_library_compile_options(-Wall -Wextra -Werror)
endif()

# The file log (Experimental), after Logging, Time and File.
if(CONFIG_CRUX_LOG_FILE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/logging/file/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/log_file")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::log_file)
endif()

# The remote syslog output (Experimental), after Logging and Time.
if(CONFIG_CRUX_SYSLOG)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/logging/syslog/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/syslog")
    cmake_language(DEFER CALL crux_assert_portable_usage crux::syslog)
endif()

# The security event store (experimental): the drain's sink over Crux File, under its own symbol,
# which needs CONFIG_CRUX_ACCESS and so a File provider. The image calls
# crux_security_event_store_attach() with its File root before crux_security_event_start(). It is a
# Zephyr library with its header on the Zephyr include path, and no crux:: target of its own.
if(CONFIG_CRUX_SECURITY_EVENT_STORE)
    zephyr_library_named(crux_security_event_store)
    zephyr_library_sources(../components/security_event/store/src/security_event_store.c)
    zephyr_library_include_directories(../components/file/src)
    zephyr_include_directories(../components/security_event/store/include)
    zephyr_library_compile_definitions(
        CRUX_SECURITY_EVENT_STORE_FILE_BYTES=${CONFIG_CRUX_SECURITY_EVENT_STORE_FILE_BYTES}
        CRUX_SECURITY_EVENT_STORE_FILES=${CONFIG_CRUX_SECURITY_EVENT_STORE_FILES})
    zephyr_library_link_libraries(crux::security_event crux::file)
endif()

# ADR-0004 phase 0, slice 2: the Configuration core, the Configuration service and the status service.
# Each is off by default and added only under its symbol. The core defers to the Settings File selection
# when that is on (components/configuration/ports/zephyr/core/CMakeLists.txt).
if(CONFIG_CRUX_CONFIGURATION_CORE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/configuration/ports/zephyr/core"
        "${CMAKE_CURRENT_BINARY_DIR}/configuration_core")
endif()
if(CONFIG_CRUX_CONFIG_SERVICE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/config_service/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/config_service")
endif()
if(CONFIG_CRUX_MGMT_STATUS)
    if(NOT TARGET crux::system)
        message(FATAL_ERROR "CONFIG_CRUX_MGMT_STATUS needs CONFIG_CRUX_SYSTEM: the status service reads "
                            "the System contract")
    endif()
    if(NOT TARGET crux::netif)
        message(FATAL_ERROR "CONFIG_CRUX_MGMT_STATUS needs CONFIG_CRUX_NETIF: the status service reads "
                            "the network interface")
    endif()
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/mgmt_status/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/mgmt_status")
endif()

# ADR-0004 phase 0, slice 3: network settings, the TLS certificate module, the file service and reboot. Each
# is off by default and added only under its symbol.
if(CONFIG_CRUX_NETWORK_SETTINGS)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/network_settings/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/network_settings")
endif()
if(CONFIG_CRUX_TLS_CERTIFICATE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/tls_certificate/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/tls_certificate")
endif()
if(CONFIG_CRUX_FILE_SERVICE)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/file_service/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/file_service")
endif()
if(CONFIG_CRUX_REBOOT)
    if(NOT TARGET crux::system)
        message(FATAL_ERROR "CONFIG_CRUX_REBOOT needs CONFIG_CRUX_SYSTEM: the reboot service resets "
                            "through the System contract")
    endif()
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/reboot/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/reboot")
endif()
# The update commands (Experimental), after the update agent, the console and the File service.
if(CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/update_agent/management/ports/zephyr"
        "${CMAKE_CURRENT_BINARY_DIR}/update_agent_management")
endif()

# ADR-0004 phase 0, slice 4: the web session and web management cores. Each is off by default and added only
# under its symbol. The route sources are not built here: the application names them to crux_web_routes().
if(CONFIG_CRUX_WEB_SESSION)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/web/ports/zephyr/session"
        "${CMAKE_CURRENT_BINARY_DIR}/web_session")
endif()
if(CONFIG_CRUX_WEB_MANAGEMENT)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../components/web/ports/zephyr/management"
        "${CMAKE_CURRENT_BINARY_DIR}/web_management")
endif()

# SSH (ADR-0033, Experimental): the composition interface crux::ssh_zephyr, for <crux/ssh_zephyr.h>, and,
# at the end of the application's directory, the server, the provider and the entry points. The build waits
# for that point because the wolfSSH module and the application add sources that the settings read. It reads
# CONFIG_CRUX_SSH_CLI, CONFIG_CRUX_SSH_SFTP and the sizes of the provider from the Kconfig symbols. Without
# CONFIG_CRUX_SSH the module builds nothing for SSH.
if(CONFIG_CRUX_SSH)
    # The design gives the Mbed profile no SSH provider, and two TLS stacks are not a supported image.
    if(CONFIG_MBEDTLS OR CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)
        message(FATAL_ERROR "CONFIG_CRUX_SSH needs the Wolf profile. The Mbed profile has no SSH provider: "
                            "see docs/plans/secure-management-design.md#provider-profiles")
    endif()
    if(NOT CONFIG_WOLFSSL OR NOT CONFIG_WOLFSSH)
        message(FATAL_ERROR "CONFIG_CRUX_SSH needs CONFIG_WOLFSSL and CONFIG_WOLFSSH, from the "
                            "crux-secure-management west group")
    endif()
    if(NOT CONFIG_WOLFSSH_SETTINGS_FILE STREQUAL "crux_wolfssh_settings.h")
        message(FATAL_ERROR "CONFIG_CRUX_SSH needs CONFIG_WOLFSSH_SETTINGS_FILE=\"crux_wolfssh_settings.h\": "
                            "add components/ssh/ports/zephyr/wolf-ssh.conf to EXTRA_CONF_FILE")
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/../components/ssh/ports/zephyr/composition.cmake")
    crux_ssh_zephyr_composition()
    # The directory is expanded now and the call runs later (cmake_language(DEFER), CMake 3.19).
    cmake_language(EVAL CODE "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL crux_ssh_zephyr_compose)")
endif()

# The optional framework (ADR-0032). Added in every build so that crux_framework_image() exists and
# refuses a build without CONFIG_CRUX_FRAMEWORK; the framework's own file builds nothing without it.
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../framework" "${CMAKE_CURRENT_BINARY_DIR}/framework")
