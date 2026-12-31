/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_SYSTEM_PORT_H
#define CRUX_SYSTEM_PORT_H
#include <crux/system.h>
typedef struct {
    bool running;
    bool expired;
} system_watchdog_probe_t;
bool crux_system_context_allowed(void);
crux_status_t system_port_lock(void);
void system_port_unlock(void);
bool crux_watchdog_is_emulated(void);
/* Pure profile validation; no device effects. */
crux_status_t crux_watchdog_validate_timeout(uint32_t timeout_ms);
crux_status_t crux_watchdog_probe(system_watchdog_probe_t *out);
/* The composition's choice: may the start take over a watchdog that runs already? No effects. */
bool crux_watchdog_hand_over_allowed(void);
/* Called once after ownership admission; failure may have irreversible effects. The watchdog runs
 * already only where hand-over is allowed. The port then refuses settings that differ from its own
 * and that it cannot change, except the pause for a debugger, sets the time and feeds at once,
 * because the time counts from there. */
crux_status_t crux_watchdog_impl_start(uint32_t timeout_ms);
crux_status_t crux_watchdog_impl_feed(void);
crux_status_t crux_system_reset_status(void);
/* Outside metadata lock. Never returns OK; native success is nonreturning. */
crux_status_t crux_system_impl_reset(void);
/* Pure service selection: an absent service is distinct from invalid lifecycle. */
bool crux_reset_cause_supported(void);
/* Port normalizes native bits and validates raw supported/reported consistency. */
crux_status_t crux_reset_cause_get(crux_reset_cause_t *out);
crux_status_t crux_reset_cause_clear(void);
#endif
