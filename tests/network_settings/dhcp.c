/* SPDX-License-Identifier: Apache-2.0 */
/* The choice of DHCP, on the service as an image with DHCP builds it: how it is saved, what a boot
 * makes of it, what GET shows, and that no power cut and no failed save leaves a mixture. The DHCP
 * port is the fake below; the client itself is Zephyr's, and tests/framework/network_dhcp runs it.
 */
#include "../support/child_exit/child_exit.h"
#include "net_test.h"

#include <crux/network_settings_dhcp_port.h>

#include <sys/wait.h>
#include <unistd.h>

/* The stored form of the choice. A device in use holds this number, so it never changes. */
#define DHCP_CHECK_KEY 0x0E76BD9Cu

static const crux_network_settings_t no_values = {0u, 0u, false, 0u};
static const crux_network_settings_t leased = {0xCB007132u, 24u, true, 0xCB007101u};

/* The fake port. */
static bool client_refuses;
static unsigned client_starts;
static crux_network_lease_t client_lease;

bool crux_network_settings_port_dhcp_start(void)
{
    ++client_starts;
    return !client_refuses;
}

void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease)
{
    *lease = client_lease;
}

#ifdef CRUX_NETWORK_SETTINGS_SECOND
/* Only a lease that overlaps the second interface's network stops the client, and none does. */
void crux_network_settings_port_dhcp_stop(void)
{
    CHECK(false);
}
#endif

static void client_searches(void)
{
    client_lease = (crux_network_lease_t){CRUX_NETWORK_LEASE_SEARCHING, 0u, no_values};
    net_port_set_running(false, NULL);
}

static void client_holds(uint32_t remaining_s)
{
    client_lease = (crux_network_lease_t){CRUX_NETWORK_LEASE_HELD, remaining_s, leased};
    net_port_set_running(true, &leased);
}

static void store_dhcp(bool use_saved)
{
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_ADDRESS, 0u);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_PREFIX, 0u);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_GATEWAY, 0u);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_CHECK, DHCP_CHECK_KEY);
    net_store_bool(CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, use_saved);
}

static crux_network_state_t state_now(void)
{
    crux_network_state_t state = {0};

    CHECK(crux_network_settings_get(s_reader, &state) == CRUX_NETWORK_OK);
    return state;
}

static crux_network_boot_report_t boot_on_store(size_t apply_failures)
{
    const net_options_t options = {true, apply_failures, false};
    crux_network_boot_report_t report = {0};

    net_boot_with(&options, &report);
    return report;
}

/* What the boot makes of the store. */

static void nothing_saved_is_static(void)
{
    crux_network_boot_report_t report = {0};
    crux_network_lease_t lease = {CRUX_NETWORK_LEASE_HELD, 1u, leased};

    CHECK(crux_network_settings_dhcp_supported());
    net_boot(&report);
    CHECK(report.reason == CRUX_NETWORK_BOOT_NOT_STORED && report.applied);
    CHECK(net_port_apply_count() == 1u && net_same(net_port_applied(0), &net_defaults));
    CHECK(client_starts == 0u);
    client_holds(60u);
    crux_network_settings_lease(&lease);
    CHECK(lease.state == CRUX_NETWORK_LEASE_NONE && lease.remaining_s == 0u);
}

/* The records of a version without DHCP: they mean what they meant. */
static void a_static_set_that_was_saved_before_still_applies(void)
{
    crux_network_boot_report_t report;

    config_fault_reset();
    net_store_set(&net_set_a, true);
    report = boot_on_store(0u);
    CHECK(report.reason == CRUX_NETWORK_BOOT_SAVED);
    CHECK(report.source == CRUX_NETWORK_SOURCE_SAVED && net_same(&report.values, &net_set_a));
    CHECK(client_starts == 0u);
}

static void saved_dhcp_starts_the_client_and_applies_no_address(void)
{
    crux_network_boot_report_t report;

    config_fault_reset();
    store_dhcp(true);
    report = boot_on_store(0u);
    CHECK(report.reason == CRUX_NETWORK_BOOT_SAVED_DHCP);
    CHECK(report.source == CRUX_NETWORK_SOURCE_SAVED && report.applied && report.persistence);
    CHECK(net_same(&report.values, &no_values));
    CHECK(client_starts == 1u && net_port_apply_count() == 0u);
}

static void a_client_that_does_not_start_leaves_the_default_address(void)
{
    crux_network_boot_report_t report;
    crux_network_lease_t lease;

    config_fault_reset();
    store_dhcp(true);
    client_refuses = true;
    report = boot_on_store(0u);
    CHECK(report.reason == CRUX_NETWORK_BOOT_APPLY_FAILED);
    CHECK(report.source == CRUX_NETWORK_SOURCE_DEFAULT && report.applied);
    CHECK(net_same(&report.values, &net_defaults));
    CHECK(net_port_apply_count() == 1u && net_same(net_port_applied(0), &net_defaults));
    crux_network_settings_lease(&lease);
    CHECK(lease.state == CRUX_NETWORK_LEASE_NONE);

    report = boot_on_store(1u);
    CHECK(report.reason == CRUX_NETWORK_BOOT_APPLY_FAILED && !report.applied);
}

/* The three zeros alone, or with the check key of anything else, are damage and not a choice. */
static void only_the_whole_choice_is_dhcp(void)
{
    static const char *const values_at[3] = {CRUX_NETWORK_SETTINGS_KEY_ADDRESS,
                                             CRUX_NETWORK_SETTINGS_KEY_PREFIX,
                                             CRUX_NETWORK_SETTINGS_KEY_GATEWAY};
    crux_network_settings_t values = {0};

    net_start();
    CHECK(network_dhcp_check_key() == DHCP_CHECK_KEY);
    store_dhcp(true);
    CHECK(net_reboot_decision(&values) == CRUX_NETWORK_BOOT_SAVED_DHCP);
    CHECK(net_same(&values, &no_values));
    store_dhcp(false);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_DISABLED);

    store_dhcp(true);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_CHECK, 0u);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_VALUES_INVALID);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_CHECK, crux_network_settings_check_key(&no_values));
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_VALUES_INVALID);
    for (size_t index = 0; index < 3u; ++index) {
        store_dhcp(true);
        net_store_u32(values_at[index], 24u);
        CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_VALUES_INVALID);
    }
    /* A usable static set with the check key of DHCP. */
    net_store_set(&net_set_a, true);
    net_store_u32(CRUX_NETWORK_SETTINGS_KEY_CHECK, DHCP_CHECK_KEY);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_CHECK_MISMATCH);
}

/* The request and the save. */

static void a_request_is_saved_and_nothing_applies_now(void)
{
    crux_network_state_t state;

    net_start();
    CHECK(crux_network_settings_request_dhcp(s_writer) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_save_pending());
    CHECK(state_now().save == CRUX_NETWORK_SAVE_PENDING);
    /* One save at a time, whichever kind. */
    CHECK(crux_network_settings_request_dhcp(s_writer) == CRUX_NETWORK_ERR_BUSY);
    CHECK(crux_network_settings_request(s_writer, &net_set_a, NULL) == CRUX_NETWORK_ERR_BUSY);
    CHECK(crux_network_settings_work_once());

    state = state_now();
    CHECK(state.save == CRUX_NETWORK_SAVE_NONE);
    CHECK(!state.dhcp && state.saved_dhcp && !state.has_saved && state.reboot_required);
    CHECK(state.lease.state == CRUX_NETWORK_LEASE_NONE);
    CHECK(net_same(&state.running, &net_defaults));
    CHECK(client_starts == 0u && net_port_apply_count() == 1u);
    CHECK(net_events_count() == 1u && net_events_of(CRUX_NETWORK_SETTINGS_EVENT_CHANGED) == 1u);
    CHECK(net_events_get(0)->session.value == s_writer.value);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_SAVED_DHCP);
}

static void a_request_needs_the_permission(void)
{
    net_start();
    CHECK(crux_network_settings_request_dhcp(s_reader) == CRUX_NETWORK_ERR_DENIED);
    CHECK(crux_network_settings_request_dhcp(s_forced) == CRUX_NETWORK_ERR_DENIED);
    CHECK(crux_network_settings_request_dhcp(s_never_valid) == CRUX_NETWORK_ERR_SESSION_INVALID);
    CHECK(net_denials() == 2u);
    CHECK(!crux_network_settings_save_pending() && net_events_count() == 0u);
}

static void a_request_before_the_start_is_not_ready(void)
{
    net_boot(NULL);
    CHECK(crux_network_settings_request_dhcp(s_writer) == CRUX_NETWORK_ERR_NOT_READY);
}

/* A boot on DHCP: GET, the lease, and the two ways back to a static address. */

static void the_state_follows_the_lease(void)
{
    crux_network_state_t state;
    crux_network_lease_t lease;

    config_fault_reset();
    store_dhcp(true);
    net_start_on_store();
    client_searches();
    state = state_now();
    CHECK(state.dhcp && state.saved_dhcp && !state.has_saved && !state.has_running);
    CHECK(state.source == CRUX_NETWORK_SOURCE_SAVED && !state.reboot_required);
    CHECK(state.lease.state == CRUX_NETWORK_LEASE_SEARCHING);

    client_holds(3600u);
    state = state_now();
    CHECK(state.has_running && net_same(&state.running, &leased) && !state.reboot_required);
    CHECK(state.lease.state == CRUX_NETWORK_LEASE_HELD && state.lease.remaining_s == 3600u);
    crux_network_settings_lease(&lease);
    CHECK(lease.state == CRUX_NETWORK_LEASE_HELD && lease.remaining_s == 3600u);
    CHECK(net_same(&lease.values, &leased));
}

static void a_static_address_replaces_dhcp_at_the_next_boot(void)
{
    crux_network_state_t state;
    crux_network_settings_t values = {0};

    config_fault_reset();
    store_dhcp(true);
    net_start_on_store();
    /* No lease, so nobody can use the address: the restart is needed all the same. */
    client_searches();
    CHECK(crux_network_settings_request(s_writer, &net_set_a, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    state = state_now();
    CHECK(state.dhcp && !state.saved_dhcp && state.has_saved && state.reboot_required);
    CHECK(net_same(&state.saved, &net_set_a));

    /* The same address as the lease is still another mode. */
    client_holds(60u);
    CHECK(crux_network_settings_request(s_writer, &leased, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    CHECK(state_now().reboot_required);
    CHECK(net_reboot_decision(&values) == CRUX_NETWORK_BOOT_SAVED && net_same(&values, &leased));
}

static void recover_brings_the_default_address_back(void)
{
    crux_network_state_t state;
    crux_network_boot_report_t report;

    config_fault_reset();
    store_dhcp(true);
    net_start_on_store();
    client_searches();
    CHECK(crux_network_settings_recover(s_writer) == CRUX_NETWORK_OK);
    state = state_now();
    CHECK(state.dhcp && !state.saved_dhcp && !state.has_saved && state.reboot_required);
    CHECK(net_reboot_decision(NULL) == CRUX_NETWORK_BOOT_DISABLED);
    report = boot_on_store(0u);
    CHECK(report.reason == CRUX_NETWORK_BOOT_DISABLED && net_same(&report.values, &net_defaults));
}

/* A refused client: the default address runs, and the saved choice stays for the next boot. */
static void a_refused_client_keeps_the_choice(void)
{
    crux_network_state_t state;

    config_fault_reset();
    store_dhcp(true);
    client_refuses = true;
    net_start_on_store();
    state = state_now();
    CHECK(!state.dhcp && state.saved_dhcp && state.reboot_required);
    CHECK(state.source == CRUX_NETWORK_SOURCE_DEFAULT && net_same(&state.running, &net_defaults));
}

/* Power cuts and failed writes. A save makes six writes, and the check key is the fifth. */
#define SAVE_WRITES 6u

static void in_child(void (*body)(size_t, bool, bool), size_t cut, bool lands, bool to_dhcp)
{
    int status = 0;
    pid_t child;

    fflush(NULL);
    child = fork();
    if (child == 0) {
        access_test_failures = 0;
        body(cut, lands, to_dhcp);
        fflush(NULL);
        crux_test_child_exit(access_test_failures == 0 ? 0 : 1);
    }
    waitpid(child, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("  failed: cut %zu lands %d to dhcp %d\n", cut, lands, to_dhcp);
        CHECK(false);
    }
}

static crux_network_result_t change(bool to_dhcp)
{
    return to_dhcp ? crux_network_settings_request_dhcp(s_both)
                   : crux_network_settings_request(s_both, &net_set_b, NULL);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the signature of in_child()
static void a_cut_save(size_t cut, bool lands, bool to_dhcp)
{
    const size_t stored = cut + ((lands && cut < SAVE_WRITES) ? 1u : 0u);
    const crux_network_boot_reason_t old_reason =
        to_dhcp ? CRUX_NETWORK_BOOT_SAVED : CRUX_NETWORK_BOOT_SAVED_DHCP;
    const crux_network_boot_reason_t new_reason =
        to_dhcp ? CRUX_NETWORK_BOOT_SAVED_DHCP : CRUX_NETWORK_BOOT_SAVED;
    crux_network_settings_t values = {0};
    crux_network_boot_reason_t reason;

    config_fault_reset();
    if (to_dhcp) {
        net_store_set(&net_set_a, true);
    } else {
        store_dhcp(true);
    }
    net_start_on_store();
    net_power_cut_after(cut, lands);
    CHECK(change(to_dhcp) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    reason = net_reboot_decision(&values);
    if (stored == 0u) {
        CHECK(reason == old_reason && (!to_dhcp || net_same(&values, &net_set_a)));
    } else if (stored >= SAVE_WRITES - 1u) {
        CHECK(reason == new_reason && (to_dhcp || net_same(&values, &net_set_b)));
    } else {
        CHECK(reason == CRUX_NETWORK_BOOT_VALUES_INVALID ||
              reason == CRUX_NETWORK_BOOT_CHECK_MISMATCH);
    }
}

static void a_power_cut_leaves_the_old_choice_the_new_one_or_the_default(void)
{
    for (size_t cut = 0; cut <= SAVE_WRITES; ++cut) {
        for (unsigned kind = 0; kind < 4u; ++kind) {
            in_child(a_cut_save, cut, (kind & 1u) != 0u, (kind & 2u) != 0u);
        }
    }
}

static size_t writes_seen, faulty_write;

static void one_write_fails(void *context)
{
    (void)context;
    config_fault_write((config_fault_write_options_t){
        writes_seen == faulty_write ? CRUX_CONFIG_ERR_IO : CRUX_CONFIG_OK, false});
    ++writes_seen;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the signature of in_child()
static void a_failed_save(size_t failing, bool unused, bool to_dhcp)
{
    crux_network_state_t state;
    crux_network_boot_reason_t reason;

    (void)unused;
    config_fault_reset();
    if (to_dhcp) {
        net_store_set(&net_set_a, true);
    } else {
        store_dhcp(true);
    }
    net_start_on_store();
    faulty_write = failing;
    config_fault_write_hook(one_write_fails, NULL);
    CHECK(change(to_dhcp) == CRUX_NETWORK_OK);
    CHECK(crux_network_settings_work_once());
    state = state_now();
    CHECK(state.save == CRUX_NETWORK_SAVE_FAILED && !state.has_saved && !state.saved_dhcp);
    CHECK(net_events_of(CRUX_NETWORK_SETTINGS_EVENT_SAVE_FAILED) == 1u);
    reason = net_reboot_decision(NULL);
    if (failing != 0u) {
        CHECK(reason != CRUX_NETWORK_BOOT_SAVED && reason != CRUX_NETWORK_BOOT_SAVED_DHCP);
    }
}

static void a_choice_that_failed_never_boots(void)
{
    for (size_t failing = 0; failing < SAVE_WRITES; ++failing) {
        in_child(a_failed_save, failing, false, false);
        in_child(a_failed_save, failing, false, true);
    }
}

int main(void)
{
    net_run_case("nothing saved is static", nothing_saved_is_static);
    net_run_case("a static set that was saved before still applies",
                 a_static_set_that_was_saved_before_still_applies);
    net_run_case("saved DHCP starts the client and applies no address",
                 saved_dhcp_starts_the_client_and_applies_no_address);
    net_run_case("a client that does not start leaves the default address",
                 a_client_that_does_not_start_leaves_the_default_address);
    net_run_case("only the whole choice is DHCP", only_the_whole_choice_is_dhcp);
    net_run_case("a request is saved and nothing applies now",
                 a_request_is_saved_and_nothing_applies_now);
    net_run_case("a request needs the permission", a_request_needs_the_permission);
    net_run_case("a request before the start is not ready",
                 a_request_before_the_start_is_not_ready);
    net_run_case("the state follows the lease", the_state_follows_the_lease);
    net_run_case("a static address replaces DHCP at the next boot",
                 a_static_address_replaces_dhcp_at_the_next_boot);
    net_run_case("recover brings the default address back",
                 recover_brings_the_default_address_back);
    net_run_case("a refused client keeps the choice", a_refused_client_keeps_the_choice);
    net_run_case("a power cut leaves the old choice, the new one or the default",
                 a_power_cut_leaves_the_old_choice_the_new_one_or_the_default);
    net_run_case("a choice that failed never boots", a_choice_that_failed_never_boots);
    return net_finish("network_settings_dhcp");
}
