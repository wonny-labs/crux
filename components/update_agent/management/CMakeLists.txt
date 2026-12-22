# SPDX-License-Identifier: Apache-2.0
# The update commands of the command line registry (include/crux/update_agent_cli.h): install an
# image from a file in a File service area, and show, confirm, acknowledge or cancel an update. They
# exist only in a build with the update agent, the command line registry and the File service. The
# commands call the private event port in src/update_agent_management_port.h; a composition links
# one provider of it, the one over the security events below or its own.
if(NOT (TARGET crux_cli_api AND TARGET crux_file_service_api))
    return()
endif()

add_library(crux_update_agent_management STATIC src/update_agent_cli.c
    src/update_agent_file_source.c)
add_library(crux::update_agent_management ALIAS crux_update_agent_management)
target_include_directories(crux_update_agent_management PUBLIC include PRIVATE src)
target_link_libraries(crux_update_agent_management PUBLIC crux_cli_api
    PRIVATE crux_update_agent_api crux_file_service_api crux_access_api)
target_compile_options(crux_update_agent_management PRIVATE -Wall -Wextra -Wpedantic -Werror)
