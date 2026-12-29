/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FRAMEWORK_TEST_H
#define CRUX_FRAMEWORK_TEST_H

/*
 * Fault injection for the native_sim scenarios of the framework. It exists only in an
 * image with CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION, which depends on native_sim, so no
 * board image can carry it. A scenario arms the first three before crux_framework_start(),
 * once per boot; the service and channel faults can be armed and changed at any time.
 */

typedef enum {
    CRUX_FRAMEWORK_FAULT_NONE = 0,
    /* The startup step of that name stalls inside its deadline window and never returns. */
    CRUX_FRAMEWORK_FAULT_STEP_STALL,
    /* The framework's reboot thread ("reboot") stops feeding its channel, or the reports of the
     * Crux service thread of that name ("event drain", "web session", "web management" or
     * "console") stop feeding its channel (gap C8). For "time" the thread of time synchronisation
     * runs on and only its progress reports stop, which raises an alarm; this one can also be
     * armed while the thread runs, once per boot and with no other fault armed before, and taken
     * back with CRUX_FRAMEWORK_FAULT_NONE. */
    CRUX_FRAMEWORK_FAULT_THREAD_STALL,
    /* The supervisor thread raises a fatal error once startup has ended. */
    CRUX_FRAMEWORK_FAULT_FATAL,
    /* The service of that name ("network", "storage", "access", "configuration", "status", "time",
     * "web" or "command-line") reads as failed until CRUX_FRAMEWORK_FAULT_SERVICE_UP. Kept
     * apart from the fault above: arming it changes no other fault. */
    CRUX_FRAMEWORK_FAULT_SERVICE_DOWN,
    /* The service of that name reads its own health again. */
    CRUX_FRAMEWORK_FAULT_SERVICE_UP,
    /* The activation of the application's channel of that name is refused (specification section
     * 4.4, partial activation). Kept apart from the faults above. */
    CRUX_FRAMEWORK_FAULT_CHANNEL_REFUSED,
} crux_framework_fault_t;

/* Arm one fault. Returns 0, or -1 for an unknown fault or a missing or unknown name. Any thread. */
int crux_framework_inject(crux_framework_fault_t fault, const char *name);

#endif
