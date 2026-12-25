/* SPDX-License-Identifier: Apache-2.0 */

/* Faults before startup step 1 and the first cause of a boot (specification section 5.1): what the
 * fault path of recovery.h stores, and what the next boots make of it. Each boot runs in its own
 * child process, so it starts with fresh normal RAM, as after a reset; the fake retained port is in
 * memory that the processes share, so it alone survives. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "boot_record.h"
#include "recovery.h"
#include "retained_port.h"

#define IMAGE_A 0x1111u
#define IMAGE_B 0x2222u
#define N 3u
#define L 2u

/* What the processes share: the results, and the retained region with how it was used. */
static struct {
    int failures;
    int checks;
    bool present;
    uint8_t bytes[BOOT_REGION_SIZE];
    int writes;
    int depth; /* of the lock, back at zero after every call */
    int writes_unlocked;
    int nested;         /* faults in the read */
    bool fault_in_read; /* the next read of the region faults */
} *shared;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        shared->checks++;                                                                          \
        if (!(condition)) {                                                                        \
            shared->failures++;                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

static void fatal_error(uint32_t image_id, const char *thread);
static void end_of_boot(void);

bool crux_framework_retained_port_present(void)
{
    return shared->present;
}

bool crux_framework_retained_port_read(uint8_t *buffer, size_t size)
{
    if (!shared->present || size != sizeof shared->bytes) {
        return false;
    }
    if (shared->fault_in_read) {
        /* One fault that repeats at every read: the handler runs again, resets and never returns.
         */
        shared->nested++;
        CHECK(shared->nested == 1);
        fatal_error(IMAGE_A, "nested");
        shared->depth = 0;
        end_of_boot();
    }
    memcpy(buffer, shared->bytes, size);
    return true;
}

bool crux_framework_retained_port_write(const uint8_t *buffer, size_t size)
{
    shared->writes++;
    if (shared->depth <= 0) {
        shared->writes_unlocked++;
    }
    if (!shared->present || size != sizeof shared->bytes) {
        return false;
    }
    memcpy(shared->bytes, buffer, size);
    return true;
}

unsigned int crux_framework_retained_port_lock(void)
{
    shared->depth++;
    return 0x5au;
}

void crux_framework_retained_port_unlock(unsigned int key)
{
    CHECK(key == 0x5au);
    shared->depth--;
}

/* A retained region with these bytes; NULL for one that nothing has written. */
static void power_on(const boot_region_t *region)
{
    shared->present = true;
    shared->writes = 0;
    memset(shared->bytes, 0, sizeof shared->bytes);
    if (region != NULL) {
        crux_framework_boot_region_encode(region, shared->bytes);
    }
}

/* True in the child process, which is the boot; the parent returns false when the boot ended. */
static bool new_boot(void)
{
    (void)fflush(stdout);
    const pid_t child = fork();

    if (child == 0) {
        return true;
    }
    int status = 0;

    CHECK(child > 0);
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(shared->depth == 0);
    return false;
}

static void end_of_boot(void)
{
    (void)fflush(stdout);
    exit(0);
}

/* What the fatal error handler does. */
static void fatal_error(uint32_t image_id, const char *thread)
{
    crux_framework_recovery_load(image_id, N, L);
    crux_framework_recovery_fault(BOOT_FAULT_FATAL, thread, 7u, 4u);
}

static recovery_boot_t step_1(uint32_t image_id, uint32_t causes)
{
    recovery_boot_t out;

    crux_framework_recovery_boot(true, causes, image_id, N, L, &out);
    return out;
}

static boot_region_t stored(void)
{
    boot_region_t region;

    memset(&region, 0, sizeof region);
    CHECK(crux_framework_boot_region_decode(shared->bytes, &region));
    return region;
}

static boot_region_t region_of(uint32_t image_id)
{
    boot_region_t region;

    crux_framework_boot_region_init(&region, image_id);
    return region;
}

/* A boot that ends in a fault before step 1. */
static void boot_with_early_fault(uint32_t image_id, const char *thread)
{
    if (new_boot()) {
        fatal_error(image_id, thread);
        end_of_boot();
    }
}

static void test_an_early_fault_keeps_the_counter_of_the_same_image(void)
{
    boot_region_t before = region_of(IMAGE_A);

    before.counter = 1u;
    power_on(&before);
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(stored().image_id == IMAGE_A);
    CHECK(stored().counter == 1u);
    CHECK(!stored().fault.consumed);
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);
        char text[48];

        CHECK(out.decision.boot_class == BOOT_CLASS_FAULT);
        CHECK(out.decision.region.counter == 2u);
        crux_framework_recovery_last_fault_text(text, sizeof text);
        CHECK(strcmp(text, "fatal main 7") == 0);
        end_of_boot();
    }
}

static void test_an_early_fault_over_a_damaged_region_starts_at_zero_and_counts(void)
{
    boot_region_t before = region_of(IMAGE_A);

    before.counter = 2u;
    power_on(&before);
    shared->bytes[BOOT_REGION_SIZE - 1u] ^= 0xffu;
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(stored().image_id == IMAGE_A);
    CHECK(stored().counter == 0u);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        end_of_boot();
    }
}

static void test_an_early_fault_over_the_region_of_another_image_starts_at_zero(void)
{
    boot_region_t before = region_of(IMAGE_B);

    before.counter = 2u;
    crux_framework_boot_fault_set(&before, &(boot_fault_info_t){BOOT_FAULT_CHANNEL, "web", 5u, 0u});
    power_on(&before);
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(stored().image_id == IMAGE_A);
    CHECK(stored().counter == 0u);
    CHECK(stored().fault.reason == BOOT_FAULT_FATAL);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        end_of_boot();
    }
}

/* A new image faults early, and the boot loader starts the previous one again. */
static void test_the_previous_image_reports_the_early_fault_of_the_new_one(void)
{
    const boot_region_t before = region_of(IMAGE_A);

    power_on(&before);
    boot_with_early_fault(IMAGE_B, "main");
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.boot_class == BOOT_CLASS_NEW_IMAGE);
        CHECK(out.decision.region.counter == 0u);
        CHECK(out.decision.fault_reported);
        CHECK(out.decision.fault.reason == BOOT_FAULT_FATAL);
        end_of_boot();
    }
}

static void test_repeated_early_faults_count_once_each_and_lead_to_safe_mode(void)
{
    static const uint8_t counts[] = {0u, 1u, 2u, 3u, 3u, 3u};

    power_on(NULL);
    for (size_t boot = 0; boot < sizeof counts; boot++) {
        boot_with_early_fault(IMAGE_A, "main");
        CHECK(stored().counter == counts[boot]);
        CHECK(stored().fault.sequence == boot + 1u);
    }
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.region.counter == N);
        CHECK(out.decision.safe_mode);
        end_of_boot();
    }
}

static void test_a_boot_that_reaches_step_1_counts_the_last_early_fault(void)
{
    power_on(NULL);
    boot_with_early_fault(IMAGE_A, "main");
    boot_with_early_fault(IMAGE_A, "main");
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.region.counter == 2u);
        CHECK(!out.decision.safe_mode);
        end_of_boot();
    }
    /* The record was read, so a reset that is no fault counts nothing. */
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_PIN).decision.region.counter == 2u);
        end_of_boot();
    }
}

static void test_a_latched_power_on_clears_the_count_of_the_early_faults(void)
{
    power_on(NULL);
    for (unsigned boot = 0; boot < N + 1u; boot++) {
        boot_with_early_fault(IMAGE_A, "main");
    }
    CHECK(stored().counter == N);
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_POR | BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.boot_class == BOOT_CLASS_POWER_CYCLE);
        CHECK(out.decision.region.counter == 0u);
        CHECK(!out.decision.safe_mode);
        end_of_boot();
    }
}

static void test_an_early_fault_after_a_planned_reset_counts(void)
{
    boot_region_t before = region_of(IMAGE_A);

    before.marker = true;
    power_on(&before);
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(!stored().marker);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        end_of_boot();
    }
}

static void test_a_second_early_fault_changes_nothing(void)
{
    power_on(NULL);
    boot_with_early_fault(IMAGE_A, "main");
    shared->writes = 0;
    if (new_boot()) {
        fatal_error(IMAGE_A, "first");
        fatal_error(IMAGE_A, "second");
        end_of_boot();
    }
    CHECK(shared->writes == 1);
    CHECK(stored().counter == 1u);
    CHECK(strcmp(stored().fault.name, "first") == 0);
    CHECK(stored().fault.sequence == 2u);
}

static void test_a_fault_after_step_1_is_not_counted_by_its_own_boot(void)
{
    power_on(NULL);
    boot_with_early_fault(IMAGE_A, "main");
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        fatal_error(IMAGE_A, "supervisor");
        CHECK(crux_framework_recovery_counter() == 1u);
        end_of_boot();
    }
    CHECK(stored().counter == 1u);
    CHECK(strcmp(stored().fault.name, "supervisor") == 0);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 2u);
        end_of_boot();
    }
}

static void test_the_first_cause_of_a_boot_stays(void)
{
    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        crux_framework_recovery_fault(BOOT_FAULT_CHANNEL, "web", 90u, 0u);
        fatal_error(IMAGE_A, "supervisor");
        end_of_boot();
    }
    CHECK(stored().fault.reason == BOOT_FAULT_CHANNEL);
    CHECK(strcmp(stored().fault.name, "web") == 0);
    CHECK(stored().fault.sequence == 1u);
}

/* The handler's own read faults: the record of the last boot must survive for the next one. */
static void test_a_fault_while_the_handler_loads_the_region_keeps_its_history(void)
{
    boot_region_t before = region_of(IMAGE_A);
    uint8_t kept[BOOT_REGION_SIZE];

    before.counter = 1u;
    crux_framework_boot_fault_set(&before, &(boot_fault_info_t){BOOT_FAULT_FATAL, "old", 5u, 4u});
    power_on(&before);
    memcpy(kept, shared->bytes, sizeof kept);
    shared->fault_in_read = true;
    boot_with_early_fault(IMAGE_A, "main");
    shared->fault_in_read = false;
    CHECK(shared->nested == 1);
    CHECK(memcmp(shared->bytes, kept, sizeof kept) == 0);
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.region.counter == 2u);
        CHECK(strcmp(out.decision.fault.name, "old") == 0);
        end_of_boot();
    }
}

/* Step 1 reads the reset cause and clears it. A fault between that and the decision must not lose a
 * watchdog reset that left no record. */
static void test_a_fault_after_the_cause_is_captured_still_counts_the_watchdog_reset(void)
{
    boot_region_t before = region_of(IMAGE_A);

    before.counter = 1u;
    power_on(&before);
    if (new_boot()) {
        crux_framework_recovery_cause(BOOT_CAUSE_WATCHDOG);
        fatal_error(IMAGE_A, "main");
        end_of_boot();
    }
    CHECK(stored().counter == 2u);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 3u);
        end_of_boot();
    }
}

/* Faults before the retention device is ready leave no record. The boot that reaches step 1 counts
 * its software reset once, however many such faults came before. */
static void test_faults_before_the_region_is_ready_count_as_one_reset(void)
{
    power_on(NULL);
    shared->present = false;
    boot_with_early_fault(IMAGE_A, "main");
    boot_with_early_fault(IMAGE_A, "main");
    shared->present = true;
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.boot_class == BOOT_CLASS_FAULT);
        CHECK(out.decision.region.counter == 1u);
        CHECK(!out.decision.fault_reported);
        end_of_boot();
    }
}

static void test_a_record_after_such_a_fault_is_the_only_one_that_counts(void)
{
    power_on(NULL);
    shared->present = false;
    boot_with_early_fault(IMAGE_A, "main");
    shared->present = true;
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(stored().counter == 0u);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        end_of_boot();
    }
}

/* Before the device of the region is ready, or in an image without a region. */
static void test_an_early_fault_without_a_region_stores_nothing(void)
{
    static const uint8_t untouched[BOOT_REGION_SIZE];

    power_on(NULL);
    shared->present = false;
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(memcmp(shared->bytes, untouched, sizeof untouched) == 0);
}

/* A restart that the application asks for in this boot, up to the reset. */
static bool restart(const char *name)
{
    return crux_framework_recovery_restart(name, 60u);
}

static void test_the_restarts_of_the_application_count_only_above_the_limit(void)
{
    static const uint8_t counts[] = {0u, 0u, 0u, 1u, 2u, 3u};

    power_on(NULL);
    for (size_t boot = 0; boot < sizeof counts; boot++) {
        if (new_boot()) {
            const recovery_boot_t out =
                step_1(IMAGE_A, boot == 0u ? BOOT_CAUSE_PIN : BOOT_CAUSE_SOFTWARE);

            CHECK(out.decision.region.counter == counts[boot]);
            CHECK(out.decision.safe_mode == (counts[boot] == N));
            CHECK(restart("supply"));
            end_of_boot();
        }
        CHECK(stored().fault.reason == BOOT_FAULT_RESTART);
        CHECK(stored().fault.detail == boot + 1u);
        CHECK(stored().fault.uptime_ms == 60u);
        CHECK(!stored().fault.consumed);
    }
}

static void test_a_restart_before_step_1_changes_nothing(void)
{
    boot_region_t before = region_of(IMAGE_A);
    uint8_t kept[BOOT_REGION_SIZE];

    before.counter = 2u;
    power_on(&before);
    memcpy(kept, shared->bytes, sizeof kept);
    if (new_boot()) {
        CHECK(!restart("supply"));
        end_of_boot();
    }
    CHECK(shared->writes == 0);
    CHECK(memcmp(shared->bytes, kept, sizeof kept) == 0);
}

/* A channel that expires, or a fatal error, while the restart is on its way to the reset. */
static void test_a_fault_after_the_restart_record_replaces_it(void)
{
    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        CHECK(restart("supply"));
        crux_framework_recovery_fault(BOOT_FAULT_CHANNEL, "web", 90u, 0u);
        fatal_error(IMAGE_A, "supervisor");
        end_of_boot();
    }
    CHECK(stored().fault.reason == BOOT_FAULT_CHANNEL);
    CHECK(strcmp(stored().fault.name, "web") == 0);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        end_of_boot();
    }
}

static void test_a_restart_after_a_fault_of_this_boot_does_not_hide_it(void)
{
    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        crux_framework_recovery_fault(BOOT_FAULT_DEADLINE, "ssh", 90u, 0u);
        CHECK(restart("supply"));
        crux_framework_recovery_cancel_restart();
        CHECK(restart("supply"));
        end_of_boot();
    }
    CHECK(stored().fault.reason == BOOT_FAULT_DEADLINE);
    CHECK(!stored().fault.consumed);
}

/* After a refused reset the region is as it was, so a later software reset counts. */
static void test_a_refused_restart_leaves_the_region_as_it_was(void)
{
    uint8_t kept[BOOT_REGION_SIZE];

    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        CHECK(restart("first"));
        end_of_boot();
    }
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);
        memcpy(kept, shared->bytes, sizeof kept);
        CHECK(restart("second"));
        CHECK(memcmp(shared->bytes, kept, sizeof kept) != 0);
        crux_framework_recovery_cancel_restart();
        CHECK(memcmp(shared->bytes, kept, sizeof kept) == 0);
        end_of_boot();
    }
    if (new_boot()) {
        const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

        CHECK(out.decision.boot_class == BOOT_CLASS_FAULT);
        CHECK(out.decision.region.counter == 1u);
        end_of_boot();
    }
}

/* A restart after a refused one is the same restart, not one more in a row. */
static void test_a_restart_after_a_refused_one_is_not_one_more(void)
{
    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        CHECK(restart("first"));
        crux_framework_recovery_cancel_restart();
        crux_framework_recovery_cancel_restart();
        CHECK(stored().fault.reason == BOOT_FAULT_NONE);
        CHECK(restart("second"));
        CHECK(stored().fault.detail == 1u);
        CHECK(strcmp(stored().fault.name, "second") == 0);
        end_of_boot();
    }
}

static void test_a_fault_stays_when_the_restart_is_refused(void)
{
    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        CHECK(restart("supply"));
        crux_framework_recovery_fault(BOOT_FAULT_CHANNEL, "web", 90u, 0u);
        crux_framework_recovery_cancel_restart();
        end_of_boot();
    }
    CHECK(stored().fault.reason == BOOT_FAULT_CHANNEL);
}

/* The stable period ends while a restart is under way, and the reset is then refused. */
static void test_a_clear_during_a_refused_restart_clears_the_restarts(void)
{
    power_on(NULL);
    for (unsigned boot = 0; boot < 2u; boot++) {
        if (new_boot()) {
            (void)step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);
            CHECK(restart("supply"));
            end_of_boot();
        }
    }
    CHECK(stored().fault.detail == 2u);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);
        CHECK(restart("supply"));
        crux_framework_recovery_clear_counter();
        CHECK(stored().fault.detail == 1u);
        crux_framework_recovery_cancel_restart();
        CHECK(restart("supply"));
        end_of_boot();
    }
    CHECK(stored().fault.detail == 1u);
}

/* The boot after a restart fails before step 1: the restart stays free, and the fault counts. */
static void test_an_early_fault_after_a_restart_counts_the_fault_only(void)
{
    power_on(NULL);
    if (new_boot()) {
        (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
        CHECK(restart("supply"));
        end_of_boot();
    }
    boot_with_early_fault(IMAGE_A, "main");
    CHECK(stored().counter == 0u);
    if (new_boot()) {
        CHECK(step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE).decision.region.counter == 1u);
        end_of_boot();
    }
}

/* The limit of specification section 5.1: a fault before the region is ready leaves no record, so
 * the next boot sees only the restart before it. With no restart before it, the fault counts. */
static void test_a_fault_before_the_region_is_ready_hides_behind_a_restart(void)
{
    for (unsigned with_restart = 0; with_restart < 2u; with_restart++) {
        power_on(NULL);
        if (new_boot()) {
            (void)step_1(IMAGE_A, BOOT_CAUSE_PIN);
            CHECK(with_restart == 0u || restart("supply"));
            end_of_boot();
        }
        shared->present = false;
        boot_with_early_fault(IMAGE_A, "main");
        boot_with_early_fault(IMAGE_A, "main");
        shared->present = true;
        if (new_boot()) {
            const recovery_boot_t out = step_1(IMAGE_A, BOOT_CAUSE_SOFTWARE);

            CHECK(out.decision.boot_class ==
                  (with_restart != 0u ? BOOT_CLASS_RESTART : BOOT_CLASS_FAULT));
            CHECK(out.decision.region.counter == (with_restart != 0u ? 0u : 1u));
            end_of_boot();
        }
    }
}

int main(void)
{
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    test_an_early_fault_keeps_the_counter_of_the_same_image();
    test_an_early_fault_over_a_damaged_region_starts_at_zero_and_counts();
    test_an_early_fault_over_the_region_of_another_image_starts_at_zero();
    test_the_previous_image_reports_the_early_fault_of_the_new_one();
    test_repeated_early_faults_count_once_each_and_lead_to_safe_mode();
    test_a_boot_that_reaches_step_1_counts_the_last_early_fault();
    test_a_latched_power_on_clears_the_count_of_the_early_faults();
    test_an_early_fault_after_a_planned_reset_counts();
    test_a_second_early_fault_changes_nothing();
    test_a_fault_after_step_1_is_not_counted_by_its_own_boot();
    test_the_first_cause_of_a_boot_stays();
    test_an_early_fault_without_a_region_stores_nothing();
    test_a_fault_while_the_handler_loads_the_region_keeps_its_history();
    test_a_fault_after_the_cause_is_captured_still_counts_the_watchdog_reset();
    test_faults_before_the_region_is_ready_count_as_one_reset();
    test_a_record_after_such_a_fault_is_the_only_one_that_counts();
    test_the_restarts_of_the_application_count_only_above_the_limit();
    test_a_restart_before_step_1_changes_nothing();
    test_a_fault_after_the_restart_record_replaces_it();
    test_a_restart_after_a_fault_of_this_boot_does_not_hide_it();
    test_a_refused_restart_leaves_the_region_as_it_was();
    test_a_restart_after_a_refused_one_is_not_one_more();
    test_a_fault_stays_when_the_restart_is_refused();
    test_a_clear_during_a_refused_restart_clears_the_restarts();
    test_an_early_fault_after_a_restart_counts_the_fault_only();
    test_a_fault_before_the_region_is_ready_hides_behind_a_restart();
    CHECK(shared->writes_unlocked == 0);
    printf("%d checks, %d failures\n", shared->checks, shared->failures);
    return shared->failures == 0 ? 0 : 1;
}
