# SPDX-License-Identifier: Apache-2.0

# The composition zone of file and management as a library of its own. It is the only target that links the
# File composition interface, so the application target gets no include path to it: the boundary
# check reads includes, this file keeps the build in line with it. The library needs the Zephyr
# headers of the image (zephyr_interface); the provider itself is selected by Kconfig and
# appended to the Zephyr link by Crux, not linked here. The one source includes the port header
# of framework/src with a relative quoted path, so no include directory is added either.
add_library(crux_framework_compose STATIC storage_mount.c)
target_link_libraries(crux_framework_compose PRIVATE zephyr_interface crux::file_zephyr)
target_compile_options(crux_framework_compose PRIVATE -Wall -Wextra -Werror)

# Access: the start of the security events, the credential store, Crux Access and the configuration
# and status services, with or without web management. The libraries are Crux's public usage targets
# and give the public headers; crux::credential_store_zephyr, the composition interface of the
# factory reset, is linked here and nowhere else. The service libraries themselves are selected by
# Kconfig and appended to the Zephyr link by Crux.
if(CONFIG_CRUX_FRAMEWORK_ACCESS)
    target_sources(crux_framework_compose PRIVATE access_start.c)
    target_link_libraries(crux_framework_compose PRIVATE crux::access crux::credential_store
        crux::security_event crux::config_service crux::mgmt_status crux::system crux::time
        crux::logging crux::file crux::credential_store_zephyr)
    # Configuration saving (gap C22): crux::configuration_zephyr, the composition interface that
    # makes the Settings File provider ready, exists only with a Settings File selection, which
    # selects CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER. It is linked here and nowhere else.
    if(CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER)
        target_link_libraries(crux_framework_compose PRIVATE crux::configuration_zephyr)
    endif()
endif()

# Web management: the TLS certificate, sessions, web management and the HTTPS listener, which the
# Access start calls (web_start.h). The source is built only with the framework's web management
# symbol, so that an image without it has no TLS certificate, web server or listener. The one
# composition interface of the web start, crux::web_zephyr, is linked here and nowhere else, as
# crux::file_zephyr is. The route sources are not here: they belong to the target `app`
# (framework/management/management.cmake).
if(CONFIG_CRUX_FRAMEWORK_MANAGEMENT)
    target_sources(crux_framework_compose PRIVATE management_start.c)
    target_link_libraries(crux_framework_compose PRIVATE crux::web_zephyr crux::web_session
        crux::web_management crux::tls_certificate crux::logging)
endif()

# The serial command line: the start of the Crux serial console, with its first-account setup, on the
# UART of the devicetree alias crux-serial0. The source is built only when the framework's service
# symbol is on, which needs Crux's console symbol. crux::cli_zephyr, the composition interface of the
# console start, is linked to this library here. A record of a command module needs it as well: the framework's
# own record below, and the record file of a product, whose build file links it. The console itself is
# selected by Kconfig and appended to the Zephyr link by Crux.
if(CONFIG_CRUX_FRAMEWORK_CLI_SERIAL)
    target_sources(crux_framework_compose PRIVATE cli_start.c)
    target_link_libraries(crux_framework_compose PRIVATE crux::cli_zephyr crux::cli crux::logging)
endif()

# The file area: the start of the Crux File service, with or without SSH.
if(CONFIG_CRUX_FRAMEWORK_FILE_AREA)
    target_sources(crux_framework_compose PRIVATE file_area_start.c)
    target_link_libraries(crux_framework_compose PRIVATE crux::file_service crux::file)
endif()

# SSH: the start of the Crux SSH server, with the command line over SSH and SFTP, which reads and
# writes through the file area. crux::ssh_zephyr, the composition interface of the SSH start
# (<crux/ssh_zephyr.h>), is linked here and nowhere else; the server, the wolfSSH provider and the
# entry points are built into the application by Crux's module under CONFIG_CRUX_SSH. The Wolf
# profile carries it, or Mbed TLS with wolfCrypt for SSH (ADR-0034).
if(CONFIG_CRUX_FRAMEWORK_SSH)
    target_sources(crux_framework_compose PRIVATE ssh_start.c)
    target_link_libraries(crux_framework_compose PRIVATE crux::ssh_zephyr crux::logging)
endif()

# The composition part of health supervision: the framework's status items, its commands of the
# serial command line and, with Crux Reboot, the reboot service with the framework's callback policy.
# The framework's reboot thread (framework/ports/zephyr) carries out the requests; no Crux reboot worker starts.
if(CONFIG_CRUX_FRAMEWORK_SUPERVISION)
    target_sources(crux_framework_compose PRIVATE supervision_start.c)
    target_link_libraries(crux_framework_compose PRIVATE crux::mgmt_status crux::logging)
    # The progress function of the Crux service threads (gap C8): the composition interface exists
    # with Crux Thread, which every Crux service thread needs.
    if(TARGET crux::service_priority_zephyr)
        target_link_libraries(crux_framework_compose PRIVATE crux::service_priority_zephyr)
    endif()
    # The types of framework/src/update_start.h, whose interlock gets the reports of the update agent.
    if(CONFIG_CRUX_FRAMEWORK_UPDATE)
        target_link_libraries(crux_framework_compose PRIVATE crux::update_agent)
    endif()
    if(CONFIG_CRUX_FRAMEWORK_REBOOT)
        target_link_libraries(crux_framework_compose PRIVATE crux::reboot)
    endif()
    # A restart waits for a save of the network settings.
    if(CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS)
        target_link_libraries(crux_framework_compose PRIVATE crux::network_settings)
    endif()
    # The record of the framework's own commands. It goes into the Zephyr library crux_framework,
    # which Zephyr links whole: nothing refers to a record, so the linker would drop it from the
    # plain library of this zone. The library gets the console's composition interface here and not
    # in framework/CMakeLists.txt, because only this zone may use it.
    if(CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI)
        target_sources(crux_framework PRIVATE "${CMAKE_CURRENT_LIST_DIR}/supervision_record.c")
        target_link_libraries(crux_framework PRIVATE crux::cli_zephyr)
    endif()
endif()

# The commands of the crash records on the volume and their record, in the Zephyr library
# crux_framework for the same reason as the record above.
if(CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE AND CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI)
    target_sources(crux_framework PRIVATE "${CMAKE_CURRENT_LIST_DIR}/crash_commands_record.c"
        "${CMAKE_CURRENT_LIST_DIR}/../../framework/src/crash_commands.c")
endif()

# The commands of the log files and their record, in the Zephyr library crux_framework for the same
# reason as the record above.
if(CONFIG_CRUX_FRAMEWORK_LOG_FILE AND CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI)
    target_sources(crux_framework PRIVATE "${CMAKE_CURRENT_LIST_DIR}/log_file_record.c"
        "${CMAKE_CURRENT_LIST_DIR}/../../framework/src/log_file_commands.c")
endif()
