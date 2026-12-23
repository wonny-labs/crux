/* SPDX-License-Identifier: Apache-2.0 */

/* The interlock between an update and a restart in a framework image, over the update agent's own
 * core, Crux's own reboot service and the framework's two modules between them
 * (framework/src/update_start.h, framework/src/reboot_policy.h). The slots, the attempt record and
 * the bootloader are the Host fakes of tests/update_agent; the clock and the reboot ports are fakes
 * of this file.
 *
 * One thread runs everything, so each case fixes one order. An update that runs is a call of
 * crux_update_begin() that the case stops in its progress hook, where the rest of the case then
 * happens. The reset of the device returns here, and the case goes on as the same boot. */

#include "common.h"

#include "reboot_policy.h"
#include "update_start.h"

#include <crux/access.h>
#include <crux/logging.h>
#include <crux/reboot.h>
#include <crux/security_event.h>
#include <crux/time.h>

/* Crux's private ports of the reboot service. */
#include "../../../components/reboot/src/reboot_port.h"

#define STALL_MS 60000u

static uint8_t image[MEDIUM_IMAGE_MAX];
static medium_source_t source_state;
static crux_update_source_t source;

/* What happens at one point of a restart, once. */
typedef void (*step_t)(void);

static struct {
    uint64_t now_ms;
    bool on_reboot_thread;
    bool factory_reset;
    int erased;
    int resets;
    int markers;
    int ended;
    char reason[CRUX_REBOOT_REASON_SIZE];
    char late[CRUX_REBOOT_REASON_SIZE];
    char logged[512];
    step_t at_sleep;
    step_t at_planned_reset;
    step_t at_marker;
    step_t at_reset;
} device;

static void once(step_t *step)
{
    const step_t now = *step;

    *step = NULL;
    if (now != NULL) {
        now();
    }
}

/* --- fakes --- */

crux_status_t crux_monotonic_now(crux_monotonic_time_t *out)
{
    out->private_ns = (int64_t)(device.now_ms * 1000000u);
    return CRUX_OK;
}

void crux_security_event_emit(const crux_security_event_t *event)
{
    (void)event;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    const size_t length = strlen(device.logged);

    (void)level;
    (void)tag;
    (void)snprintf(&device.logged[length], sizeof device.logged - length, "%s\n", text);
    return CRUX_OK;
}

crux_access_result_t crux_access_check(crux_access_session_t session, const char *permission)
{
    (void)session;
    (void)permission;
    return CRUX_ACCESS_OK;
}

crux_status_t crux_reboot_port_reset(void)
{
    device.resets++;
    once(&device.at_reset);
    return CRUX_ERR_IO;
}

bool crux_reboot_port_sleep(uint32_t milliseconds)
{
    device.now_ms += milliseconds;
    once(&device.at_sleep);
    return true;
}

bool crux_reboot_port_events_pending(void)
{
    return false;
}

void crux_reboot_port_event(crux_reboot_event_t event, crux_access_session_t session)
{
    (void)event;
    (void)session;
}

/* --- the reboot thread, as framework/ports/zephyr/reboot_zephyr.c and framework.c have it --- */

static bool on_reboot_thread(void)
{
    return device.on_reboot_thread;
}

static bool restart_allowed(void)
{
    return true;
}

static void planned_reset(void)
{
    if (device.factory_reset && !crux_framework_update_refuses_erase()) {
        device.erased++;
    }
    once(&device.at_planned_reset);
}

static void marker_write(bool set)
{
    device.markers += set ? 1 : -1;
    once(&device.at_marker);
}

static void serve_requests(void)
{
}

static void request_ended(void)
{
    device.ended++;
}

static void refused_late(const char *reason)
{
    (void)snprintf(device.late, sizeof device.late, "%s", reason);
}

static const reboot_policy_port_t port = {
    .on_reboot_thread = on_reboot_thread,
    .restart_allowed = restart_allowed,
    .planned_reset = planned_reset,
    .marker_write = marker_write,
    .serve_requests = serve_requests,
    .work_once = crux_reboot_work_once,
    .request_ended = request_ended,
    .reset_reserve = crux_framework_update_reset_reserve,
    .reset_release = crux_framework_update_reset_release,
    .refused_late = refused_late,
};

static void pass(void)
{
    device.on_reboot_thread = true;
    crux_framework_reboot_policy_pass(&port);
    device.on_reboot_thread = false;
}

/* The policy callback, as framework/compose/supervision_start.c has it. */
static bool policy(void *context, crux_reboot_refusal_t *refusal)
{
    const char *reason = "";

    (void)context;
    if (crux_framework_reboot_policy_allow(&port, &reason)) {
        return true;
    }
    (void)snprintf(refusal->reason, sizeof refusal->reason, "%s", reason);
    return false;
}

/* --- the cases --- */

static crux_reboot_result_t ask(void)
{
    memset(device.reason, 0, sizeof device.reason);
    return crux_reboot_request((crux_access_session_t){1u}, device.reason);
}

static bool refused(void)
{
    return ask() == CRUX_REBOOT_ERR_REFUSED && strcmp(device.reason, "an update is running") == 0;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the medium fixes this signature.
static void on_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    crux_framework_update_progress();
}

static void setup(void)
{
    static const crux_reboot_config_t reboot = {.policy_kind = CRUX_REBOOT_POLICY_CALLBACK,
                                                .policy = policy};

    memset(&device, 0, sizeof device);
    device.now_ms = 5000u;
    medium_init();
    medium_set_progress_hook(on_progress);
    source = medium_source(&source_state, image, build_image(image, 1, 1, 0));
    crux_framework_update_start(&medium_config, STALL_MS);
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
    CHECK_INT(CRUX_REBOOT_OK, crux_reboot_start(&reboot));
}

static bool held(void)
{
    /* Any call that takes the lock tells; this one changes nothing when it is refused, and in IDLE
     * it is refused for its state when the lock is free. */
    return crux_update_confirm() == CRUX_UPDATE_ERR_BUSY;
}

/* Run what an update meets in the middle of its writes. */
static step_t in_update;

static void stop_in_update(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    on_progress(phase, done, total);
    if (phase == CRUX_UPDATE_STATE_BODY_WRITTEN) {
        once(&in_update);
    }
}

static void update_with(step_t step)
{
    in_update = step;
    medium_set_progress_hook(stop_in_update);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    CHECK(in_update == NULL);
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
}

/* --- no update runs at the request --- */

static void update_begins(void)
{
    CHECK(!held());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
}

static void update_is_busy(void)
{
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_begin(&source));
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_confirm());
}

static void an_update_between_the_checks_runs(void)
{
    CASE("between the two checks the agent is free, and the reset then boots the new image");
    setup();
    CHECK_INT(CRUX_REBOOT_OK, ask());
    CHECK(!held());
    device.at_sleep = update_begins;
    pass();
    CHECK_INT(1, device.resets);
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());
}

static void no_update_begins_from_the_last_check_to_the_reset(void)
{
    CASE("from the last check to the reset an update and a confirmation are busy");
    setup();
    CHECK_INT(CRUX_REBOOT_OK, ask());
    device.at_planned_reset = update_is_busy;
    device.at_marker = update_is_busy;
    device.at_reset = update_is_busy;
    pass();
    CHECK_INT(1, device.resets);
    CHECK(device.at_planned_reset == NULL && device.at_marker == NULL && device.at_reset == NULL);

    CASE("the reset did not happen: the agent is given back");
    CHECK_INT(0, device.markers);
    CHECK_INT(1, device.ended);
    CHECK(!held());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
}

static void a_second_request_leaves_the_reservation(void)
{
    const char *reason = NULL;

    CHECK(!crux_framework_reboot_policy_allow(&port, &reason));
    CHECK(reason != NULL && strcmp(reason, "an update is running") == 0);
    CHECK(held());
}

static void a_check_during_the_reset_gives_nothing_back(void)
{
    CASE("a check of another thread during the reset does not give the agent back");
    setup();
    CHECK_INT(CRUX_REBOOT_OK, ask());
    device.on_reboot_thread = false;
    device.at_reset = NULL;
    device.at_planned_reset = NULL;
    device.at_marker = NULL;
    /* The other thread, seen from inside the reset. */
    device.at_reset = a_second_request_leaves_the_reservation;
    device.on_reboot_thread = true;
    crux_framework_reboot_policy_pass(&port);
    device.on_reboot_thread = false;
    CHECK_INT(1, device.resets);
    CHECK(!held());
}

/* --- an update runs --- */

static void restart_is_refused(void)
{
    CHECK(refused());
    pass();
    CHECK_INT(0, device.resets);
    CHECK(held());
}

static void a_restart_during_an_update_is_refused(void)
{
    CASE("a restart during an update is refused with its reason, and the update goes on");
    setup();
    update_with(restart_is_refused);
    CHECK(strcmp(device.late, "") == 0);

    CASE("after the update the restart goes on");
    CHECK_INT(CRUX_REBOOT_OK, ask());
    pass();
    CHECK_INT(1, device.resets);
}

static void the_reset_comes_now(void)
{
    pass();
    CHECK_INT(0, device.resets);
    CHECK(strcmp(device.late, "an update is running") == 0);
    CHECK_INT(1, device.ended);
    CHECK(held());
}

static void an_update_that_began_after_the_request_refuses_the_reset(void)
{
    CASE("an update that began after the request refuses the reset, and the log gets the reason");
    setup();
    CHECK_INT(CRUX_REBOOT_OK, ask());
    update_with(the_reset_comes_now);
}

/* --- an update hangs --- */

static void the_limit_passes(void)
{
    device.now_ms += STALL_MS - 1u;
    CHECK(refused());
    device.now_ms += 1u;
    CHECK_INT(CRUX_REBOOT_OK, ask());
    pass();
    CHECK_INT(1, device.resets);
    CHECK(strcmp(device.late, "") == 0);
    CHECK(strstr(device.logged, "an update hangs: the restart goes on over it\n") != NULL);
    /* The reset did not happen. The lock is the update's, and nothing gave it back. */
    CHECK(held());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_reset_prepare());
}

static void a_restart_goes_on_over_a_stalled_update(void)
{
    CASE("a restart goes on over an update that has stalled for the limit, and not before");
    setup();
    update_with(the_limit_passes);
}

static void a_second_update_is_refused(void)
{
    device.now_ms += STALL_MS;
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_begin(&source));
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_confirm());
    CHECK_INT(CRUX_REBOOT_OK, ask());
    pass();
    CHECK_INT(1, device.resets);
}

static void a_refused_update_does_not_renew_the_progress(void)
{
    CASE("an update that is refused as busy does not count as progress of the stalled one");
    setup();
    update_with(a_second_update_is_refused);
}

static void the_update_goes_on_after_the_first_check(void)
{
    device.now_ms += STALL_MS;
    CHECK_INT(CRUX_REBOOT_OK, ask());
    crux_framework_update_progress();
    pass();
    CHECK_INT(0, device.resets);
    CHECK(strcmp(device.late, "an update is running") == 0);
    /* Even when it stalls again: the last check accepts only the stall that the request saw. */
    device.now_ms += STALL_MS;
    CHECK(crux_framework_update_reset_reserve(true) != NULL);
    crux_framework_update_reset_release();
    CHECK(held());
}

static void progress_after_the_request_refuses_the_reset(void)
{
    CASE("an update that goes on after the request refuses the reset");
    setup();
    update_with(the_update_goes_on_after_the_first_check);
}

/* An operation that has just taken the agent's lock and has not reported yet looks like the end of
 * the one before it, whose last report is old. A reservation made here stands in for it. */
static void an_update_that_has_not_reported_yet_is_no_stall(void)
{
    CASE("an update that has not reported yet does not look stalled by an old report");
    setup();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    device.now_ms += (uint64_t)10u * STALL_MS;
    CHECK_INT(CRUX_REBOOT_OK, ask());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    pass();
    CHECK_INT(0, device.resets);
    CHECK(strcmp(device.late, "an update is running") == 0);
    CHECK(held());
    crux_update_reset_abandon();

    CASE("a stall of an earlier request is not remembered by a later one");
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    CHECK(crux_framework_update_reset_reserve(false) == NULL); /* the old report, accepted once */
    crux_update_reset_abandon();
    CHECK(crux_framework_update_reset_reserve(false) == NULL); /* the agent is free */
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    CHECK(crux_framework_update_reset_reserve(true) != NULL);
    crux_update_reset_abandon();
}

/* Without a report nothing tells a stall: Crux did not take the progress function, or the agent has
 * not started. */
static void nothing_reported_is_no_stall(void)
{
    CASE("a zero limit never allows a restart over an update");
    setup();
    crux_framework_update_start(&medium_config, 0u);
    crux_framework_update_progress();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    device.now_ms += (uint64_t)1000u * STALL_MS;
    CHECK(refused());
    crux_update_reset_abandon();
}

static void a_restart_before_the_agent_started_goes_on(void)
{
    CASE("a restart does not need a started agent");
    setup();
    medium_init(); /* the agent forgets its start */
    CHECK_INT(CRUX_UPDATE_STATE_NOT_STARTED, state_now());
    CHECK_INT(CRUX_REBOOT_OK, ask());
    pass();
    CHECK_INT(1, device.resets);
}

/* --- a factory reset --- */

static void the_factory_reset_comes(void)
{
    device.now_ms += STALL_MS;
    device.factory_reset = true;
    CHECK_INT(CRUX_REBOOT_OK, ask());
    pass();
}

static void a_factory_reset_over_a_stalled_update_erases_nothing(void)
{
    CASE("a factory reset over a stalled update erases nothing, says so and restarts");
    setup();
    memset(device.logged, 0, sizeof device.logged);
    update_with(the_factory_reset_comes);
    CHECK_INT(0, device.erased);
    CHECK_INT(1, device.resets);
    CHECK(strstr(device.logged, "factory reset: an update hangs, nothing was removed; repeat the "
                                "factory reset after the restart\n") != NULL);

    CASE("the factory reset after it erases");
    memset(device.logged, 0, sizeof device.logged);
    CHECK_INT(CRUX_REBOOT_OK, ask());
    pass();
    CHECK_INT(1, device.erased);
    CHECK(strcmp(device.logged, "") == 0);
}

int main(void)
{
    an_update_between_the_checks_runs();
    no_update_begins_from_the_last_check_to_the_reset();
    a_check_during_the_reset_gives_nothing_back();
    a_restart_during_an_update_is_refused();
    an_update_that_began_after_the_request_refuses_the_reset();
    a_restart_goes_on_over_a_stalled_update();
    a_refused_update_does_not_renew_the_progress();
    progress_after_the_request_refuses_the_reset();
    an_update_that_has_not_reported_yet_is_no_stall();
    nothing_reported_is_no_stall();
    a_restart_before_the_agent_started_goes_on();
    a_factory_reset_over_a_stalled_update_erases_nothing();
    return harness_finish("framework_update_interlock");
}
