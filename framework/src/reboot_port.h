/* SPDX-License-Identifier: Apache-2.0 */
#ifndef REBOOT_PORT_H
#define REBOOT_PORT_H

#include "factory_reset.h"

/*
 * The framework's reboot thread (framework/ports/zephyr/reboot_zephyr.c), which carries out the
 * restarts that operators request through Crux Reboot. Start it once, after Crux Reboot has started
 * with the framework's policy (reboot_policy.h). Returns 0, or -1 on a second call.
 */
int crux_framework_reboot_port_start(void);

/* A progress report of the update agent. On the reboot thread it feeds the watchdog channel of that
 * thread, because the read of a whole image there can take longer than its reload period. On any
 * other thread it does nothing. It takes no lock and never waits. */
void crux_framework_reboot_port_progress(void);

/* What a thread of device management needs to ask this thread for a factory reset. */
const factory_reset_port_t *crux_framework_reboot_port_factory_reset(void);

#endif
