// SPDX-License-Identifier: Apache-2.0
// The public header of the update commands, compiled as C++.
#include <crux/update_agent_cli.h>

const crux_cli_command_t *update_commands_for_cpp(size_t *count);
const crux_cli_command_t *update_commands_for_cpp(size_t *count)
{
    return crux_update_agent_cli_commands(count);
}
