# SPDX-License-Identifier: Apache-2.0
# The framework's rules for the commands of a product, which the build check of the command line applies
# (scripts/check-cli-commands.py, docs/cli-contract.md). framework/src/cli_modules.c applies the same rules at
# the start. The two permissions are those of <crux/app_management.h>.
#
# The check reads this property at the end of the application's CMakeLists.txt, after every Zephyr module
# (components/cli/ports/zephyr/cli_commands.cmake), so the framework's place in the build is early enough.
set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS
    --modules-max "${CONFIG_CRUX_FRAMEWORK_CLI_MODULES_MAX}"
    --application-permission app.read
    --application-permission app.write)
if(NOT CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH)
    set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS
        --application-ssh-refused-by CONFIG_CRUX_FRAMEWORK_APP_COMMANDS_SSH)
endif()
