/* SPDX-License-Identifier: Apache-2.0 */
/* The second network interface: its one stored record, its boot beside the first interface, its
 * requests and its recovery, that the two networks never overlap, and what a power cut or a failed
 * save leaves. Built twice, with DHCP and without it. The ports are fakes; Zephyr's client runs in
 * tests/framework/network_second. */
#include "../support/child_exit/child_exit.h"
#include "net_test.h"

#include <crux/network_settings_dhcp_port.h>

#include <sys/wait.h>
#include <unistd.h>

#define KEY CRUX_NETWORK_SECOND_KEY

static const crux_network_settings_t second_set = {0xC6120514u, 24u, false, 0u};
#define SECOND_SET_TEXT "198.18.5.20/24"
/* The other interface's default network, its set A's, and one that covers the second's default. */
static const crux_network_settings_t in_first_default = {0xC000024Du, 25u, false, 0u};
static const crux_network_settings_t in_set_a = {0xC633644Du, 16u, false, 0u};
static const crux_network_settings_t over_second = {0xC6120063u, 16u, false, 0u};

#ifdef CRUX_NETWORK_SETTINGS_DHCP
/* The first interface's client. */
static unsigned first_starts, first_stops;
static crux_network_lease_t first_lease;

bool crux_network_settings_port_dhcp_start(void)
{
    ++first_starts;
    first_lease.state = CRUX_NETWORK_LEASE_SEARCHING;
    net_port_set_running(false, NULL);
    return true;
}

void crux_network_settings_port_dhcp_stop(void)
{
    ++first_stops;
    first_lease.state = CRUX_NETWORK_LEASE_NONE;
    net_port_set_running(false, NULL);
}

void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease)
{
    *lease = first_lease;
}

static void first_gets(const crux_network_settings_t *settings)
{
    first_lease = (crux_network_lease_t){CRUX_NETWORK_LEASE_HELD, 60u, *settings};
    net_port_set_running(true, settings);
}

static void second_gets(const crux_network_settings_t *settings)
{
    net_second_port.has_running = true;
    net_second_port.running = *settings;
}

static void store_first_dhcp(void)
{
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_ADDRESS, 0u);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_PREFIX, 0u);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_GATEWAY, 0u);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_CHECK, network_dhcp_check_key());
    net_store_bool(CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, true);
}
#endif

static bool stored_is(const char *text)
{
    uint8_t wire[128];
    const size_t length = config_fault_bytes(KEY, wire, sizeof(wire));

    return length == strlen(text) + 4u && wire[1] == CRUX_CONFIG_STRING &&
           memcmp(&wire[4], text, length - 4u) == 0;
}

/* Boots both interfaces on what the store holds, and starts the service. */
static void start_on(const char *text)
{
    if (text != NULL) {
        net_store_text(KEY, text);
    }
    net_start_on_store();
}

static crux_network_state_t first_state(void)
{
    crux_network_state_t state = {0};

    CHECK(crux_network_settings_get(s_reader, &state) == CRUX_NETWORK_OK);
    return state;
}

static crux_network_state_t second_state(void)
{
    crux_network_state_t state = {0};

    CHECK(crux_network_second_get(s_reader, &state) == CRUX_NETWORK_OK);
    return state;
}

static bool only_in_use(const crux_network_findings_t *findings)
{
    return findings->count == 1u && findings->items[0].field == CRUX_NETWORK_FIELD_ADDRESS &&
           findings->items[0].problem == CRUX_NETWORK_PROBLEM_SUBNET_IN_USE;
}

/* The boot. */

static void nothing_saved_applies_the_default(void)
{
    crux_network_boot_report_t report;

    config_fault_reset();
    start_on(NULL);
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_NOT_STORED && net_second_report.applied);
    CHECK(net_second_report.source == CRUX_NETWORK_SOURCE_DEFAULT && net_second_report.persistence);
    CHECK(net_same(&net_second_report.values, &net_second_defaults));
    CHECK(net_second_port.applies == 1u &&
          net_same(&net_second_port.applied, &net_second_defaults));
    CHECK(net_port_apply_count() == 1u && net_same(net_port_applied(0), &net_defaults));
    CHECK(config_fault_writes() == 0u);
    crux_network_settings_boot_report(&report);
    CHECK(report.reason == CRUX_NETWORK_BOOT_NOT_STORED);
}

/* The records of a device whose earlier firmware had one interface. */
static void records_of_a_device_with_one_interface_still_load(void)
{
    crux_network_boot_report_t report;

    config_fault_reset();
    net_store_set(&net_set_a, true);
    start_on(NULL);
    crux_network_settings_boot_report(&report);
    CHECK(report.reason == CRUX_NETWORK_BOOT_SAVED && net_same(&report.values, &net_set_a));
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_NOT_STORED);
    CHECK(net_second_port.applies == 1u &&
          net_same(&net_second_port.applied, &net_second_defaults));
}

static void a_saved_address_applies(void)
{
    config_fault_reset();
    start_on(SECOND_SET_TEXT);
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_SAVED && net_second_report.applied);
    CHECK(net_second_report.source == CRUX_NETWORK_SOURCE_SAVED);
    CHECK(net_second_port.applies == 1u && net_same(&net_second_port.applied, &second_set));
    CHECK(second_state().has_saved && !second_state().reboot_required);
}

static void a_recovered_record_is_the_default(void)
{
    config_fault_reset();
    start_on("");
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_DISABLED);
    CHECK(net_same(&net_second_port.applied, &net_second_defaults));
    CHECK(!second_state().has_saved);
}

static void a_text_that_is_no_choice_is_the_default(void)
{
    static const char *const texts[] = {
        "198.18.5.20",
        "198.18.5.20/",
        "198.18.5.20/0",
        "198.18.5.20/31",
        "198.18.5.20/024",
        "198.18.5.20/2a",
        "198.18.5.0/24",
        "198.18.5.20/24 ",
        "198.18.5.20/24/24",
        " 198.18.5.20/24",
        "DHCP",
        "dhcp4",
        "198.018.5.20/24",
        "/24",
        "none",
#ifndef CRUX_NETWORK_SETTINGS_DHCP
        "dhcp",
#endif
    };

    for (size_t index = 0; index < sizeof(texts) / sizeof(texts[0]); ++index) {
        const net_options_t keep = {true, 0, false};
        crux_network_boot_report_t first;

        config_fault_reset();
        net_store_text(KEY, texts[index]);
        net_boot_with(&keep, &first);
        if (net_second_report.reason != CRUX_NETWORK_BOOT_VALUES_INVALID) {
            printf("  %s\n", texts[index]);
        }
        CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_VALUES_INVALID);
        CHECK(net_same(&net_second_port.applied, &net_second_defaults));
    }
    config_fault_reset();
    net_store_u32(KEY, 5u);
    start_on(NULL);
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_RECORD_INVALID);
}

static void a_refused_address_leaves_the_default(void)
{
    config_fault_reset();
    net_second_port.refuse_apply = true;
    start_on(SECOND_SET_TEXT);
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_APPLY_FAILED && !net_second_report.applied);
    CHECK(net_second_port.applies == 2u &&
          net_same(&net_second_port.applied, &net_second_defaults));
}

static void defaults_that_cannot_work_are_refused(void)
{
    crux_network_settings_config_t config = {net_second_defaults};

    net_second_no_boot = true;
    net_boot(NULL);
    config.defaults.has_gateway = true;
    config.defaults.gateway = 0xC6120001u;
    CHECK(crux_network_second_boot(&config, NULL) == CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    config.defaults = in_first_default;
    CHECK(crux_network_second_boot(&config, NULL) == CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    config.defaults = second_set;
    config.defaults.prefix_length = 31u;
    CHECK(crux_network_second_boot(&config, NULL) == CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    CHECK(crux_network_second_boot(NULL, NULL) == CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    CHECK(net_second_port.applies == 0u);
}

static void the_boot_needs_the_first_interface(void)
{
    const crux_network_settings_config_t config = {net_second_defaults};

    CHECK(crux_network_second_boot(&config, NULL) == CRUX_NETWORK_ERR_NOT_READY);
}

static void the_start_needs_the_boot_of_both(void)
{
    net_second_no_boot = true;
    net_boot(NULL);
    /* Without the boot call the entry is not initialised, which the table refuses too. */
    CHECK(crux_config_service_start(net_table(), NET_TABLE_ENTRIES) != CRUX_CONFIG_SERVICE_OK);
    CHECK(crux_network_settings_start() == CRUX_NETWORK_ERR_NOT_READY);
}

static void the_start_needs_the_entry(void)
{
    net_second_no_entry = true;
    net_boot(NULL);
    CHECK(crux_config_service_start(net_table(), NET_TABLE_ENTRIES - 1u) == CRUX_CONFIG_SERVICE_OK);
    CHECK(crux_network_settings_start() == CRUX_NETWORK_ERR_NOT_READY);
}

/* Two networks that overlap. */

static void an_overlap_at_the_boot_keeps_the_first(void)
{
    crux_network_boot_report_t report;

    config_fault_reset();
    net_store_set(&net_set_a, true);
    start_on("198.51.100.77/16");
    crux_network_settings_boot_report(&report);
    CHECK(report.reason == CRUX_NETWORK_BOOT_SAVED);
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_OVERLAP && net_second_report.applied);
    CHECK(net_second_report.source == CRUX_NETWORK_SOURCE_DEFAULT);
    CHECK(net_second_port.applies == 1u &&
          net_same(&net_second_port.applied, &net_second_defaults));
    /* The next boot would do the same. */
    CHECK(!second_state().reboot_required);
}

static void an_overlap_with_the_default_too_applies_nothing(void)
{
    static const char *const texts[] = {SECOND_SET_TEXT, ""};

    for (size_t index = 0; index < 2u; ++index) {
        const net_options_t keep = {true, 0, false};
        crux_network_boot_report_t first;

        config_fault_reset();
        net_store_set(&over_second, true);
        net_store_text(KEY, texts[index]);
        net_boot_with(&keep, &first);
        CHECK(first.reason == CRUX_NETWORK_BOOT_SAVED && first.applied);
        CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_OVERLAP);
        CHECK(!net_second_report.applied && net_second_port.applies == 0u);
    }
}

static void a_request_in_the_other_network_is_refused(void)
{
    crux_network_findings_t findings = {0};

    net_start();
    CHECK(crux_network_second_request(s_writer, &in_first_default, &findings) ==
          CRUX_NETWORK_ERR_REJECTED);
    CHECK(only_in_use(&findings));
    CHECK(crux_network_second_request(s_writer, &in_first_default, NULL) ==
          CRUX_NETWORK_ERR_REJECTED);
    CHECK(crux_network_settings_request(s_writer, &over_second, &findings) ==
          CRUX_NETWORK_ERR_REJECTED);
    CHECK(only_in_use(&findings));
    CHECK(crux_network_settings_request(s_writer, &over_second, NULL) == CRUX_NETWORK_ERR_REJECTED);
    CHECK(!crux_network_settings_save_pending() && config_fault_writes() == 0u);
    CHECK(net_events_count() == 0u);
}

/* What counts is the network that the other interface gets at the next boot. */
static void a_request_is_held_to_the_next_boot(void)
{
    crux_network_findings_t findings = {0};

    net_start();
    CHECK(crux_network_settings_request(s_writer, &net_set_a, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_second_request(s_writer, &in_set_a, &findings) == CRUX_NETWORK_ERR_REJECTED);
    CHECK(only_in_use(&findings));
    CHECK(crux_network_second_request(s_writer, &in_first_default, &findings) == CRUX_NETWORK_OK);
    CHECK(findings.count == 0u);
    /* The network that the second interface leaves is free, and the one that it takes is not. */
    CHECK(crux_network_settings_work_once() && crux_network_settings_work_once());
    CHECK(!crux_network_settings_work_once());
    CHECK(crux_network_settings_request(s_writer, &net_defaults, &findings) ==
          CRUX_NETWORK_ERR_REJECTED);
    CHECK(only_in_use(&findings));
    CHECK(crux_network_settings_request(s_writer, &over_second, NULL) == CRUX_NETWORK_OK);
}

/* The state, the request and the save. */

static void a_request_is_saved_and_nothing_applies_now(void)
{
    crux_network_state_t state;
    crux_network_settings_t values = {0};

    net_start();
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_save_pending());
    CHECK(second_state().save == CRUX_NETWORK_SAVE_PENDING);
    CHECK(first_state().save == CRUX_NETWORK_SAVE_NONE);
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_ERR_BUSY);
    CHECK(crux_network_second_recover(s_writer) == CRUX_NETWORK_ERR_BUSY);
    CHECK(crux_network_settings_work_once());
    CHECK(!crux_network_settings_save_pending() && !crux_network_settings_work_once());

    state = second_state();
    CHECK(state.save == CRUX_NETWORK_SAVE_NONE && state.has_saved && state.reboot_required);
    CHECK(net_same(&state.saved, &second_set) && net_same(&state.running, &net_second_defaults));
    CHECK(!state.dhcp && !state.saved_dhcp && state.lease.state == CRUX_NETWORK_LEASE_NONE);
    CHECK(net_second_port.applies == 1u && config_fault_writes() == 1u);
    CHECK(stored_is(SECOND_SET_TEXT));
    CHECK(net_events_count() == 1u);
    CHECK(net_events_of(CRUX_NETWORK_SETTINGS_EVENT_SECOND_CHANGED) == 1u);
    CHECK(net_events_get(0)->session.value == s_writer.value);
    CHECK(network_second_test_reboot(&values) == CRUX_NETWORK_BOOT_SAVED);
    CHECK(net_same(&values, &second_set));

    /* The first interface did not change. */
    CHECK(!first_state().reboot_required && !first_state().has_saved);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_NOT_STORED);
}

static void the_two_saves_are_separate(void)
{
    crux_network_settings_t values = {0};

    net_start();
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_request(s_writer, &net_set_a, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once() && crux_network_settings_work_once());
    CHECK(net_reboot_decision(&values) == CRUX_NETWORK_BOOT_SAVED && net_same(&values, &net_set_a));
    CHECK(network_second_test_reboot(&values) == CRUX_NETWORK_BOOT_SAVED &&
          net_same(&values, &second_set));
    /* Recovering one leaves the other. */
    CHECK(crux_network_settings_recover(s_writer) == CRUX_NETWORK_OK);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_DISABLED);
    CHECK(network_second_test_reboot(NULL) == CRUX_NETWORK_BOOT_SAVED);
}

static void a_bad_request_is_refused(void)
{
    crux_network_settings_t bad = second_set;
    crux_network_findings_t findings = {0};
    crux_network_state_t state;

    net_start();
    CHECK(crux_network_second_request(s_writer, NULL, NULL) == CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    CHECK(crux_network_second_get(s_reader, NULL) == CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    bad.has_gateway = true;
    bad.gateway = 0xC6120501u;
    CHECK(crux_network_second_request(s_writer, &bad, &findings) ==
          CRUX_NETWORK_ERR_INVALID_ARGUMENT);
    bad = second_set;
    bad.prefix_length = 31u;
    CHECK(crux_network_second_request(s_writer, &bad, &findings) == CRUX_NETWORK_ERR_REJECTED);
    CHECK(findings.count == 1u &&
          findings.items[0].problem == CRUX_NETWORK_PROBLEM_PREFIX_NOT_USABLE);

    CHECK(crux_network_second_request(s_reader, &second_set, NULL) == CRUX_NETWORK_ERR_DENIED);
    CHECK(crux_network_second_recover(s_reader) == CRUX_NETWORK_ERR_DENIED);
    CHECK(crux_network_second_get(s_writer, &state) == CRUX_NETWORK_ERR_DENIED);
    CHECK(crux_network_second_request(s_never_valid, &second_set, NULL) ==
          CRUX_NETWORK_ERR_SESSION_INVALID);
    CHECK(net_denials() == 3u && config_fault_writes() == 0u && net_events_count() == 0u);
}

static void nothing_works_before_the_start(void)
{
    crux_network_state_t state;

    net_boot(NULL);
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_ERR_NOT_READY);
    CHECK(crux_network_second_request_dhcp(s_writer) == CRUX_NETWORK_ERR_NOT_READY);
    CHECK(crux_network_second_recover(s_writer) == CRUX_NETWORK_ERR_NOT_READY);
    CHECK(crux_network_second_get(s_reader, &state) == CRUX_NETWORK_ERR_NOT_READY);
}

static void the_entry_is_private(void)
{
    const crux_config_service_entry_t *entry = crux_network_second_entries(NULL);

    CHECK(strcmp(entry->read_permission, CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE) == 0);
    CHECK(strcmp(entry->write_permission, CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE) == 0);
    CHECK(entry->activation == CRUX_CONFIG_ACTIVATION_RESTART);
}

static void recover_brings_the_default_back(void)
{
    crux_network_state_t state;

    config_fault_reset();
    start_on(SECOND_SET_TEXT);
    CHECK(crux_network_second_recover(s_writer) == CRUX_NETWORK_OK);
    CHECK(stored_is(""));
    state = second_state();
    CHECK(!state.has_saved && state.reboot_required && state.save == CRUX_NETWORK_SAVE_NONE);
    CHECK(net_events_count() == 1u);
    CHECK(net_events_of(CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVED_IGNORED) == 1u);
    CHECK(network_second_test_reboot(NULL) == CRUX_NETWORK_BOOT_DISABLED);
}

/* Recovery is the way out, so an overlap never refuses it. The next boot resolves it. */
static void recover_is_not_refused_for_an_overlap(void)
{
    config_fault_reset();
    start_on("203.0.113.9/24");
    CHECK(crux_network_settings_request(s_writer, &over_second, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(crux_network_second_recover(s_writer) == CRUX_NETWORK_OK);
    CHECK(stored_is(""));
}

static void a_recovery_that_cannot_save_says_so(void)
{
    config_fault_reset();
    start_on(SECOND_SET_TEXT);
    config_fault_write_fail_key(KEY, CRUX_CONFIG_ERR_IO);
    CHECK(crux_network_second_recover(s_writer) == CRUX_NETWORK_ERR_STORE);
    CHECK(net_events_of(CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVE_FAILED) == 1u);
    CHECK(!crux_network_settings_save_pending());
}

/* Power cuts and failed writes: one record, so the old choice or the new one. */

static void in_child(void (*body)(size_t), size_t number)
{
    int status = 0;
    pid_t child;

    fflush(NULL);
    child = fork();
    if (child == 0) {
        access_test_failures = 0;
        body(number);
        fflush(NULL);
        crux_test_child_exit(access_test_failures == 0 ? 0 : 1);
    }
    waitpid(child, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("  failed: %zu\n", number);
        CHECK(false);
    }
}

static void a_cut_save(size_t lands)
{
    crux_network_settings_t values = {0};
    static const crux_network_settings_t old = {0xC6120914u, 24u, false, 0u};

    config_fault_reset();
    start_on("198.18.9.20/24");
    net_power_cut_after(0u, lands != 0u);
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(network_second_test_reboot(&values) == CRUX_NETWORK_BOOT_SAVED);
    CHECK(net_same(&values, lands != 0u ? &second_set : &old));
    /* The store took nothing back, so what the next boot does is not known. */
    CHECK(second_state().save == CRUX_NETWORK_SAVE_FAILED && !second_state().has_saved);
}

static void a_power_cut_leaves_the_old_choice_or_the_new_one(void)
{
    in_child(a_cut_save, 0u);
    in_child(a_cut_save, 1u);
}

static size_t writes_seen;
static bool first_write_lands;

static void the_first_write_fails(void *context)
{
    (void)context;
    config_fault_write((config_fault_write_options_t){
        writes_seen == 0u ? CRUX_CONFIG_ERR_IO : CRUX_CONFIG_OK, first_write_lands});
    ++writes_seen;
}

static void a_failed_save(size_t lands)
{
    crux_network_state_t state;
    crux_network_settings_t values = {0};

    config_fault_reset();
    start_on("198.18.9.20/24");
    first_write_lands = lands != 0u;
    config_fault_write_hook(the_first_write_fails, NULL);
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    state = second_state();
    CHECK(state.save == CRUX_NETWORK_SAVE_FAILED && state.failure == CRUX_NETWORK_FAILURE_STORAGE);
    CHECK(state.has_saved && state.saved.address == 0xC6120914u && !state.reboot_required);
    CHECK(net_events_count() == 1u);
    CHECK(net_events_of(CRUX_NETWORK_SETTINGS_EVENT_SECOND_SAVE_FAILED) == 1u);
    CHECK(network_second_test_reboot(&values) == CRUX_NETWORK_BOOT_SAVED);
    CHECK(values.address == 0xC6120914u);
    /* The next request works. */
    CHECK(crux_network_second_request(s_writer, &second_set, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(second_state().save == CRUX_NETWORK_SAVE_NONE && stored_is(SECOND_SET_TEXT));
}

static void a_failed_save_puts_the_old_choice_back(void)
{
    in_child(a_failed_save, 0u);
    in_child(a_failed_save, 1u);
}

/* DHCP. */

#ifndef CRUX_NETWORK_SETTINGS_DHCP
static void an_image_without_dhcp_refuses_it(void)
{
    crux_network_lease_t lease = {CRUX_NETWORK_LEASE_HELD, 1u, second_set};

    net_start();
    CHECK(crux_network_second_request_dhcp(s_writer) == CRUX_NETWORK_ERR_NOT_SUPPORTED);
    CHECK(crux_network_second_request_dhcp(s_reader) == CRUX_NETWORK_ERR_DENIED);
    crux_network_second_lease(&lease);
    CHECK(lease.state == CRUX_NETWORK_LEASE_NONE && lease.remaining_s == 0u);
    CHECK(crux_network_second_check_leases(1000u) == CRUX_NETWORK_REFUSED_NONE);
}
#else
static void dhcp_is_saved_and_started_at_the_next_boot(void)
{
    crux_network_state_t state;

    config_fault_reset();
    start_on(NULL);
    CHECK(net_second_port.client_starts == 0u);
    CHECK(crux_network_second_request_dhcp(s_writer) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(stored_is("dhcp"));
    state = second_state();
    CHECK(!state.dhcp && state.saved_dhcp && !state.has_saved && state.reboot_required);
    CHECK(network_second_test_reboot(NULL) == CRUX_NETWORK_BOOT_SAVED_DHCP);
}

static void saved_dhcp_starts_the_client(void)
{
    crux_network_state_t state;

    config_fault_reset();
    start_on("dhcp");
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_SAVED_DHCP && net_second_report.applied);
    CHECK(net_second_port.client_starts == 1u && net_second_port.applies == 0u);
    CHECK(first_starts == 0u);
    state = second_state();
    CHECK(state.dhcp && state.saved_dhcp && !state.has_running && !state.reboot_required);
    CHECK(state.lease.state == CRUX_NETWORK_LEASE_SEARCHING);
    CHECK(!first_state().dhcp && first_state().lease.state == CRUX_NETWORK_LEASE_NONE);
    second_gets(&second_set);
    state = second_state();
    CHECK(state.has_running && net_same(&state.running, &second_set) && !state.reboot_required);
    CHECK(state.lease.state == CRUX_NETWORK_LEASE_HELD);
    /* A network from a server is not known at the next boot, so it refuses nothing. */
    CHECK(crux_network_settings_request(s_writer, &over_second, NULL) == CRUX_NETWORK_OK);
}

static void a_client_that_does_not_start_leaves_the_default(void)
{
    config_fault_reset();
    net_second_port.refuse_client = true;
    start_on("dhcp");
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_APPLY_FAILED && net_second_report.applied);
    CHECK(net_same(&net_second_port.applied, &net_second_defaults));
    CHECK(!second_state().dhcp && second_state().saved_dhcp && second_state().reboot_required);
}

static void a_lease_of_another_network_stays(void)
{
    config_fault_reset();
    start_on("dhcp");
    CHECK(crux_network_second_check_leases(1000u) == CRUX_NETWORK_REFUSED_NONE);
    second_gets(&second_set);
    CHECK(crux_network_second_check_leases(2000u) == CRUX_NETWORK_REFUSED_NONE);
    CHECK(net_second_port.client_stops == 0u && first_stops == 0u);
}

static void a_lease_in_the_first_network_is_refused(void)
{
    config_fault_reset();
    start_on("dhcp");
    second_gets(&in_first_default);
    CHECK(crux_network_second_check_leases(1000u) == CRUX_NETWORK_REFUSED_SECOND);
    CHECK(net_second_port.client_stops == 1u && first_stops == 0u);
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_REFUSED);
    CHECK(!second_state().has_running && first_state().has_running);
    /* Told once, and asked again only later. */
    CHECK(crux_network_second_check_leases(1000u + CRUX_NETWORK_SECOND_RETRY_MS - 1u) ==
          CRUX_NETWORK_REFUSED_NONE);
    CHECK(net_second_port.client_starts == 1u);
    CHECK(crux_network_second_check_leases(1000u + CRUX_NETWORK_SECOND_RETRY_MS) ==
          CRUX_NETWORK_REFUSED_NONE);
    CHECK(net_second_port.client_starts == 2u);
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_SEARCHING);
    second_gets(&second_set);
    CHECK(crux_network_second_check_leases(1001u + CRUX_NETWORK_SECOND_RETRY_MS) ==
          CRUX_NETWORK_REFUSED_NONE);
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_HELD);
}

static void the_first_lease_yields_to_a_static_second(void)
{
    config_fault_reset();
    store_first_dhcp();
    start_on(SECOND_SET_TEXT);
    CHECK(net_second_report.reason == CRUX_NETWORK_BOOT_SAVED && first_starts == 1u);
    first_gets(&over_second);
    CHECK(crux_network_second_check_leases(5u) == CRUX_NETWORK_REFUSED_FIRST);
    CHECK(first_stops == 1u && net_second_port.client_stops == 0u);
    CHECK(first_state().lease.state == CRUX_NETWORK_LEASE_REFUSED && first_state().dhcp);
    CHECK(second_state().has_running);
    CHECK(crux_network_second_check_leases(5u + CRUX_NETWORK_SECOND_RETRY_MS) ==
          CRUX_NETWORK_REFUSED_NONE);
    CHECK(first_starts == 2u && first_state().lease.state == CRUX_NETWORK_LEASE_SEARCHING);
}

static void of_two_leases_the_second_yields(void)
{
    config_fault_reset();
    store_first_dhcp();
    start_on("dhcp");
    first_gets(&over_second);
    second_gets(&second_set);
    CHECK(crux_network_second_check_leases(5u) == CRUX_NETWORK_REFUSED_SECOND);
    CHECK(first_stops == 0u && net_second_port.client_stops == 1u);
    CHECK(first_state().lease.state == CRUX_NETWORK_LEASE_HELD);
}

/* What the port reports for an address whose netmask has no prefix length. It has no values for
 * such an interface, so nothing can be compared. */
static const crux_network_settings_t no_prefix = {0xC6120514u, 0u, false, 0u};

static void a_second_lease_without_a_prefix_length_is_refused(void)
{
    config_fault_reset();
    start_on("dhcp");
    net_second_port.running = no_prefix;
    net_second_port.no_prefix = true;
    /* Until the check it is no lease that can be used. */
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_SEARCHING);
    CHECK(second_state().lease.values.address == 0u && !second_state().has_running);
    CHECK(crux_network_second_check_leases(1000u) == CRUX_NETWORK_REFUSED_SECOND);
    CHECK(net_second_port.client_stops == 1u && first_stops == 0u);
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_REFUSED);
    CHECK(crux_network_second_check_leases(1001u) == CRUX_NETWORK_REFUSED_NONE);
    CHECK(crux_network_second_check_leases(1000u + CRUX_NETWORK_SECOND_RETRY_MS) ==
          CRUX_NETWORK_REFUSED_NONE);
    CHECK(net_second_port.client_starts == 2u);
}

static void a_first_lease_without_a_prefix_length_is_refused(void)
{
    config_fault_reset();
    store_first_dhcp();
    start_on(SECOND_SET_TEXT);
    first_lease = (crux_network_lease_t){CRUX_NETWORK_LEASE_HELD, 60u, no_prefix};
    CHECK(first_state().lease.state == CRUX_NETWORK_LEASE_SEARCHING);
    CHECK(first_state().lease.values.address == 0u && first_state().lease.remaining_s == 0u);
    CHECK(crux_network_second_check_leases(5u) == CRUX_NETWORK_REFUSED_FIRST);
    CHECK(first_stops == 1u && net_second_port.client_stops == 0u);
    CHECK(first_state().lease.state == CRUX_NETWORK_LEASE_REFUSED && second_state().has_running);
    CHECK(crux_network_second_check_leases(5u + CRUX_NETWORK_SECOND_RETRY_MS) ==
          CRUX_NETWORK_REFUSED_NONE);
    CHECK(first_starts == 2u && first_state().lease.state == CRUX_NETWORK_LEASE_SEARCHING);
}

/* A call names one interface, so the other one follows in the next. */
static void two_leases_without_a_prefix_length_are_refused_in_turn(void)
{
    config_fault_reset();
    store_first_dhcp();
    start_on("dhcp");
    first_lease = (crux_network_lease_t){CRUX_NETWORK_LEASE_HELD, 60u, no_prefix};
    net_second_port.running = no_prefix;
    net_second_port.no_prefix = true;
    CHECK(crux_network_second_check_leases(5u) == CRUX_NETWORK_REFUSED_FIRST);
    CHECK(crux_network_second_check_leases(6u) == CRUX_NETWORK_REFUSED_SECOND);
    CHECK(crux_network_second_check_leases(7u) == CRUX_NETWORK_REFUSED_NONE);
    CHECK(first_stops == 1u && net_second_port.client_stops == 1u);
}

/* A client that does not start again is tried again, and the lease stays refused. */
static void a_retry_that_fails_is_repeated(void)
{
    config_fault_reset();
    start_on("dhcp");
    second_gets(&in_first_default);
    CHECK(crux_network_second_check_leases(0u) == CRUX_NETWORK_REFUSED_SECOND);
    net_second_port.refuse_client = true;
    (void)crux_network_second_check_leases(CRUX_NETWORK_SECOND_RETRY_MS);
    CHECK(net_second_port.client_starts == 2u);
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_REFUSED);
    (void)crux_network_second_check_leases(CRUX_NETWORK_SECOND_RETRY_MS + 1u);
    CHECK(net_second_port.client_starts == 2u);
    net_second_port.refuse_client = false;
    (void)crux_network_second_check_leases(UINT64_C(2) * CRUX_NETWORK_SECOND_RETRY_MS);
    CHECK(net_second_port.client_starts == 3u);
    CHECK(second_state().lease.state == CRUX_NETWORK_LEASE_SEARCHING);
}
#endif

#define RUN(body) net_run_case(#body, body)

int main(void)
{
    RUN(nothing_saved_applies_the_default);
    RUN(records_of_a_device_with_one_interface_still_load);
    RUN(a_saved_address_applies);
    RUN(a_recovered_record_is_the_default);
    RUN(a_text_that_is_no_choice_is_the_default);
    RUN(a_refused_address_leaves_the_default);
    RUN(defaults_that_cannot_work_are_refused);
    RUN(the_boot_needs_the_first_interface);
    RUN(the_start_needs_the_boot_of_both);
    RUN(the_start_needs_the_entry);
    RUN(an_overlap_at_the_boot_keeps_the_first);
    RUN(an_overlap_with_the_default_too_applies_nothing);
    RUN(a_request_in_the_other_network_is_refused);
    RUN(a_request_is_held_to_the_next_boot);
    RUN(a_request_is_saved_and_nothing_applies_now);
    RUN(the_two_saves_are_separate);
    RUN(a_bad_request_is_refused);
    RUN(nothing_works_before_the_start);
    RUN(the_entry_is_private);
    RUN(recover_brings_the_default_back);
    RUN(recover_is_not_refused_for_an_overlap);
    RUN(a_recovery_that_cannot_save_says_so);
    RUN(a_power_cut_leaves_the_old_choice_or_the_new_one);
    RUN(a_failed_save_puts_the_old_choice_back);
#ifndef CRUX_NETWORK_SETTINGS_DHCP
    RUN(an_image_without_dhcp_refuses_it);
#else
    RUN(dhcp_is_saved_and_started_at_the_next_boot);
    RUN(saved_dhcp_starts_the_client);
    RUN(a_client_that_does_not_start_leaves_the_default);
    RUN(a_lease_of_another_network_stays);
    RUN(a_lease_in_the_first_network_is_refused);
    RUN(the_first_lease_yields_to_a_static_second);
    RUN(of_two_leases_the_second_yields);
    RUN(a_second_lease_without_a_prefix_length_is_refused);
    RUN(a_first_lease_without_a_prefix_length_is_refused);
    RUN(two_leases_without_a_prefix_length_are_refused_in_turn);
    RUN(a_retry_that_fails_is_repeated);
#endif
    return net_finish("network_settings_second");
}
