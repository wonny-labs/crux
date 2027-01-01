/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FRAMEWORK_EVENTS_H
#define FRAMEWORK_EVENTS_H

/*
 * The framework's own security event identifiers (specification section 6.2, event list; L1), in
 * the project range of Crux security events, which starts at 0x8000. The composition zone declares
 * their names and classes to Crux when it initialises the events (framework/compose/
 * management_start.c); Crux emits the Access, configuration, credential and reboot events itself.
 * Plain integers, so a source of the portable core needs no Crux type to name them.
 */

/* An authorised operator requested a factory reset (section 5.3). The result says whether the
 * request was accepted. A request typed during a restart that resets the device before the answer
 * erases nothing and leaves no event. */
#define FRAMEWORK_EVENT_FACTORY_RESET 0x8000u
/* The boot entered safe mode (section 5.2). */
#define FRAMEWORK_EVENT_SAFE_MODE 0x8001u
/* Time synchronisation set the wall time (section 6.2: a step of the wall time). */
#define FRAMEWORK_EVENT_TIME_STEP 0x8002u
/* An administrator changed a setting of the file log. The subject is the parameter and its new
 * value, such as log.file.enabled:off. A failure means that it applies but was not saved, or that
 * it did not apply. */
#define FRAMEWORK_EVENT_LOG_CHANGED 0x8003u
/* An administrator removed the log files. A failure means that files are left. */
#define FRAMEWORK_EVENT_LOG_CLEARED 0x8004u
/* An administrator removed the crash records, on the volume and in RAM. A failure means that
 * something is left. */
#define FRAMEWORK_EVENT_CRASH_CLEARED 0x8005u
/* The start found a factory reset or a full erase in the reset record that was not reported yet
 * (section 5.7). The subject is the operation, what started it and how it ended, such as
 * reset:input:done. A failure means that it failed or did not end. A power cut can repeat it. */
#define FRAMEWORK_EVENT_RESET_REPORTED 0x8006u

#endif
