/* SPDX-License-Identifier: Apache-2.0 */

/* What time synchronisation says about its health after each round (time_sync.h, specification
 * section 4.7), over the real policy. The port, the Crux Time authority, the clocks and the log are
 * fakes. */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <crux/logging.h>
#include <crux/time.h>
#include <crux/time_authority.h>

#include "time_sync.h"
#include "time_sync_port.h"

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

/* 2030-01-01T00:00:00Z */
#define T0 INT64_C(1893456000)

static struct {
    time_sync_sample_result_t result;
    int64_t sample_seconds;
    int32_t uptime_s;
    crux_realtime_snapshot_t clock;
    crux_status_t snapshot;
    crux_status_t set;
    crux_status_t clear;
} fake = {.result = TIME_SYNC_SAMPLE_TIMEOUT};

time_sync_sample_result_t crux_framework_time_sync_port_query(const char *server,
                                                              uint32_t timeout_ms,
                                                              time_sync_instant_t *sample)
{
    (void)server;
    (void)timeout_ms;
    if (fake.result == TIME_SYNC_SAMPLE_OK) {
        *sample = (time_sync_instant_t){.seconds = fake.sample_seconds};
    }
    return fake.result;
}

void crux_framework_time_sync_port_msleep(uint32_t ms)
{
    (void)ms;
}

time_sync_port_status_t crux_framework_time_sync_port_start(void (*entry)(void))
{
    (void)entry;
    return TIME_SYNC_PORT_OK;
}

crux_status_t crux_realtime_init(void)
{
    return CRUX_OK;
}

crux_status_t crux_realtime_get_snapshot(crux_realtime_snapshot_t *out)
{
    if (fake.snapshot == CRUX_OK) {
        *out = fake.clock;
    }
    return fake.snapshot;
}

crux_status_t crux_monotonic_now(crux_monotonic_time_t *out)
{
    return crux_monotonic_add((crux_monotonic_time_t){0}, crux_duration_from_sec(fake.uptime_s),
                              out);
}

/* As Crux Time: a native write that fails clears validity and synchronisation. */
crux_status_t crux_realtime_set(const crux_realtime_t *time, crux_realtime_source_t source,
                                bool actively_synchronized)
{
    const bool written = fake.set == CRUX_OK;

    if (written) {
        fake.clock.timestamp = *time;
        fake.clock.last_source = source;
    }
    fake.clock.is_valid = written;
    fake.clock.is_synchronized = written && actively_synchronized;
    return fake.set;
}

crux_status_t crux_realtime_set_synchronized(bool actively_synchronized)
{
    if (fake.clear == CRUX_OK) {
        fake.clock.is_synchronized = actively_synchronized;
    }
    return fake.clear;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)level;
    (void)tag;
    (void)text;
    return CRUX_OK;
}

/* One round with fake.result after `seconds` more, the clock running with the uptime. */
static bool healthy_after(int32_t seconds)
{
    fake.uptime_s += seconds;
    fake.clock.timestamp.seconds += seconds;
    crux_framework_time_sync_poll();
    return crux_framework_time_sync_healthy();
}

static bool healthy_after_an_answer(int32_t seconds)
{
    fake.result = TIME_SYNC_SAMPLE_OK;
    return healthy_after(seconds);
}

static bool healthy_after_a_timeout(int32_t seconds)
{
    fake.result = TIME_SYNC_SAMPLE_TIMEOUT;
    return healthy_after(seconds);
}

static bool healthy_after_an_error(int32_t seconds)
{
    fake.result = TIME_SYNC_SAMPLE_ERROR;
    return healthy_after(seconds);
}

static bool synchronised_again(void)
{
    fake.sample_seconds = fake.clock.is_valid ? fake.clock.timestamp.seconds + 1 : T0;
    fake.set = CRUX_OK;
    return healthy_after_an_answer(1);
}

int main(void)
{
    /* Before the first answer. */
    CHECK(!crux_framework_time_sync_healthy());
    CHECK(crux_framework_time_sync_start() == 0);
    CHECK(!crux_framework_time_sync_healthy());
    CHECK(!healthy_after_a_timeout(1));

    /* The first answer sets the clock. */
    fake.sample_seconds = T0;
    CHECK(healthy_after_an_answer(1));

    /* A failed round alone changes nothing, until the last good answer is older than the stale age
     * (60 s in this build). */
    CHECK(healthy_after_a_timeout(30));
    CHECK(healthy_after_an_error(29));
    CHECK(!healthy_after_a_timeout(16));
    CHECK(!healthy_after_a_timeout(16));

    /* The next answer makes it healthy again. */
    CHECK(synchronised_again());

    /* A step that is too large is refused, and the clock is no longer synchronised. */
    fake.sample_seconds = fake.clock.timestamp.seconds + 7200;
    CHECK(!healthy_after_an_answer(1));
    CHECK(synchronised_again());

    /* A write that fails, which is reported on a path of its own. */
    fake.set = CRUX_ERR_IO;
    fake.sample_seconds = fake.clock.timestamp.seconds + 2; /* a correction of 1 s */
    CHECK(!healthy_after_an_answer(1));
    CHECK(synchronised_again());

    /* A clock that cannot be read. */
    fake.snapshot = CRUX_ERR_IO;
    CHECK(!healthy_after_a_timeout(1));
    fake.snapshot = CRUX_OK;
    CHECK(healthy_after_a_timeout(1));

    /* A stale clock whose mark cannot be written still says synchronised, and it is not. */
    fake.clear = CRUX_ERR_IO;
    CHECK(!healthy_after_a_timeout(120));

    printf("time synchronisation health: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
