/* SPDX-License-Identifier: Apache-2.0 */

#include "recovery.h"

#include <stdio.h>
#include <string.h>

#include <crux/system.h>

#include "retained_port.h"

/* The policy's copies of the reset flags must be Crux's values. Both sides are cast: the two sets
 * are constants of different anonymous enums, and GCC rejects comparing those. */
_Static_assert((uint32_t)BOOT_CAUSE_POR == (uint32_t)CRUX_RESET_CAUSE_POR, "POR flag");
_Static_assert((uint32_t)BOOT_CAUSE_PIN == (uint32_t)CRUX_RESET_CAUSE_PIN, "PIN flag");
_Static_assert((uint32_t)BOOT_CAUSE_SOFTWARE == (uint32_t)CRUX_RESET_CAUSE_SOFTWARE,
               "SOFTWARE flag");
_Static_assert((uint32_t)BOOT_CAUSE_WATCHDOG == (uint32_t)CRUX_RESET_CAUSE_WATCHDOG,
               "WATCHDOG flag");
_Static_assert((uint32_t)BOOT_CAUSE_DEBUG == (uint32_t)CRUX_RESET_CAUSE_DEBUG, "DEBUG flag");
_Static_assert((uint32_t)BOOT_CAUSE_CPU_LOCKUP == (uint32_t)CRUX_RESET_CAUSE_CPU_LOCKUP,
               "CPU_LOCKUP flag");

/* The region as the framework last wrote it, and the record that step 1 reported. Both change
 * only under crux_framework_retained_port_lock(). */
static boot_region_t region;
static boot_fault_t reported;
static bool reported_valid;
/* Whether this boot has taken the region over and counted its record, in step 1 or on the fault
 * path. LOADING is the fault path reading the region: a fault in that read enters the handler
 * again, which must neither read nor write the region, so that the next boot finds it as it was. */
static enum { NOT_LOADED, LOADING, LOADED } load_state;
/* The reset cause that step 1 captured and cleared, for a fault before step 1 has decided. */
static bool cause_known;
static uint32_t known_causes;
/* The calls of crux_framework_recovery_restart() whose reset has not happened yet, and the record
 * that the first of them replaced. */
static unsigned int restarting;
static boot_fault_t before_restart;

/* Encode and write under the lock that the caller holds. */
static void store(void)
{
    uint8_t bytes[BOOT_REGION_SIZE];

    crux_framework_boot_region_encode(&region, bytes);
    (void)crux_framework_retained_port_write(bytes, sizeof bytes);
}

/* Read the region and decide the boot from it and from the causes in *in. Changes no state here. */
static void read_and_decide(boot_input_t *in, recovery_boot_t *result)
{
    uint8_t bytes[BOOT_REGION_SIZE];

    memset(result, 0, sizeof *result);
    result->retained = crux_framework_retained_port_present();
    in->region_valid = result->retained && crux_framework_retained_port_read(bytes, sizeof bytes) &&
                       crux_framework_boot_region_decode(bytes, &in->region);
    result->region_valid = in->region_valid;
    if (!crux_framework_boot_decide(in, &result->decision)) {
        /* Only a threshold of zero gets here, and Kconfig refuses one: count nothing. */
        crux_framework_boot_region_init(&result->decision.region, in->image_id);
    }
}

/* The parameters keep the order of recovery.h, which callers and its host tests name. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters) */
void crux_framework_recovery_boot(bool cause_captured, uint32_t causes, uint32_t image_id,
                                  uint8_t threshold, uint8_t restart_limit, recovery_boot_t *out)
{
    boot_input_t in;
    recovery_boot_t result;

    memset(&in, 0, sizeof in);
    in.cause_captured = cause_captured;
    in.causes = causes;
    in.image_id = image_id;
    in.threshold = threshold;
    in.restart_limit = restart_limit;
    read_and_decide(&in, &result);

    const unsigned int key = crux_framework_retained_port_lock();

    region = result.decision.region;
    reported = result.decision.fault;
    reported_valid = result.decision.fault_reported;
    load_state = LOADED;
    restarting = 0u;
    store();
    crux_framework_retained_port_unlock(key);
    if (out != NULL) {
        *out = result;
    }
}

void crux_framework_recovery_cause(uint32_t causes)
{
    const unsigned int key = crux_framework_retained_port_lock();

    known_causes = causes;
    cause_known = true;
    crux_framework_retained_port_unlock(key);
}

/* The order of crux_framework_recovery_boot(). */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters) */
void crux_framework_recovery_load(uint32_t image_id, uint8_t threshold, uint8_t restart_limit)
{
    const unsigned int key = crux_framework_retained_port_lock();

    if (load_state == NOT_LOADED) {
        boot_input_t in;
        recovery_boot_t result;

        load_state = LOADING;
        memset(&in, 0, sizeof in);
        in.cause_captured = cause_known;
        in.causes = known_causes;
        in.image_id = image_id;
        in.threshold = threshold;
        in.restart_limit = restart_limit;
        read_and_decide(&in, &result);
        region = result.decision.region;
        load_state = LOADED;
    }
    crux_framework_retained_port_unlock(key);
}

/* Whether this boot has left no record yet: once the region is loaded, only this boot can have left
 * one that is not consumed. Under the lock. */
static bool record_free(void)
{
    return region.fault.reason == BOOT_FAULT_NONE || region.fault.consumed;
}

void crux_framework_recovery_fault(boot_fault_reason_t reason, const char *name, uint32_t uptime_ms,
                                   uint32_t detail)
{
    const unsigned int key = crux_framework_retained_port_lock();

    /* A restart record gives way: the fault must not pass as the restart that it came into. */
    if (load_state != LOADING && (record_free() || region.fault.reason == BOOT_FAULT_RESTART)) {
        const boot_fault_info_t info = {reason, name, uptime_ms, detail};

        crux_framework_boot_fault_set(&region, &info);
        store();
    }
    crux_framework_retained_port_unlock(key);
}

bool crux_framework_recovery_restart(const char *name, uint32_t uptime_ms)
{
    const unsigned int key = crux_framework_retained_port_lock();
    const bool loaded = load_state == LOADED;

    if (loaded) {
        if (record_free()) {
            before_restart = region.fault;
            crux_framework_boot_restart_set(&region, name, uptime_ms);
            store();
        }
        restarting++;
    }
    crux_framework_retained_port_unlock(key);
    return loaded;
}

void crux_framework_recovery_cancel_restart(void)
{
    const unsigned int key = crux_framework_retained_port_lock();

    if (restarting > 0u) {
        restarting--;
        if (restarting == 0u && !record_free() && region.fault.reason == BOOT_FAULT_RESTART) {
            region.fault = before_restart;
            store();
        }
    }
    crux_framework_retained_port_unlock(key);
}

void crux_framework_recovery_clear_counter(void)
{
    const unsigned int key = crux_framework_retained_port_lock();

    crux_framework_boot_counter_clear(&region);
    if (before_restart.reason == BOOT_FAULT_RESTART) {
        before_restart.detail = 0u; /* also when the restart under way is refused */
    }
    store();
    crux_framework_retained_port_unlock(key);
}

void crux_framework_recovery_marker(bool set)
{
    const unsigned int key = crux_framework_retained_port_lock();

    crux_framework_boot_marker_set(&region, set);
    store();
    crux_framework_retained_port_unlock(key);
}

uint8_t crux_framework_recovery_counter(void)
{
    const unsigned int key = crux_framework_retained_port_lock();
    const uint8_t counter = region.counter;

    crux_framework_retained_port_unlock(key);
    return counter;
}

void crux_framework_recovery_last_fault_text(char *text, size_t size)
{
    if (text == NULL || size == 0u) {
        return;
    }
    const unsigned int key = crux_framework_retained_port_lock();
    const boot_fault_t fault = reported;
    const bool valid = reported_valid;

    crux_framework_retained_port_unlock(key);
    if (!valid) {
        (void)snprintf(text, size, "none");
    } else if (fault.name[0] != '\0') {
        (void)snprintf(text, size, "%s %s %lu", crux_framework_boot_fault_reason_name(fault.reason),
                       fault.name, (unsigned long)fault.uptime_ms);
    } else {
        (void)snprintf(text, size, "%s reason-%lu %lu",
                       crux_framework_boot_fault_reason_name(fault.reason),
                       (unsigned long)fault.detail, (unsigned long)fault.uptime_ms);
    }
}
