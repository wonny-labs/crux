/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MCUboot's security counter functions over the update agent's counter store
 * (zephyr/boot/counter/security_counter_agent_store.c), with the real store code over the fake
 * medium and stand-ins for MCUboot's and Zephyr's headers. accepted() compares as MCUboot 2.5.2
 * does (boot/bootutil/src/image_validate.c, IMAGE_TLV_SEC_CNT). No MCUboot code runs here.
 */
#include "harness.h"

#include "fake_slot_medium.h"

#include <bootutil/security_cnt.h>
#include <zephyr/logging/log.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

unsigned fih_returns;

static unsigned warnings;
static char warning[160];

void log_warning(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(warning, sizeof(warning), format, arguments);
    va_end(arguments);
    warnings++;
}

crux_update_port_counter_result_t crux_update_port_counter_load(uint32_t copy, uint32_t *value)
{
    update_counter_medium_t m = medium();
    return update_counter_store_load(&m, copy, value);
}

/* The page of a copy's first record slot: copy 0 at the start, copy 1 in the last two pages. */
static uint32_t first_page(uint32_t copy)
{
    return copy == 0 ? 0 : fake.size / fake.page - UPDATE_COUNTER_SLOTS;
}

/* An empty store on an eMMC-like medium. */
static void setup(void)
{
    fake_setup(8, 4096, 512, 0x00, 0x00);
    warnings = 0;
    warning[0] = '\0';
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): copy, then value, as the port
static void put(uint32_t copy, uint32_t value)
{
    update_counter_medium_t m = medium();
    CHECK(update_counter_store_store(&m, copy, value));
    fake.writes = 0;
    fake.erases = 0;
}

static void damage(uint32_t copy)
{
    fake.bytes[first_page(copy) * fake.page + 5u] ^= 0xA5u;
}

/* Whether MCUboot goes on with an image of this counter. */
static bool accepted(uint32_t image_counter)
{
    fih_int stored = fih_int_encode(INT32_MAX);
    fih_returns = 0;
    fih_ret rc = boot_nv_security_counter_get(0, &stored);
    CHECK_INT(1, fih_returns);
    CHECK_INT(0, fake.writes + fake.erases);
    return rc == FIH_SUCCESS && image_counter >= (uint32_t)fih_int_decode(stored);
}

static void comparison(void)
{
    CASE("get: a lower counter is refused, an equal and a higher one are accepted");
    setup();
    put(0, 5);
    put(1, 5);
    CHECK(!accepted(4));
    CHECK(accepted(5));
    CHECK(accepted(6));
    CHECK_INT(0, warnings);

    CASE("get: the higher copy counts, whichever it is");
    for (uint32_t higher = 0; higher < CRUX_UPDATE_PORT_COUNTER_COPIES; higher++) {
        setup();
        put(higher, 7);
        put(1u - higher, 5);
        CHECK(!accepted(6));
        CHECK(accepted(7));
    }

    CASE("get: a stored minimum above INT32_MAX keeps its value");
    setup();
    put(0, 0xFFFFFFFEu);
    put(1, 0xFFFFFFFEu);
    CHECK(!accepted(0xFFFFFFFDu));
    CHECK(accepted(0xFFFFFFFEu));
}

static void update_writes_nothing(void)
{
    CASE("update: reports success, writes nothing, and the earlier image still starts");
    static uint8_t before[MEDIUM_MAX];
    setup();
    put(0, 5);
    put(1, 5);
    memcpy(before, fake.bytes, sizeof(before));
    CHECK_INT(0, boot_nv_security_counter_update(0, 9));
    CHECK_INT(0, boot_nv_security_counter_update(0, 5));
    CHECK_INT(0, fake.writes + fake.erases);
    CHECK(memcmp(before, fake.bytes, sizeof(before)) == 0);
    CHECK(accepted(5));
}

/* One warning per call, and it names the state of each copy. */
static void check_warned(const char *copy0, const char *copy1)
{
    char expected[64];
    (void)snprintf(expected, sizeof(expected), "copy 0 %s, copy 1 %s", copy0, copy1);
    CHECK_INT(1, warnings);
    CHECK(strstr(warning, expected) != NULL);
}

/* The stored minimum 5 still counts, and every call warns about the other copy. */
static void check_one_copy_counts(uint32_t good, const char *other)
{
    CHECK(!accepted(4));
    check_warned(good == 0 ? "valid" : other, good == 0 ? other : "valid");
    CHECK(accepted(5));
    CHECK_INT(2, warnings);
}

static void one_good_copy(void)
{
    for (uint32_t good = 0; good < CRUX_UPDATE_PORT_COUNTER_COPIES; good++) {
        CASE("get: one valid copy is enough when the other is empty, without a warning");
        setup();
        put(good, 5);
        CHECK(!accepted(4));
        CHECK(accepted(5));
        CHECK_INT(0, warnings);

        CASE("get: one valid copy is enough when the other is damaged, with a warning");
        setup();
        put(good, 5);
        put(1u - good, 5);
        damage(1u - good);
        check_one_copy_counts(good, "damaged");

        CASE("get: one valid copy is enough when the other cannot be read, with a warning");
        setup();
        put(good, 5);
        put(1u - good, 5);
        fake.read_fail_page = (int)first_page(1u - good);
        check_one_copy_counts(good, "unreadable");
    }
}

static void check_open_with_warning(const char *copy0, const char *copy1)
{
    CHECK(accepted(0));
    check_warned(copy0, copy1);
}

static void no_valid_copy(void)
{
    CASE("get: an empty store refuses no image and logs a warning");
    setup();
    check_open_with_warning("empty", "empty");

    CASE("get: a damaged store refuses no image and logs a warning");
    setup();
    put(0, 5);
    put(1, 5);
    damage(0);
    damage(1);
    check_open_with_warning("damaged", "damaged");

    CASE("get: an unreadable store refuses no image and logs a warning");
    setup();
    put(0, 5);
    put(1, 5);
    fake.off = true;
    check_open_with_warning("unreadable", "unreadable");

    CASE("get: the warning names each copy's own state");
    setup();
    put(1, 5);
    damage(1);
    check_open_with_warning("empty", "damaged");
}

static void other_functions(void)
{
    CASE("init and is_update_possible report success through the hardened return");
    setup();
    fih_returns = 0;
    CHECK(boot_nv_security_counter_init() == FIH_SUCCESS);
    CHECK(boot_nv_security_counter_is_update_possible(0, 9) == FIH_SUCCESS);
    CHECK_INT(2, fih_returns);
    CHECK_INT(0, fake.writes + fake.erases);
}

int main(void)
{
    comparison();
    update_writes_nothing();
    one_good_copy();
    no_valid_copy();
    other_functions();
    return harness_finish("UpdateAgent.boot_counter");
}
