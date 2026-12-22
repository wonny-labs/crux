/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The record of the framework's own commands, which puts their table into the image. The command
 * line start (cli_start.c) collects it with the records of the other modules, so no call names the
 * table. CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI builds this file.
 *
 * It belongs to the composition zone, which alone may include <crux/cli_zephyr.h>, and is compiled
 * into the Zephyr library crux_framework (CMakeLists.txt of this directory): Zephyr links its
 * libraries whole, while the zone's own library would lose an object that nothing refers to.
 */

#include "supervision_start.h"

#include <crux/cli_zephyr.h>

CRUX_CLI_MODULE(crux_framework, crux_framework_supervision_commands);
