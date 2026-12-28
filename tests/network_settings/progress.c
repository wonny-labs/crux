/* SPDX-License-Identifier: Apache-2.0 */
/* The worker reports its progress inside one save too: while it waits for another session's save
 * and before each of its four saves. A supervisor's channel then covers one save, not the sum of a
 * request's waits. The worker is built with its per-service placement, as in a Zephyr image. */
#include "net_test.h"

#include "service_priority.h"

#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

static atomic_uint reports;
static atomic_bool worker_placed;
static pthread_t worker;
static atomic_bool other_thread_reported;

void crux_service_priority_place(crux_service_thread_t thread)
{
    CHECK(thread == CRUX_SERVICE_THREAD_NETWORK_SETTINGS_WORKER);
    worker = pthread_self();
    atomic_store(&worker_placed, true);
}

void crux_service_progress_report(crux_service_thread_t thread)
{
    CHECK(thread == CRUX_SERVICE_THREAD_NETWORK_SETTINGS_WORKER);
    if (!atomic_load(&worker_placed) || !pthread_equal(worker, pthread_self())) {
        atomic_store(&other_thread_reported, true);
    }
    atomic_fetch_add(&reports, 1u);
}

/* How many reports had been made at each write of the worker. */
static unsigned at_write[16];
static atomic_uint writes;

static void note_the_write(void *context)
{
    const unsigned index = atomic_fetch_add(&writes, 1u);

    (void)context;
    if (index < 16u) {
        at_write[index] = atomic_load(&reports);
    }
}

static void wait_for_the_save(void)
{
    crux_network_state_t state;

    for (unsigned round = 0u; round < 1000u; ++round) {
        if (crux_network_settings_get(s_both, &state) == CRUX_NETWORK_OK &&
            state.save != CRUX_NETWORK_SAVE_PENDING) {
            CHECK(state.save == CRUX_NETWORK_SAVE_NONE);
            return;
        }
        usleep(5000);
    }
    CHECK(false);
}

/* One save clears the check key, the next holds the address, the prefix length and the gateway,
 * then come the new check key and the flag. The keys show which writes begin a save. */
static void each_of_the_four_saves_starts_with_a_report(void)
{
    static const struct {
        const char *key;
        bool begins_a_save;
    } expected[] = {
        {CRUX_NETWORK_SETTINGS_KEY_CHECK, true},   {CRUX_NETWORK_SETTINGS_KEY_ADDRESS, true},
        {CRUX_NETWORK_SETTINGS_KEY_PREFIX, false}, {CRUX_NETWORK_SETTINGS_KEY_GATEWAY, false},
        {CRUX_NETWORK_SETTINGS_KEY_CHECK, true},   {CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, true},
    };
    const size_t count = sizeof expected / sizeof expected[0];

    net_start();
    config_fault_write_log_clear();
    config_fault_write_hook(note_the_write, NULL);
    CHECK(crux_network_settings_start_worker() == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_request(s_both, &net_set_a, NULL) == CRUX_NETWORK_OK);
    wait_for_the_save();
    CHECK(atomic_load(&writes) == count && config_fault_write_log_count() == count);
    CHECK(at_write[0] > 0u);
    for (size_t index = 0u; index < count; ++index) {
        CHECK(strcmp(config_fault_write_log_key(index), expected[index].key) == 0);
        CHECK(index == 0u || !expected[index].begins_a_save ||
              at_write[index] > at_write[index - 1u]);
    }
    CHECK(!atomic_load(&other_thread_reported));
}

static atomic_bool held;

static void hold_the_write(void *context)
{
    (void)context;
    config_fault_write_hook(NULL, NULL);
    atomic_store(&held, true);
    usleep(200000);
}

static void *save_of_another_session(void *argument)
{
    crux_config_service_save_report_t report;

    (void)argument;
    (void)crux_config_service_save(s_saver, &report);
    return NULL;
}

/* 200 ms of another save, in steps of 10 ms, and an idle pass of the worker is about 1 s. */
static void the_wait_for_another_save_reports(void)
{
    crux_config_service_item_t item;
    pthread_t other;
    unsigned before;

    net_start();
    CHECK(crux_network_settings_start_worker() == CRUX_NETWORK_OK);
    CHECK(crux_config_service_update(s_saver, NET_CFG_LIMIT, "6", 1, &item) ==
          CRUX_CONFIG_SERVICE_OK);
    config_fault_write_hook(hold_the_write, NULL);
    CHECK(pthread_create(&other, NULL, save_of_another_session, NULL) == 0);
    while (!atomic_load(&held)) {
        usleep(1000);
    }
    before = atomic_load(&reports);
    CHECK(crux_network_settings_request(s_both, &net_set_a, NULL) == CRUX_NETWORK_OK);
    CHECK(pthread_join(other, NULL) == 0);
    CHECK(atomic_load(&reports) >= before + 3u);
    wait_for_the_save();
}

/* A composition that runs the work on a thread of its own supervises that thread itself. */
static void work_on_another_thread_reports_nothing(void)
{
    net_start();
    CHECK(crux_network_settings_request(s_both, &net_set_a, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(atomic_load(&reports) == 0u);
}

/* The recovery command saves on the thread of its session, after the worker has saved. */
static void a_recovery_after_a_save_reports_nothing(void)
{
    net_start();
    CHECK(crux_network_settings_start_worker() == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_request(s_both, &net_set_a, NULL) == CRUX_NETWORK_OK);
    wait_for_the_save();
    CHECK(crux_network_settings_recover(s_admin) == CRUX_NETWORK_OK);
    CHECK(!atomic_load(&other_thread_reported));
}

int main(void)
{
    net_run_case("each of the four saves starts with a report",
                 each_of_the_four_saves_starts_with_a_report);
    net_run_case("the wait for another save reports", the_wait_for_another_save_reports);
    net_run_case("work on another thread reports nothing", work_on_another_thread_reports_nothing);
    net_run_case("a recovery after a save reports nothing",
                 a_recovery_after_a_save_reports_nothing);
    return net_finish("network settings progress");
}
