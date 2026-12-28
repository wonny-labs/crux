/* SPDX-License-Identifier: Apache-2.0 */

/* The end of saving before a factory reset (framework/src/configuration_close.h), with Crux's own
 * configuration service and Configuration core. The lock, the clock, Access, the event port and the
 * record store are fakes: the lock plays the saves of other threads
 * (tests/config_service/fake_lock.h), and the clock shows how long it made the caller wait. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config_service_port.h"
#include "configuration_close.h"
#include "configuration_port.h"
#include "fake_lock.h"

#include <crux/logging.h>
#include <crux/time.h>

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

/* --- the fakes --- */

static struct {
    crux_config_result_t write_result;
    int writes;
    int log_lines;
    bool clock_failed;
} fake;

_Static_assert(CONFIGURATION_CLOSE_SAVE_WAIT_MS >= CRUX_CONFIG_SERVICE_SAVE_WAIT_MS,
               "one save must not wait longer than the end of saving counts for it");

crux_status_t crux_monotonic_now(crux_monotonic_time_t *out)
{
    if (fake.clock_failed) {
        return CRUX_ERR_IO;
    }
    out->private_ns = (int64_t)fake_lock_waited_ms() * 1000000;
    return CRUX_OK;
}

crux_config_result_t crux_config_record_write(const char *key, const uint8_t *buffer, size_t length)
{
    (void)key;
    (void)buffer;
    (void)length;
    fake.writes++;
    return fake.write_result;
}

crux_config_result_t crux_config_record_read(const char *key, uint8_t *buffer, size_t capacity,
                                             crux_config_record_info_t *record)
{
    (void)key;
    (void)buffer;
    (void)capacity;
    memset(record, 0, sizeof *record);
    return CRUX_CONFIG_DEFAULT_MISSING;
}

crux_access_result_t crux_access_check(crux_access_session_t session, const char *permission)
{
    (void)session;
    (void)permission;
    return CRUX_ACCESS_OK;
}

crux_access_result_t crux_access_permitted(crux_access_session_t session, const char *permission,
                                           bool *permitted)
{
    (void)session;
    (void)permission;
    *permitted = true;
    return CRUX_ACCESS_OK;
}

crux_access_result_t crux_access_session_user(crux_access_session_t session, char *name,
                                              size_t capacity)
{
    (void)session;
    (void)snprintf(name, capacity, "admin");
    return CRUX_ACCESS_OK;
}

void crux_config_service_port_event(crux_config_service_event_t event,
                                    crux_access_session_t session, const char *name)
{
    (void)event;
    (void)session;
    (void)name;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)tag;
    CHECK(level == CRUX_LOG_ERROR && strstr(text, "factory reset") != NULL);
    fake.log_lines++;
    return CRUX_OK;
}

/* --- the table: one parameter of an application and one of the network settings --- */

static const crux_config_spec_t specs[2] = {
    {.key = "pump.speed", .schema_version = 1u, .default_value = {.type = CRUX_CONFIG_U32}},
    {.key = "network.address", .schema_version = 1u, .default_value = {.type = CRUX_CONFIG_U32}},
};
static crux_config_param_t parameters[2];
static const crux_config_service_entry_t table[2] = {
    {.parameter = &parameters[0], .read_permission = "app.read", .write_permission = "app.write"},
    {.parameter = &parameters[1], .read_permission = "network.private"},
};
static const crux_access_session_t session = {1u};

static crux_config_service_result_t update(const char *key, uint32_t number)
{
    const crux_config_value_t value = {.type = CRUX_CONFIG_U32, .data.u32 = number};

    return crux_config_service_try_update(key, &value);
}

/* What a save writes from here on, whoever asks for it. */
static int writes_of_later_saves(void)
{
    crux_config_service_save_report_t report;
    const int before = fake.writes;

    CHECK(crux_config_service_save(session, &report) == CRUX_CONFIG_SERVICE_OK);
    CHECK(crux_config_service_save_local(&report) == CRUX_CONFIG_SERVICE_OK);
    return fake.writes - before;
}

/* The withdrawal is one-way, so each scenario is a run of its own. */
static void scenario_nothing_is_marked(void)
{
    CHECK(crux_framework_configuration_close(table, 2u, true));
    CHECK(fake.writes == 0 && fake.log_lines == 0);
    CHECK(update("pump.speed", 1u) == CRUX_CONFIG_SERVICE_ERR_NOT_FOUND);
    CHECK(update("network.address", 1u) == CRUX_CONFIG_SERVICE_ERR_NOT_FOUND);
    CHECK(writes_of_later_saves() == 0);
    CHECK(
        crux_framework_configuration_close(table, 2u, true)); /* again, after an abandoned reset */
}

/* A value that a session changed and did not save yet: no later save may write it. */
static void scenario_a_marked_value_is_not_written_later(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    CHECK(crux_framework_configuration_close(table, 2u, true));
    CHECK(writes_of_later_saves() == 0);
}

/* The save that runs holds the lock, so the first withdrawal does not get it. */
static void scenario_a_running_save_is_waited_for(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    fake_lock_set_saves(2);
    CHECK(crux_framework_configuration_close(table, 2u, true));
    CHECK(fake_lock_saves_left() == 0 && fake_lock_waits() == 2);
    CHECK(update("pump.speed", 8u) == CRUX_CONFIG_SERVICE_ERR_NOT_FOUND);
    CHECK(writes_of_later_saves() == 0);
}

static void scenario_a_save_that_does_not_end_fails_after_one_wait(void)
{
    fake_lock_set_stuck();
    CHECK(!crux_framework_configuration_close(table, 2u, true));
    CHECK(fake_lock_waits() == 1 && fake.log_lines == 1);
    CHECK(fake_lock_waited_ms() <= (uint64_t)CONFIGURATION_CLOSE_WAIT_MS);
}

/* Saves that follow each other without a gap, each just short of the longest wait of one: all the
 * rounds together stay within the one total that the reboot thread's watchdog channel counts. */
static void scenario_long_saves_without_end_fail_within_the_total(void)
{
    fake_lock_set_saves(1000);
    fake_lock_set_wait_ms(CRUX_CONFIG_SERVICE_SAVE_WAIT_MS - 1u);
    CHECK(!crux_framework_configuration_close(table, 2u, true));
    CHECK(fake_lock_waited_ms() <= (uint64_t)CONFIGURATION_CLOSE_WAIT_MS && fake.log_lines == 1);
}

static void scenario_short_saves_without_end_fail_within_the_total(void)
{
    fake_lock_set_saves(1000);
    fake_lock_set_wait_ms(300u);
    CHECK(!crux_framework_configuration_close(table, 2u, true));
    CHECK(fake_lock_waited_ms() <= (uint64_t)CONFIGURATION_CLOSE_WAIT_MS && fake.log_lines == 1);
}

/* Without a clock no total can be kept, so there is no second round. */
static void scenario_a_clock_that_fails_allows_one_round(void)
{
    fake.clock_failed = true;
    fake_lock_set_saves(1000);
    CHECK(!crux_framework_configuration_close(table, 2u, true));
    CHECK(fake_lock_waits() == 1 && fake.log_lines == 1);
}

/* The store was never ready in this boot, so no save writes, and a changed value that cannot be
 * saved must not refuse the factory reset. */
static void scenario_a_store_that_never_became_ready_passes(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    fake.write_result = CRUX_CONFIG_ERR_NOT_READY;
    CHECK(crux_framework_configuration_close(table, 2u, false));
    CHECK(fake.log_lines == 0);
}

/* The same answer of a store that was ready proves nothing about a later save. */
static void scenario_a_ready_store_that_is_not_ready_now_fails(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    fake.write_result = CRUX_CONFIG_ERR_NOT_READY;
    CHECK(!crux_framework_configuration_close(table, 2u, true));
    CHECK(fake.log_lines == 1);
}

static void scenario_another_failure_of_a_store_that_never_became_ready_fails(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    fake.write_result = CRUX_CONFIG_ERR_IO;
    CHECK(!crux_framework_configuration_close(table, 2u, false));
    CHECK(fake.log_lines == 1);
}

static void scenario_a_value_that_cannot_be_saved_fails(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    fake.write_result = CRUX_CONFIG_ERR_IO;
    CHECK(!crux_framework_configuration_close(table, 2u, true));
    CHECK(fake.log_lines == 1);
}

/* An image without configuration saving: no save of it writes, so there is nothing to end. */
static void scenario_an_image_that_saves_nothing_passes(void)
{
    CHECK(update("pump.speed", 7u) == CRUX_CONFIG_SERVICE_OK);
    fake.write_result = CRUX_CONFIG_ERR_NOT_SUPPORTED;
    CHECK(crux_framework_configuration_close(table, 2u, true));
    CHECK(fake.log_lines == 0);
}

static void (*const scenarios[])(void) = {
    scenario_nothing_is_marked,
    scenario_a_marked_value_is_not_written_later,
    scenario_a_running_save_is_waited_for,
    scenario_a_save_that_does_not_end_fails_after_one_wait,
    scenario_long_saves_without_end_fail_within_the_total,
    scenario_short_saves_without_end_fail_within_the_total,
    scenario_a_clock_that_fails_allows_one_round,
    scenario_a_store_that_never_became_ready_passes,
    scenario_a_ready_store_that_is_not_ready_now_fails,
    scenario_another_failure_of_a_store_that_never_became_ready_fails,
    scenario_a_value_that_cannot_be_saved_fails,
    scenario_an_image_that_saves_nothing_passes,
};

int main(int argc, char **argv)
{
    const int count = (int)(sizeof scenarios / sizeof scenarios[0]);
    const int which = argc == 2 ? (int)strtol(argv[1], NULL, 10) : -1;

    if (which < 0 || which >= count) {
        printf("usage: %s 0..%d\n", argv[0], count - 1);
        return 2;
    }
    for (size_t index = 0u; index < 2u; index++) {
        CHECK(crux_config_init(&parameters[index], &specs[index]) == CRUX_CONFIG_OK);
    }
    CHECK(crux_config_service_start(table, 2u) == CRUX_CONFIG_SERVICE_OK);
    scenarios[which]();
    CHECK(!fake_lock_misused());
    printf("configuration_close %d: %d checks, %d failures\n", which, checks, failures);
    return failures == 0 ? 0 : 1;
}
