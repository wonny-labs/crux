/* SPDX-License-Identifier: Apache-2.0 */

/* The framework's copy of the retained region (specification sections 5.1 and 5.2): the boot
 * decision of startup step 1, the fault record, the counter commands and the operator reset marker
 * of recovery.h, against a fake retained port in this file. Plain C; the Crux header that
 * recovery.c includes comes from fakes/. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "boot_record.h"
#include "recovery.h"
#include "retained_port.h"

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

#define IMAGE_A 0x1111u
#define IMAGE_B 0x2222u
#define N 3u
#define L 2u

/* The fake retained port: the bytes of the region, whether the image has one, whether a read
 * succeeds, and how the framework used the lock. */
static struct {
    bool present;
    bool read_fails;
    uint8_t bytes[BOOT_REGION_SIZE];
    bool written; /* the bytes hold a write since the last fake_reset() */
    int writes;
    int writes_unlocked;
    int depth;
    int locks;
    int unlocks;
} port;

bool crux_framework_retained_port_present(void)
{
    return port.present;
}

bool crux_framework_retained_port_read(uint8_t *buffer, size_t size)
{
    if (!port.present || port.read_fails || size != sizeof port.bytes) {
        return false;
    }
    memcpy(buffer, port.bytes, size);
    return true;
}

bool crux_framework_retained_port_write(const uint8_t *buffer, size_t size)
{
    port.writes++;
    if (port.depth <= 0) {
        port.writes_unlocked++;
    }
    if (!port.present || size != sizeof port.bytes) {
        return false;
    }
    memcpy(port.bytes, buffer, size);
    port.written = true;
    return true;
}

unsigned int crux_framework_retained_port_lock(void)
{
    port.depth++;
    port.locks++;
    return 0x5au;
}

void crux_framework_retained_port_unlock(unsigned int key)
{
    CHECK(key == 0x5au);
    port.depth--;
    port.unlocks++;
}

/* A present region that holds these bytes, and fresh counts. */
static void fake_reset(const boot_region_t *region)
{
    memset(&port, 0, sizeof port);
    port.present = true;
    if (region != NULL) {
        crux_framework_boot_region_encode(region, port.bytes);
    }
}

/* The region in the fake's bytes, as the next boot would read it. */
static boot_region_t stored(void)
{
    boot_region_t region;

    memset(&region, 0, sizeof region);
    CHECK(crux_framework_boot_region_decode(port.bytes, &region));
    return region;
}

/* A region of IMAGE_A after count fault resets, with no record. */
static boot_region_t region_with(uint8_t count)
{
    boot_region_t region;

    crux_framework_boot_region_init(&region, IMAGE_A);
    region.counter = count;
    return region;
}

/* The boot of IMAGE_A after a reset with these causes, with the threshold N. */
static recovery_boot_t boot(bool captured, uint32_t causes)
{
    recovery_boot_t out;

    memset(&out, 0xa5, sizeof out);
    crux_framework_recovery_boot(captured, causes, IMAGE_A, N, L, &out);
    return out;
}

static void test_a_fault_reset_counts_and_is_written_back(void)
{
    const boot_region_t before = region_with(1u);

    fake_reset(&before);
    const recovery_boot_t out = boot(true, BOOT_CAUSE_WATCHDOG);

    CHECK(out.retained);
    CHECK(out.region_valid);
    CHECK(out.decision.boot_class == BOOT_CLASS_FAULT);
    CHECK(!out.decision.safe_mode);
    CHECK(out.decision.region.counter == 2u);
    CHECK(crux_framework_recovery_counter() == 2u);
    CHECK(port.writes == 1);
    const boot_region_t after = stored();

    CHECK(after.image_id == IMAGE_A);
    CHECK(after.counter == 2u);
}

static void test_the_threshold_gives_safe_mode(void)
{
    const boot_region_t before = region_with((uint8_t)(N - 1u));

    fake_reset(&before);
    const recovery_boot_t out = boot(true, BOOT_CAUSE_WATCHDOG);

    CHECK(out.decision.safe_mode);
    CHECK(crux_framework_recovery_counter() == N);
    CHECK(stored().counter == N);
}

static void test_a_reset_that_is_not_a_fault_keeps_the_counter(void)
{
    const boot_region_t before = region_with(2u);

    fake_reset(&before);
    const recovery_boot_t out = boot(true, BOOT_CAUSE_PIN);

    CHECK(out.region_valid);
    CHECK(out.decision.boot_class == BOOT_CLASS_NOT_FAULT);
    CHECK(crux_framework_recovery_counter() == 2u);
    CHECK(stored().counter == 2u);
}

static void test_an_image_without_a_region_keeps_the_counter_for_this_boot(void)
{
    fake_reset(NULL);
    port.present = false;
    const recovery_boot_t out = boot(true, BOOT_CAUSE_WATCHDOG);

    CHECK(!out.retained);
    CHECK(!out.region_valid);
    CHECK(crux_framework_recovery_counter() == 1u);
    CHECK(!port.written);
    char text[48];

    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "none") == 0);
}

static void test_a_failed_read_counts_as_an_empty_region(void)
{
    const boot_region_t before = region_with(2u);

    fake_reset(&before);
    port.read_fails = true;
    const recovery_boot_t out = boot(true, BOOT_CAUSE_WATCHDOG);

    CHECK(out.retained);
    CHECK(!out.region_valid);
    CHECK(crux_framework_recovery_counter() == 1u);
    CHECK(stored().counter == 1u);
}

static void test_a_damaged_region_counts_as_an_empty_region(void)
{
    const boot_region_t before = region_with(2u);

    fake_reset(&before);
    port.bytes[BOOT_REGION_SIZE - 1u] ^= 0xffu;
    const recovery_boot_t out = boot(true, BOOT_CAUSE_PIN);

    CHECK(out.retained);
    CHECK(!out.region_valid);
    CHECK(crux_framework_recovery_counter() == 0u);
    CHECK(stored().counter == 0u);
}

static void test_a_region_of_another_image_starts_again_and_reports_its_record(void)
{
    boot_region_t before;

    crux_framework_boot_region_init(&before, IMAGE_B);
    before.counter = 2u;

    crux_framework_boot_fault_set(&before,
                                  &(boot_fault_info_t){BOOT_FAULT_CHANNEL, "web", 700u, 0u});
    fake_reset(&before);
    const recovery_boot_t out = boot(true, BOOT_CAUSE_WATCHDOG);

    CHECK(out.decision.boot_class == BOOT_CLASS_NEW_IMAGE);
    CHECK(crux_framework_recovery_counter() == 0u);
    CHECK(stored().image_id == IMAGE_A);
    char text[48];

    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "channel web 700") == 0);
}

static void test_a_fault_record_is_written_at_once_and_reported_by_the_next_boot(void)
{
    const boot_region_t before = region_with(0u);

    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_POR);
    const int writes = port.writes;

    crux_framework_recovery_fault(BOOT_FAULT_DEADLINE, "network", 1234u, 0u);
    CHECK(port.writes == writes + 1);
    const boot_region_t written = stored();

    CHECK(written.fault.reason == BOOT_FAULT_DEADLINE);
    CHECK(strcmp(written.fault.name, "network") == 0);
    CHECK(written.fault.uptime_ms == 1234u);
    CHECK(!written.fault.consumed);

    /* The next boot: the reset cause could not be read, so the record alone counts. */
    const recovery_boot_t out = boot(false, 0u);

    CHECK(out.decision.fault_reported);
    CHECK(crux_framework_recovery_counter() == 1u);
    CHECK(stored().fault.consumed);
    char text[48];

    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "deadline network 1234") == 0);
}

static void test_the_text_keeps_the_record_of_step_1_after_a_new_fault(void)
{
    boot_region_t before = region_with(0u);

    crux_framework_boot_fault_set(&before, &(boot_fault_info_t){BOOT_FAULT_STOP, "app", 50u, 0u});
    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_SOFTWARE);
    crux_framework_recovery_fault(BOOT_FAULT_CHANNEL, "time", 99u, 0u);
    char text[48];

    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "stop app 50") == 0);
    CHECK(stored().fault.reason == BOOT_FAULT_CHANNEL);
}

static void test_a_record_without_a_name_gives_its_detail(void)
{
    boot_region_t before = region_with(0u);

    crux_framework_boot_fault_set(&before, &(boot_fault_info_t){BOOT_FAULT_FATAL, NULL, 42u, 3u});
    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_SOFTWARE);
    char text[48];

    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "fatal reason-3 42") == 0);
}

static void test_the_text_fits_the_buffer_and_ignores_no_buffer(void)
{
    boot_region_t before = region_with(0u);

    crux_framework_boot_fault_set(&before,
                                  &(boot_fault_info_t){BOOT_FAULT_DEADLINE, "network", 1234u, 0u});
    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_PIN);
    char text[8];

    memset(text, 'x', sizeof text);
    crux_framework_recovery_last_fault_text(text, 0u);
    CHECK(text[0] == 'x');
    crux_framework_recovery_last_fault_text(NULL, sizeof text);
    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(strcmp(text, "deadlin") == 0);
}

static void test_clearing_the_counter_writes_zero(void)
{
    const boot_region_t before = region_with(1u);

    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_WATCHDOG);
    CHECK(crux_framework_recovery_counter() == 2u);
    crux_framework_recovery_clear_counter();
    CHECK(crux_framework_recovery_counter() == 0u);
    CHECK(stored().counter == 0u);
}

static void test_the_marker_makes_the_next_software_reset_planned(void)
{
    const boot_region_t before = region_with(1u);

    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_PIN);
    crux_framework_recovery_marker(true);
    CHECK(stored().marker);

    const recovery_boot_t out = boot(true, BOOT_CAUSE_SOFTWARE);

    CHECK(out.decision.boot_class == BOOT_CLASS_NOT_FAULT);
    CHECK(crux_framework_recovery_counter() == 1u);
    CHECK(!stored().marker);

    /* Without the marker the same reset counts. */
    crux_framework_recovery_marker(true);
    crux_framework_recovery_marker(false);
    CHECK(!stored().marker);
    (void)boot(true, BOOT_CAUSE_SOFTWARE);
    CHECK(crux_framework_recovery_counter() == 2u);
}

static void test_a_threshold_of_zero_counts_nothing(void)
{
    const boot_region_t before = region_with(2u);

    fake_reset(&before);
    recovery_boot_t out;

    crux_framework_recovery_boot(true, BOOT_CAUSE_WATCHDOG, IMAGE_A, 0u, L, &out);
    CHECK(!out.decision.safe_mode);
    CHECK(out.decision.region.counter == 0u);
    CHECK(crux_framework_recovery_counter() == 0u);
    CHECK(stored().counter == 0u);
    CHECK(stored().image_id == IMAGE_A);
}

static void test_the_result_is_optional(void)
{
    const boot_region_t before = region_with(1u);

    fake_reset(&before);
    crux_framework_recovery_boot(true, BOOT_CAUSE_WATCHDOG, IMAGE_A, N, L, NULL);
    CHECK(crux_framework_recovery_counter() == 2u);
    CHECK(stored().counter == 2u);
}

static void test_every_write_is_under_the_lock_and_every_lock_is_released(void)
{
    const boot_region_t before = region_with(0u);

    fake_reset(&before);
    (void)boot(true, BOOT_CAUSE_POR);
    crux_framework_recovery_fault(BOOT_FAULT_CHANNEL, "web", 1u, 0u);
    crux_framework_recovery_clear_counter();
    crux_framework_recovery_marker(true);
    (void)crux_framework_recovery_counter();
    char text[48];

    crux_framework_recovery_last_fault_text(text, sizeof text);
    CHECK(port.writes == 4);
    CHECK(port.writes_unlocked == 0);
    CHECK(port.locks == 6);
    CHECK(port.locks == port.unlocks);
    CHECK(port.depth == 0);
}

int main(void)
{
    test_a_fault_reset_counts_and_is_written_back();
    test_the_threshold_gives_safe_mode();
    test_a_reset_that_is_not_a_fault_keeps_the_counter();
    test_an_image_without_a_region_keeps_the_counter_for_this_boot();
    test_a_failed_read_counts_as_an_empty_region();
    test_a_damaged_region_counts_as_an_empty_region();
    test_a_region_of_another_image_starts_again_and_reports_its_record();
    test_a_fault_record_is_written_at_once_and_reported_by_the_next_boot();
    test_the_text_keeps_the_record_of_step_1_after_a_new_fault();
    test_a_record_without_a_name_gives_its_detail();
    test_the_text_fits_the_buffer_and_ignores_no_buffer();
    test_clearing_the_counter_writes_zero();
    test_the_marker_makes_the_next_software_reset_planned();
    test_a_threshold_of_zero_counts_nothing();
    test_the_result_is_optional();
    test_every_write_is_under_the_lock_and_every_lock_is_released();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
