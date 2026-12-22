/* SPDX-License-Identifier: Apache-2.0 */
/* Another session's save of the configuration lands between two steps of this service's save. The
 * Configuration service saves marks and not names, so it writes whatever is marked at that moment,
 * which may be part of a set. The check key and the order of the phases must make that harmless. */
#include "net_test.h"

// NOLINTBEGIN(bugprone-reserved-identifier): GNU linker wrapping ABI
crux_config_service_result_t
__real_crux_config_service_try_update(const char *name, const crux_config_value_t *candidate);
crux_config_service_result_t
__wrap_crux_config_service_try_update(const char *name, const crux_config_value_t *candidate);
// NOLINTEND(bugprone-reserved-identifier)

/* The updates of a save, by number from one. After them a failed save makes the set unusable. */
enum { ZERO_UPDATE = 1u, KEY_UPDATE = 5u, FLAG_UPDATE = 6u };

static size_t calls;
static size_t inject_after;  /* 1 is after the first try_update. 0 is never. */
static size_t inject_before; /* 1 is before the first try_update. 0 is never. */
static size_t mark_before;   /* Another session changes its own parameter before this one. */
static bool cut_after_inject;
/* The store refuses this key, from the update of this number until the next foreign save. */
static const char *failing_key;
static size_t failing_from;
/* The Configuration service refuses updates of this key, from the first number to the last. */
static const char *refuse_key;
static size_t refuse_from;
static size_t refuse_to;
static unsigned injected;
static crux_network_boot_reason_t reason_after_inject;
static crux_network_settings_t values_after_inject;

static void foreign_save(void)
{
    crux_config_service_save_report_t report;

    CHECK(crux_config_service_save(s_saver, &report) == CRUX_CONFIG_SERVICE_OK);
    ++injected;
    reason_after_inject = net_reboot_decision(&values_after_inject);
}

crux_config_service_result_t
__wrap_crux_config_service_try_update(const char *name, const crux_config_value_t *candidate)
{
    crux_config_service_result_t result;

    ++calls;
    if (calls == inject_before) {
        /* The fault that failed this service's save is over. */
        config_fault_write_fail_key(NULL, CRUX_CONFIG_OK);
        foreign_save();
    }
    if (calls == mark_before) {
        crux_config_service_item_t item;

        config_fault_write_fail_key(NULL, CRUX_CONFIG_OK);
        CHECK(crux_config_service_update(s_saver, NET_CFG_LIMIT, "6", 1, &item) ==
              CRUX_CONFIG_SERVICE_OK);
    }
    if (calls >= refuse_from && calls <= refuse_to && strcmp(name, refuse_key) == 0) {
        config_fault_write_fail_key(NULL, CRUX_CONFIG_OK);
        return CRUX_CONFIG_SERVICE_ERR_NOT_READY;
    }
    result = __real_crux_config_service_try_update(name, candidate);
    if (failing_key != NULL && calls == failing_from) {
        config_fault_write_fail_key(failing_key, CRUX_CONFIG_ERR_IO);
    }
    if (calls == inject_after) {
        foreign_save();
        if (cut_after_inject) {
            net_power_cut_after(0u, false);
        }
    }
    return result;
}

static void start_on(const crux_network_settings_t *stored, bool flag)
{
    config_fault_reset();
    if (stored != NULL) {
        net_store_set(stored, flag);
    }
    net_start_on_store();
    calls = 0;
}

static void save_of_b_fails(void)
{
    crux_network_state_t state;

    CHECK(crux_network_settings_request(s_both, &net_set_b, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(crux_network_settings_get(s_both, &state) == CRUX_NETWORK_OK);
    CHECK(state.save == CRUX_NETWORK_SAVE_FAILED && !state.has_saved);
}

static void save_of_b_works(void)
{
    crux_network_settings_t values;

    CHECK(crux_network_settings_request(s_both, &net_set_b, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(net_reboot_decision(&values) == CRUX_NETWORK_BOOT_SAVED && net_same(&values, &net_set_b));
}

static void run(bool saved_before, size_t after, bool cut)
{
    crux_network_settings_t values;
    crux_network_state_t state;

    start_on(saved_before ? &net_set_a : NULL, true);
    inject_after = after;
    cut_after_inject = cut;
    CHECK(crux_network_settings_request(s_both, &net_set_b, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(injected == 1u);
    /* Right after the foreign save, the store was never a mixed set that boots. */
    CHECK(reason_after_inject != CRUX_NETWORK_BOOT_SAVED ||
          net_same(&values_after_inject, &net_set_a) || net_same(&values_after_inject, &net_set_b));
    crux_network_boot_reason_t reason = net_reboot_decision(&values);
    CHECK(crux_network_settings_get(s_both, &state) == CRUX_NETWORK_OK);
    /* After the last update nothing is left to write, so the cut finds nothing to cut. */
    if (cut && after < 6u) {
        CHECK(state.save == CRUX_NETWORK_SAVE_FAILED);
        CHECK(reason != CRUX_NETWORK_BOOT_SAVED || net_same(&values, &net_set_a) ||
              net_same(&values, &net_set_b));
    } else {
        /* Everything else was written, so the whole new set is stored and it boots. */
        CHECK(state.save == CRUX_NETWORK_SAVE_NONE && state.has_saved);
        CHECK(reason == CRUX_NETWORK_BOOT_SAVED && net_same(&values, &net_set_b));
    }
}

/* This service's save fails, and another session's save lands before the service has made the set
 * unusable. It writes the mark that the failed phase left, which completes the set in the store. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a test helper
static void run_after_a_failure(const char *key, size_t from, size_t before)
{
    crux_network_settings_t values;

    /* With the flag, the recovery command had set the stored one to false. */
    start_on(&net_set_a, from != FLAG_UPDATE);
    failing_key = key;
    failing_from = from;
    inject_before = before;
    save_of_b_fails();
    CHECK(injected == 1u);
    /* The operator is told that the save failed, so the set must not be the one that boots. */
    CHECK(net_reboot_decision(&values) != CRUX_NETWORK_BOOT_SAVED);
    failing_key = NULL;
    save_of_b_works();
}

static void after_a_failed_check_key(void)
{
    run_after_a_failure(CRUX_NETWORK_SETTINGS_KEY_CHECK, KEY_UPDATE, KEY_UPDATE + 1u);
    CHECK(reason_after_inject == CRUX_NETWORK_BOOT_SAVED &&
          net_same(&values_after_inject, &net_set_b));
}

static void after_a_failed_flag(void)
{
    run_after_a_failure(CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, FLAG_UPDATE, FLAG_UPDATE + 1u);
    CHECK(reason_after_inject == CRUX_NETWORK_BOOT_SAVED &&
          net_same(&values_after_inject, &net_set_b));
}

/* The flag is taken back first, so that a save between the two updates cannot complete the set. */
static void between_the_flag_and_the_zero(void)
{
    run_after_a_failure(CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, FLAG_UPDATE, FLAG_UPDATE + 2u);
    CHECK(reason_after_inject == CRUX_NETWORK_BOOT_DISABLED);
}

/* The zero of the first phase is in the store, or the save has not touched it: a refusal in memory
 * at each update leaves nothing that boots but the untouched old set. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a test helper
static void a_refused_update(const char *key, size_t number, size_t writes)
{
    crux_network_settings_t values;
    crux_network_boot_reason_t reason;

    start_on(&net_set_a, true);
    refuse_key = key;
    refuse_from = number;
    refuse_to = number;
    save_of_b_fails();
    CHECK(config_fault_write_log_count() == writes);
    reason = net_reboot_decision(&values);
    if (writes == 0u) {
        CHECK(reason == CRUX_NETWORK_BOOT_SAVED && net_same(&values, &net_set_a));
    } else {
        CHECK(reason != CRUX_NETWORK_BOOT_SAVED);
    }
    save_of_b_works();
}

static void a_refused_zero_writes_nothing(void)
{
    a_refused_update(CRUX_NETWORK_SETTINGS_KEY_CHECK, ZERO_UPDATE, 0u);
}

/* The new key never reached the memory, and the store holds zero, so no other save is made. */
static void a_refused_new_key_needs_no_other_save(void)
{
    a_refused_update(CRUX_NETWORK_SETTINGS_KEY_CHECK, KEY_UPDATE, 4u);
}

/* The new key is in the store and the old flag is true, so the zero is written over it. */
static void a_refused_flag_ends_with_the_zero(void)
{
    a_refused_update(CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, FLAG_UPDATE, 6u);
}

/* The key write fails, and then the zero cannot be put in memory, where the new check key is still
 * marked. The service must make no save that would write it: not at the end of the failed save, not
 * in the next one, and not in a recovery. */
static void no_save_without_the_zero_key(void)
{
    crux_network_settings_t values;

    start_on(&net_set_a, true);
    failing_key = CRUX_NETWORK_SETTINGS_KEY_CHECK;
    failing_from = KEY_UPDATE;
    refuse_key = CRUX_NETWORK_SETTINGS_KEY_CHECK;
    refuse_from = KEY_UPDATE + 1u;
    refuse_to = (size_t)-1;
    save_of_b_fails();
    CHECK(config_fault_write_log_count() == 5u);
    CHECK(net_reboot_decision(&values) != CRUX_NETWORK_BOOT_SAVED);
    save_of_b_fails();
    CHECK(config_fault_write_log_count() == 5u);
    CHECK(net_reboot_decision(&values) != CRUX_NETWORK_BOOT_SAVED);
    CHECK(crux_network_settings_recover(s_both) == CRUX_NETWORK_ERR_STORE);
    CHECK(config_fault_write_log_count() == 5u);
    CHECK(net_reboot_decision(&values) != CRUX_NETWORK_BOOT_SAVED);
    failing_key = NULL;
    refuse_to = 0u;
    save_of_b_works();
}

/* The save that stores the zero after a failure is a save of every mark, as the other ones are. */
static void the_zero_is_saved_with_another_mark(void)
{
    static const char *const order[3] = {NET_CFG_LIMIT, CRUX_NETWORK_SETTINGS_KEY_CHECK,
                                         CRUX_NETWORK_SETTINGS_KEY_USE_SAVED};
    crux_network_settings_t values;
    uint8_t bytes[8] = {0};

    start_on(&net_set_a, true);
    failing_key = CRUX_NETWORK_SETTINGS_KEY_USE_SAVED;
    failing_from = FLAG_UPDATE;
    mark_before = FLAG_UPDATE + 1u;
    save_of_b_fails();
    /* The six writes of the save, the last of them failed, and three more. */
    CHECK(config_fault_write_log_count() == 9u);
    for (size_t index = 0; index < 3u; ++index) {
        CHECK(strcmp(config_fault_write_log_key(6u + index), order[index]) == 0);
    }
    CHECK(config_fault_bytes(NET_CFG_LIMIT, bytes, sizeof(bytes)) != 0u && bytes[4] == 6u);
    CHECK(net_reboot_decision(&values) == CRUX_NETWORK_BOOT_DISABLED);
}

#define CASES(saved, after)                                                                        \
    static void saved##_after##after(void)                                                         \
    {                                                                                              \
        run(STORE_##saved, after, false);                                                          \
    }                                                                                              \
    static void saved##_after##after##_cut(void)                                                   \
    {                                                                                              \
        run(STORE_##saved, after, true);                                                           \
    }
#define ALL(saved)                                                                                 \
    CASES(saved, 1)                                                                                \
    CASES(saved, 2)                                                                                \
    CASES(saved, 3)                                                                                \
    CASES(saved, 4)                                                                                \
    CASES(saved, 5)                                                                                \
    CASES(saved, 6)
#define STORE_fresh false
#define STORE_old true
ALL(fresh)
ALL(old)

#define REGISTER(saved, after)                                                                     \
    net_run_case(#saved " store, foreign save after update " #after, saved##_after##after);        \
    net_run_case(#saved " store, foreign save after update " #after ", then a power cut",          \
                 saved##_after##after##_cut)
#define REGISTER_ALL(saved)                                                                        \
    REGISTER(saved, 1);                                                                            \
    REGISTER(saved, 2);                                                                            \
    REGISTER(saved, 3);                                                                            \
    REGISTER(saved, 4);                                                                            \
    REGISTER(saved, 5);                                                                            \
    REGISTER(saved, 6)

int main(void)
{
    REGISTER_ALL(fresh);
    REGISTER_ALL(old);
    net_run_case("foreign save right after a failed check key", after_a_failed_check_key);
    net_run_case("foreign save right after a failed flag", after_a_failed_flag);
    net_run_case("foreign save between the flag and the zero", between_the_flag_and_the_zero);
    net_run_case("a refused zero writes nothing", a_refused_zero_writes_nothing);
    net_run_case("a refused new key needs no other save", a_refused_new_key_needs_no_other_save);
    net_run_case("a refused flag ends with the zero", a_refused_flag_ends_with_the_zero);
    net_run_case("no save without the zero key", no_save_without_the_zero_key);
    net_run_case("the zero is saved with another mark", the_zero_is_saved_with_another_mark);
    return net_finish("network_settings_foreign_save");
}
