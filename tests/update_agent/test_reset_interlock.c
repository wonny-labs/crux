/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The reset interlock: crux_update_reset_prepare() takes the agent's lock for a restart, so that no
 * operation starts between the decision to restart and the reset, and crux_update_reset_abandon()
 * gives it back. Runs over the default core, and over the core with the security counter check and
 * the service functions (CRUX_UPDATE_AGENT_SERVICE), which take the same lock.
 */
#include "common.h"
#include "update_agent_port.h"

#if defined(CRUX_UPDATE_AGENT_SERVICE)
#include <crux/update_agent_service.h>
#endif

#include <pthread.h>
#include <string.h>

static uint8_t image[MEDIUM_IMAGE_MAX];
static medium_source_t source_state;
static crux_update_source_t source;

static void setup_idle(void)
{
    medium_init();
    source = medium_source(&source_state, image, build_image(image, 1, 1, 0));
    start_ok();
}

/* Every call that takes the lock is refused, and none touches the medium. */
static void expect_held(void)
{
    const size_t operations = medium_op_count();
    const size_t reports = medium_progress_count();
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_start(&medium_config));
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_begin(&source));
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_confirm());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_acknowledge());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_reset_prepare());
#if defined(CRUX_UPDATE_AGENT_SERVICE)
    const crux_update_counter_recovery_request_t request = {
        .authenticated = true, .minimum_known = true, .minimum = 1};
    uint32_t stored = 0;
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_counter_provision());
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY,
              crux_update_counter_recovery_check(&request, &source));
    CHECK_INT(CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY,
              crux_update_counter_recovery_finish(&request, &stored));
#endif
    CHECK_INT(operations, medium_op_count());
    CHECK_INT(reports, medium_progress_count());
}

static void held_until_given_back(void)
{
    CASE("RESET: after prepare every operation is busy, and status and cancel still answer");
    setup_idle();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    expect_held();
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
    CHECK_INT(CRUX_UPDATE_ERR_STATE, crux_update_cancel());

    CASE("RESET: abandon gives the agent back, and a second abandon changes nothing");
    crux_update_reset_abandon();
    crux_update_reset_abandon();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());

    CASE("RESET: prepare is accepted with a requested update, which the reset starts");
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    reboot_and_start();
    CHECK_INT(CRUX_UPDATE_STATE_TESTING, state_now());
    CHECK_INT(CRUX_UPDATE_OK, crux_update_confirm());
}

static void any_state(void)
{
    CASE("RESET: prepare does not need a started agent");
    medium_init();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_start(&medium_config));
    crux_update_reset_abandon();
    start_ok();
}

static crux_update_result_t prepare_inside;
static bool inside_checked;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void during_attempt_hook(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)done;
    (void)total;
    if (phase == CRUX_UPDATE_STATE_BODY_WRITTEN && !inside_checked) {
        inside_checked = true;
        prepare_inside = crux_update_reset_prepare();
        /* A restart that was refused must not release the lock of the attempt. */
        crux_update_reset_abandon();
        CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_confirm());
        CHECK_INT(CRUX_UPDATE_ERR_BUSY, crux_update_reset_prepare());
    }
}

static void refused_during_an_attempt(void)
{
    CASE("RESET: prepare is busy during an attempt, and abandon leaves the attempt its lock");
    setup_idle();
    inside_checked = false;
    prepare_inside = CRUX_UPDATE_OK;
    medium_set_progress_hook(during_attempt_hook);
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
    medium_set_progress_hook(NULL);
    CHECK(inside_checked);
    CHECK_INT(CRUX_UPDATE_ERR_BUSY, prepare_inside);
    CHECK_INT(CRUX_UPDATE_STATE_WAITING_RESET, state_now());

    CASE("RESET: an abandon without a prepare does nothing");
    crux_update_reset_abandon();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    crux_update_reset_abandon();
}

static void *abandon_thread(void *unused)
{
    (void)unused;
    crux_update_reset_abandon();
    return NULL;
}

static void given_back_by_another_thread(void)
{
    CASE("RESET: another thread may give the agent back");
    setup_idle();
    CHECK_INT(CRUX_UPDATE_OK, crux_update_reset_prepare());
    pthread_t thread;
    CHECK_INT(0, pthread_create(&thread, NULL, abandon_thread, NULL));
    CHECK_INT(0, pthread_join(thread, NULL));
    CHECK_INT(CRUX_UPDATE_OK, crux_update_begin(&source));
}

int main(void)
{
    held_until_given_back();
    any_state();
    refused_during_an_attempt();
    given_back_by_another_thread();
    return harness_finish("update_agent_reset_interlock");
}
