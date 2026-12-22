/* SPDX-License-Identifier: Apache-2.0 */

/* The record of the pump module, the only reference to its table outside pump.c. CMakeLists.txt
 * adds this file to the target app, which Zephyr links whole. A library that an application makes
 * itself is not linked whole, and a record in it is lost without a word. */

#include "pump.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(pump, pump_commands);
