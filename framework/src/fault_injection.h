/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FAULT_INJECTION_H
#define FAULT_INJECTION_H

/*
 * The queries behind <crux/fwk/framework_test.h>. Without
 * CONFIG_CRUX_FWK_FAULT_INJECTION every query answers false, as inline functions,
 * so the framework calls them unconditionally and a board image compiles them away.
 */

#include <stdbool.h>

#ifdef CONFIG_CRUX_FWK_FAULT_INJECTION
bool crux_fwk_fault_injection_step_stalls(const char *step);
bool crux_fwk_fault_injection_thread_stalls(const char *thread);
/* True once, when the fatal error is armed. */
bool crux_fwk_fault_injection_fatal_due(void);
/* True while the service (service_id_t) is injected down. */
bool crux_fwk_fault_injection_service_down(int service);
/* True when the application channel of that name is to be refused. */
bool crux_fwk_fault_injection_channel_refused(const char *name);
#else
static inline bool crux_fwk_fault_injection_step_stalls(const char *step)
{
    (void)step;
    return false;
}
static inline bool crux_fwk_fault_injection_thread_stalls(const char *thread)
{
    (void)thread;
    return false;
}
static inline bool crux_fwk_fault_injection_fatal_due(void)
{
    return false;
}
static inline bool crux_fwk_fault_injection_service_down(int service)
{
    (void)service;
    return false;
}
static inline bool crux_fwk_fault_injection_channel_refused(const char *name)
{
    (void)name;
    return false;
}
#endif

#endif
