/* SPDX-License-Identifier: Apache-2.0 */

/* The health check of a new image (framework/src/update_trial.h) over the update agent's own core,
 * the framework's interlock and its trial reset. The slots, the attempt record and the bootloader
 * are the Host fakes of tests/update_agent, so a "reverted" here is the bootloader model's. The
 * clock, the health, the log and the events are fakes of this file. The reset of the device returns
 * here, and a case that needs the next boot calls medium_reboot(). */

#include "common.h"

#include "reboot_policy.h"
#include "update_start.h"
#include "update_trial.h"

#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux/time.h>

#include <pthread.h>

#define DEADLINE_MS ((uint64_t)900000u)
#define STABLE_MS ((uint64_t)300000u)
#define STALL_MS 60000u

static uint8_t image[MEDIUM_IMAGE_MAX];
static medium_source_t source_state;
static crux_update_source_t source;

static struct {
    uint64_t now_ms;
    image_health_inputs_t health;
    bool startup_ended;
    int resets;
    int stops;
    void (*at_settle)(void);
    void (*at_stop)(void);
    void (*at_health)(void);
    int confirmed_events;
    int failed_events;
    int outcome_events;
    bool event_named_somebody;
    char subject[32];
    char logged[2048];
} device;

/* --- fakes --- */

crux_status_t crux_monotonic_now(crux_monotonic_time_t *out)
{
    out->private_ns = (int64_t)(device.now_ms * 1000000u);
    return CRUX_OK;
}

void crux_security_event_emit(const crux_security_event_t *event)
{
    device.confirmed_events += event->id == CRUX_SECURITY_EVENT_ID_UPDATE_CONFIRMED ? 1 : 0;
    device.failed_events += event->id == CRUX_SECURITY_EVENT_ID_UPDATE_FAILED ? 1 : 0;
    device.outcome_events += event->id == CRUX_SECURITY_EVENT_ID_UPDATE_OUTCOME ? 1 : 0;
    device.event_named_somebody = event->user != NULL || event->source_length != 0u;
    (void)snprintf(device.subject, sizeof device.subject, "%s",
                   event->subject != NULL ? event->subject : "");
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

/* --- the reboot thread, as framework/ports/zephyr/reboot_zephyr.c and framework.c have it --- */

static bool on_reboot_thread(void)
{
    return true;
}

static bool restart_allowed(void)
{
    return device.startup_ended;
}

static void planned_reset(void)
{
    device.stops++;
    if (device.at_stop != NULL) {
        device.at_stop();
    }
}

static void marker_write(bool set)
{
    (void)set;
    CHECK(false); /* a trial reset carries no operator reset marker */
}

static void nothing(void)
{
}

static bool no_work(void)
{
    return false;
}

static void refused_late(const char *reason)
{
    (void)reason;
}

static const reboot_policy_port_t policy = {
    .on_reboot_thread = on_reboot_thread,
    .restart_allowed = restart_allowed,
    .planned_reset = planned_reset,
    .marker_write = marker_write,
    .serve_requests = nothing,
    .work_once = no_work,
    .request_ended = nothing,
    .reset_reserve = crux_framework_update_reset_reserve,
    .reset_release = crux_framework_update_reset_release,
    .refused_late = refused_late,
};

static void settle(void)
{
    if (device.at_settle != NULL) {
        device.at_settle();
    }
}

static void device_reset(void)
{
    device.resets++;
}

static const reboot_trial_reset_t trial_reset = {settle, crux_framework_update_trial_wanted,
                                                 crux_framework_update_trial_kept, device_reset};

static const char *reset_now(void)
{
    return crux_framework_reboot_policy_trial_reset(&policy, &trial_reset);
}

static void health(image_health_inputs_t *inputs)
{
    *inputs = device.health;
    if (device.at_health != NULL) {
        device.at_health();
    }
}

static uint64_t uptime_ms(void)
{
    return device.now_ms;
}

/* --- the cases --- */

static bool logged(const char *text)
{
    return strstr(device.logged, text) != NULL;
}

static int logged_times(const char *text)
{
    int times = 0;

    for (const char *at = strstr(device.logged, text); at != NULL; at = strstr(at + 1, text)) {
        times++;
    }
    return times;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the medium fixes this signature.
static void on_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    crux_framework_update_progress();
}

/* A boot whose services and application are healthy from the first pass on. */
static void boot(void)
{
    static const image_trial_config_t config = {DEADLINE_MS, STABLE_MS};
    static const update_trial_port_t port = {health, uptime_ms, reset_now};

    memset(&device, 0, sizeof device);
    device.now_ms = 1000u;
    device.startup_ended = true;
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    device.health.application = APP_RUNNING;
    device.health.configuration_compatible = true;
    for (int service = 0; service < SERVICE_COUNT; service++) {
        device.health.health[service] = SERVICE_HEALTHY;
    }
    medium_set_progress_hook(on_progress);
    crux_framework_update_start(&medium_config, STALL_MS);
    crux_framework_update_trial_start(&config, &port);
}

/* 1.0.0 is confirmed in slot 0; 1.1.0 is installed and boots on trial from slot 1. */
static void boot_on_trial(void)
{
    medium_init();
    boot();
    source = medium_source(&source_state, image, build_image(image, 1, 1, 0));
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    medium_reboot();
    boot();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(1, running_slot_now());
    device.outcome_events = 0;
}

static void pass_at(uint64_t now_ms)
{
    device.now_ms = now_ms;
    crux_framework_update_trial_pass();
}

/* The passes of the reboot thread, twice a second. */
static void run_to(uint64_t now_ms)
{
    while (device.now_ms + 500u < now_ms) {
        pass_at(device.now_ms + 500u);
    }
    pass_at(now_ms);
}

static crux_image_slot_t slot_after_a_reset(void)
{
    medium_reboot();
    boot();
    return running_slot_now();
}

static void a_healthy_image_is_confirmed_once(void)
{
    CASE("an image that stays healthy for the stable period is confirmed, once and by nobody");
    boot_on_trial();
    run_to(1500u + STABLE_MS - 1u);
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(0, device.confirmed_events);
    run_to(1500u + STABLE_MS);
    CHECK_INT(CRUX_UPDATE_STATE_OUTCOME, state_now());
    CHECK_INT(1, device.confirmed_events);
    CHECK(!device.event_named_somebody);
    CHECK(logged("the running image is healthy: confirmed\n"));

    CASE("after it nothing more happens, also when the health is lost at the deadline");
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(1, device.confirmed_events);
    CHECK_INT(0, device.failed_events);
    CHECK_INT(0, device.resets);

    CASE("and the image stays after a reset");
    CHECK_INT(1, slot_after_a_reset());
    CHECK_INT(CRUX_UPDATE_STATE_OUTCOME, state_now());
}

static void a_confirmed_image_is_left_alone(void)
{
    CASE("a confirmed image has no deadline, however unhealthy it is");
    medium_init();
    boot();
    memset(device.logged, 0, sizeof device.logged);
    device.health.device = CRUX_FRAMEWORK_DEVICE_RECOVERY;
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.confirmed_events + device.failed_events);
    CHECK(strcmp(device.logged, "") == 0);
}

static void an_unhealthy_image_is_reverted_at_the_deadline(void)
{
    CASE("an image that is not healthy at the deadline ends in one planned reset");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS - 1u);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.failed_events);
    run_to(DEADLINE_MS);
    CHECK_INT(1, device.resets);
    CHECK_INT(1, device.stops);
    CHECK_INT(1, device.failed_events);
    CHECK(strcmp(device.subject, "not_healthy") == 0);
    CHECK(!device.event_named_somebody);
    CHECK(logged("the running image is not healthy at the trial deadline: device state\n"));

    CASE("a reset that did not happen is tried again, and the event is not repeated");
    run_to(DEADLINE_MS + UPDATE_TRIAL_RETRY_MS - 1u);
    CHECK_INT(1, device.resets);
    run_to(DEADLINE_MS + UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(2, device.resets);
    CHECK_INT(1, device.failed_events);
    CHECK_INT(1, logged_times("The reset did not happen"));

    CASE("the reset returns to the previous image, and the next start records it");
    CHECK_INT(0, slot_after_a_reset());
    CHECK_INT(1, device.outcome_events);
    CHECK(strcmp(device.subject, "reverted") == 0);
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
}

static void an_application_that_keeps_stopping_is_never_healthy(void)
{
    CASE("an application that stops within each stable period reverts the image");
    boot_on_trial();
    while (device.now_ms + STABLE_MS < DEADLINE_MS) {
        run_to(device.now_ms + STABLE_MS - 1000u);
        device.health.application = APP_FAULT;
        pass_at(device.now_ms + 500u);
        device.health.application = APP_RUNNING;
    }
    run_to(DEADLINE_MS);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(1, device.resets);
    CHECK(logged("not healthy at the trial deadline: application\n"));
}

static void an_operator_confirms_first(void)
{
    CASE("an operator who confirms first ends the check");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(STABLE_MS);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.confirmed_events + device.failed_events);
    CHECK_INT(1, logged_times("the running image was confirmed by a command\n"));

    CASE("one who confirms before the first pass leaves nothing to check and nothing to say");
    boot_on_trial();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.confirmed_events + device.failed_events);
    CHECK(!logged("the running image was confirmed by a command\n"));
}

static void confirm_by_command(void)
{
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
}

static void an_operator_confirms_while_the_reset_waits(void)
{
    CASE("an operator who confirms while the reset waits keeps the image and the application");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    device.at_settle = confirm_by_command;
    run_to(DEADLINE_MS);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.stops);
    device.at_settle = NULL;
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
    CHECK_INT(1, slot_after_a_reset());
}

static void an_operator_confirms_in_the_pass_at_the_deadline(void)
{
    CASE("a command that confirms within the pass at the deadline leaves no false record");
    boot_on_trial();
    device.now_ms = DEADLINE_MS - STABLE_MS - 500u;
    run_to(DEADLINE_MS - 500u);
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    device.at_health = confirm_by_command;
    pass_at(DEADLINE_MS);
    device.at_health = NULL;
    CHECK(!logged("the running image could not be confirmed"));
    CHECK(!logged("no return to the previous image"));
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.confirmed_events + device.failed_events);
    CHECK_INT(1, logged_times("the running image was confirmed by a command\n"));
}

static void an_image_that_is_healthy_too_late_is_reverted(void)
{
    CASE("an image that is first seen healthy after the deadline is not confirmed");
    boot_on_trial();
    device.health.application = APP_ABSENT;
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS - 500u);
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(DEADLINE_MS + 2000u);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(1, device.resets);
    CHECK_INT(1, device.failed_events);
    CHECK(strcmp(device.subject, "not_healthy") == 0);
    CHECK(logged("the running image became healthy only after the trial deadline\n"));
    CHECK_INT(0, slot_after_a_reset());
}

static void a_restart_of_the_application_between_two_passes_counts(void)
{
    CASE("an application that restarts between two passes needs the whole stable period again");
    boot_on_trial();
    run_to(1000u + STABLE_MS);
    device.health.application_starts++;
    run_to(1000u + 2u * STABLE_MS);
    CHECK_INT(0, device.confirmed_events);
    run_to(1500u + 2u * STABLE_MS);
    CHECK_INT(1, device.confirmed_events);
}

static void a_confirmation_that_fails_is_tried_again(void)
{
    CASE("a confirmation that could not be written is recorded once and tried again");
    boot_on_trial();
    run_to(1000u + STABLE_MS);
    image_state_host_fail_nth_write(1);
    run_to(1500u + STABLE_MS);
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(1, device.failed_events);
    CHECK(strcmp(device.subject, "confirm") == 0);
    image_state_host_fail_nth_write(1);
    run_to(1500u + STABLE_MS + UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(1, device.failed_events);
    CHECK_INT(0, device.confirmed_events);
    run_to(1500u + STABLE_MS + 2u * UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(1, device.confirmed_events);
    CHECK_INT(1, slot_after_a_reset());
}

static void a_confirmation_that_never_succeeds_ends_at_the_deadline(void)
{
    CASE("an image that cannot be confirmed is reset at the deadline, with the true reason");
    boot_on_trial();
    while (device.now_ms < DEADLINE_MS - 500u) {
        image_state_host_fail_nth_write(1);
        pass_at(device.now_ms + 500u);
    }
    CHECK_INT(0, device.resets);
    image_state_host_fail_nth_write(1);
    pass_at(DEADLINE_MS);
    CHECK_INT(1, device.resets);
    CHECK_INT(1, device.failed_events);
    CHECK(strcmp(device.subject, "confirm") == 0);
    CHECK(logged("the running image could not be confirmed until the trial deadline\n"));
}

static void a_busy_agent_is_no_failure(void)
{
    CASE("a confirmation that finds the agent busy waits, without a record");
    boot_on_trial();
    run_to(1000u + STABLE_MS);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    run_to(5000u + STABLE_MS);
    CHECK_INT(0, device.failed_events + device.confirmed_events);
    crux_update_reset_abandon();
    pass_at(device.now_ms + 500u);
    CHECK_INT(1, device.confirmed_events);
}

/* At the deadline the previous image is verified, and the reset is refused for another reason. The
 * next try is at RETRY_MS. */
#define RETRY_MS (DEADLINE_MS + UPDATE_TRIAL_RETRY_MS)

static void the_reset_is_refused_once(void)
{
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    device.startup_ended = false;
    run_to(DEADLINE_MS);
    CHECK_INT(0, device.resets);
    device.startup_ended = true;
}

/* The command's write hangs: the passes of the reboot thread go on inside it. */
static void the_deadline_passes_in_the_write(void)
{
    image_state_host_set_write_hook(NULL);
    device.now_ms = RETRY_MS;
    crux_framework_update_progress();
    pass_at(RETRY_MS);
    CHECK_INT(0, device.resets);
    pass_at(RETRY_MS + STALL_MS);
    CHECK_INT(1, device.resets);
}

static void a_confirmation_that_hangs_does_not_keep_the_image(void)
{
    CASE("a command whose confirmation hangs holds the reset only for the stall limit");
    the_reset_is_refused_once();
    image_state_host_set_write_hook(the_deadline_passes_in_the_write);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK(logged("an update hangs: the restart goes on over it\n"));
}

static void the_deadline_passes_before_the_check(void)
{
    image_state_host_set_write_hook(NULL);
    device.now_ms = DEADLINE_MS;
    crux_framework_update_progress();
    pass_at(DEADLINE_MS);
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(DEADLINE_MS + ((uint64_t)2u * STALL_MS));
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.stops);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(1, logged_times("the previous image could not be checked"));
    /* Every later pass finds the agent busy again, and says nothing. */
    memset(device.logged, 0, sizeof device.logged);
    for (unsigned int i = 1u; i <= 4u; i++) {
        pass_at(DEADLINE_MS + ((uint64_t)2u * STALL_MS) + ((uint64_t)i * 500u));
    }
    CHECK(strcmp(device.logged, "") == 0);
}

static void without_the_check_there_is_no_reset(void)
{
    CASE("a command that hangs before the previous image was checked keeps the device running");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS - 1000u);
    image_state_host_set_write_hook(the_deadline_passes_before_the_check);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
    CHECK_INT(1, slot_after_a_reset());

    CASE("an agent that is free again is asked again, and the reset follows");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    run_to(DEADLINE_MS);
    CHECK_INT(0, device.resets);
    crux_update_reset_abandon();
    run_to(RETRY_MS);
    CHECK_INT(1, device.resets);
    CHECK_INT(0, slot_after_a_reset());
}

/* A command on its own thread, whose write waits until the application stops. */
static struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t changed;
    bool in_write;
    bool go_on;
    crux_update_result_t result;
} command = {.lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER};

static void wait_for(const bool *flag)
{
    while (!*flag) {
        (void)pthread_cond_wait(&command.changed, &command.lock);
    }
}

static void wait_in_the_write(void)
{
    (void)pthread_mutex_lock(&command.lock);
    command.in_write = true;
    (void)pthread_cond_broadcast(&command.changed);
    wait_for(&command.go_on);
    (void)pthread_mutex_unlock(&command.lock);
}

static void *confirm_on_a_thread(void *argument)
{
    (void)argument;
    command.result = crux_update_confirm();
    return NULL;
}

static void the_write_goes_on(void)
{
    (void)pthread_mutex_lock(&command.lock);
    command.go_on = true;
    (void)pthread_cond_broadcast(&command.changed);
    (void)pthread_mutex_unlock(&command.lock);
    CHECK_INT(0, pthread_join(command.thread, NULL));
}

static void a_confirmation_that_goes_on_during_the_stop_keeps_the_image(void)
{
    CASE("a hung confirmation that ends while the application stops keeps the image");
    the_reset_is_refused_once();
    image_state_host_set_write_hook(wait_in_the_write);
    CHECK_INT(0, pthread_create(&command.thread, NULL, confirm_on_a_thread, NULL));
    (void)pthread_mutex_lock(&command.lock);
    wait_for(&command.in_write);
    (void)pthread_mutex_unlock(&command.lock);
    image_state_host_set_write_hook(NULL);
    pass_at(RETRY_MS);
    CHECK_INT(0, device.resets);
    device.at_stop = the_write_goes_on;
    pass_at(RETRY_MS + STALL_MS);
    CHECK_INT(CRUX_UPDATE_OK, command.result);
    CHECK_INT(1, device.stops);
    /* The restart starts the stopped application again, in the image that was confirmed. */
    CHECK(logged("the running image was confirmed while the reset was prepared: the restart keeps "
                 "it\n"));
    CHECK_INT(1, device.resets);
    CHECK_INT(1, slot_after_a_reset());
    CHECK_INT(CRUX_UPDATE_STATE_OUTCOME, state_now());
}

static void without_a_previous_image_nothing_is_reset(void)
{
    CASE("without a confirmed previous image the device runs on, and says so once");
    boot_on_trial();
    for (uint32_t sector = 0; sector < MEDIUM_SECTOR_COUNT; sector++) {
        medium_slot_erase_sector(0, sector);
    }
    CHECK(medium_slot_state(0) != CRUX_IMAGE_SLOT_STANDBY_CONFIRMED);
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS + 3u * UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.stops);
    CHECK_INT(1, logged_times("no confirmed previous image"));
    CHECK_INT(1, device.failed_events);

    CASE("a later healthy verdict still confirms it");
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(device.now_ms + 500u);
    CHECK_INT(1, device.confirmed_events);
    CHECK_INT(0, device.resets);
}

/* The previous image keeps the state of a confirmed one, and one bit of its body changes. */
static void damage_the_previous_image(void)
{
    static uint8_t damaged[MEDIUM_IMAGE_MAX];
    const size_t size = build_image(damaged, 1, 0, 0);

    damaged[MEDIUM_HEADER_SIZE] ^= 0x01u;
    medium_slot_load(0, damaged, size, true);
    CHECK(medium_slot_state(0) == CRUX_IMAGE_SLOT_STANDBY_CONFIRMED);
}

/* The damage is gone: the slot holds the intact image again. */
static void repair_the_previous_image(void)
{
    static uint8_t intact[MEDIUM_IMAGE_MAX];

    medium_slot_load(0, intact, build_image(intact, 1, 0, 0), true);
    CHECK(medium_slot_state(0) == CRUX_IMAGE_SLOT_STANDBY_CONFIRMED);
}

static void one_failed_check_of_the_previous_image_is_repeated(void)
{
    CASE("a previous image that fails one check and passes the next one is returned to");
    boot_on_trial();
    damage_the_previous_image();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS);
    CHECK_INT(0, device.resets);
    CHECK_INT(1, device.failed_events); /* not_healthy, and none for previous_image */
    CHECK(strcmp(device.subject, "not_healthy") == 0);
    CHECK_INT(1, logged_times("the previous image did not verify: checking once more\n"));
    CHECK(!logged("no return to the previous image yet"));
    repair_the_previous_image();
    run_to(RETRY_MS);
    CHECK_INT(1, device.resets);
    CHECK_INT(0, slot_after_a_reset());

    CASE("the repeat waits also when the image is healthy too late, and then takes it back");
    boot_on_trial();
    damage_the_previous_image();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS - 500u);
    device.health.application = APP_ABSENT;
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(DEADLINE_MS + 2000u);
    CHECK_INT(0, device.resets);
    repair_the_previous_image();
    run_to(DEADLINE_MS + 2000u + UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(1, device.failed_events);
    CHECK_INT(1, device.resets);
    CHECK_INT(0, slot_after_a_reset());

    CASE("a repeat that finds the agent busy is no second failure, and is made later");
    boot_on_trial();
    damage_the_previous_image();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS - 500u);
    device.health.application = APP_ABSENT;
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(DEADLINE_MS + 2000u);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    run_to(DEADLINE_MS + 2000u + UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(1, device.failed_events); /* not_healthy, and none for previous_image */
    CHECK(strcmp(device.subject, "not_healthy") == 0);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(0, device.resets);
    crux_update_reset_abandon();
    repair_the_previous_image();
    run_to(DEADLINE_MS + 2000u + 2u * UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(1, device.failed_events);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(1, device.resets);
    CHECK_INT(0, slot_after_a_reset());
}

static void a_damaged_previous_image_keeps_the_device_running(void)
{
    CASE("a previous image that does not verify is not returned to: no reset, no stop, one record");
    boot_on_trial();
    damage_the_previous_image();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(RETRY_MS);
    const size_t reports = medium_progress_count();

    run_to(DEADLINE_MS + 3u * UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.stops);
    CHECK_INT(2, device.failed_events); /* not_healthy, then previous_image */
    CHECK(strcmp(device.subject, "previous_image") == 0);
    CHECK(!device.event_named_somebody);
    CHECK_INT(1, logged_times("the previous image cannot be read or does not verify"));
    CHECK_INT(reports, medium_progress_count()); /* it is read twice */
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());

    CASE("a later healthy verdict still confirms the running image");
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(device.now_ms + 500u);
    CHECK_INT(1, device.confirmed_events);
    CHECK_INT(1, slot_after_a_reset());

    CASE("a previous image that cannot be read is not returned to either");
    boot_on_trial();
    medium_fail_slot_reads(true);
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(RETRY_MS);
    medium_fail_slot_reads(false);
    CHECK_INT(0, device.resets);
    CHECK(strcmp(device.subject, "previous_image") == 0);

    CASE("an image that is healthy too late is confirmed when the previous one is damaged");
    boot_on_trial();
    damage_the_previous_image();
    device.health.application = APP_ABSENT;
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    run_to(DEADLINE_MS - 500u);
    device.health.device = CRUX_FRAMEWORK_DEVICE_OPERATIONAL;
    pass_at(DEADLINE_MS + 2000u);
    CHECK_INT(0, device.confirmed_events);
    CHECK_INT(0, device.resets);
    run_to(DEADLINE_MS + 2000u + UPDATE_TRIAL_RETRY_MS - 1u);
    CHECK_INT(0, device.confirmed_events);
    run_to(DEADLINE_MS + 2000u + UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(1, device.confirmed_events);
    CHECK_INT(2, device.failed_events); /* not_healthy, then previous_image */
    CHECK_INT(0, device.resets);
}

static bool stopped_during_the_check;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the medium fixes this signature.
static void during_the_check(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    on_progress(phase, done, total);
    stopped_during_the_check = stopped_during_the_check || device.stops != 0;
}

static void the_previous_image_is_checked_before_the_stop(void)
{
    CASE("the previous image is checked at the deadline, not before, and before the stop");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_DEGRADED;
    size_t reports = medium_progress_count();
    run_to(DEADLINE_MS - 1u);
    CHECK_INT(reports, medium_progress_count());
    stopped_during_the_check = false;
    medium_set_progress_hook(during_the_check);
    run_to(DEADLINE_MS);
    CHECK(medium_progress_count() > reports);
    CHECK(!stopped_during_the_check);
    CHECK_INT(1, device.stops);
    CHECK_INT(1, device.resets);
}

static void a_refused_reset_is_tried_again(void)
{
    CASE("a reset that is refused is logged once and tried again");
    boot_on_trial();
    device.health.device = CRUX_FRAMEWORK_DEVICE_STARTING;
    device.startup_ended = false;
    run_to(DEADLINE_MS + UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(0, device.resets);
    CHECK_INT(1, logged_times("Application startup has not ended"));
    device.startup_ended = true;
    run_to(DEADLINE_MS + 2u * UPDATE_TRIAL_RETRY_MS);
    CHECK_INT(1, device.resets);
}

static void an_unknown_image_state_changes_nothing(void)
{
    CASE("when the agent did not start, nothing is confirmed or reset, and the log says so");
    boot_on_trial();
    medium_init(); /* the agent forgets its start */
    CHECK_INT(CRUX_UPDATE_STATE_NOT_STARTED, state_now());
    run_to(DEADLINE_MS * 2u);
    CHECK_INT(0, device.resets);
    CHECK_INT(0, device.confirmed_events + device.failed_events);
    CHECK_INT(1, logged_times("the state of the running image is not known: no health check\n"));
}

int main(void)
{
    a_healthy_image_is_confirmed_once();
    a_confirmed_image_is_left_alone();
    an_unhealthy_image_is_reverted_at_the_deadline();
    an_application_that_keeps_stopping_is_never_healthy();
    an_operator_confirms_first();
    an_operator_confirms_while_the_reset_waits();
    an_operator_confirms_in_the_pass_at_the_deadline();
    an_image_that_is_healthy_too_late_is_reverted();
    a_restart_of_the_application_between_two_passes_counts();
    a_confirmation_that_fails_is_tried_again();
    a_confirmation_that_never_succeeds_ends_at_the_deadline();
    a_busy_agent_is_no_failure();
    a_confirmation_that_hangs_does_not_keep_the_image();
    a_confirmation_that_goes_on_during_the_stop_keeps_the_image();
    without_the_check_there_is_no_reset();
    without_a_previous_image_nothing_is_reset();
    one_failed_check_of_the_previous_image_is_repeated();
    a_damaged_previous_image_keeps_the_device_running();
    the_previous_image_is_checked_before_the_stop();
    a_refused_reset_is_tried_again();
    an_unknown_image_state_changes_nothing();
    return harness_finish("framework_update_trial");
}
