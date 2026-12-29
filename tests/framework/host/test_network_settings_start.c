/* SPDX-License-Identifier: Apache-2.0 */

/* The framework's part of the network settings (framework/src/network_settings_start.h): the
 * defaults of the build, the state after each result of the boot, the configuration table, the
 * permissions, the start of the service and the wait before a restart. The address rules are Crux's
 * own (components/network_settings/src/network_settings_check.c); the service, Logging and the
 * interface behind it are fakes. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "network_settings_start.h"

#include <crux/logging.h>
#include <crux/network_settings_apply_port.h>
#include <crux/network_settings_dhcp_port.h>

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

/* --- the fake service --- */

static struct {
    crux_network_result_t boot_result;
    crux_network_boot_report_t report;
    crux_network_settings_t defaults; /* what the last boot call was given */
    int boots;
    crux_network_result_t start_result;
    crux_network_result_t worker_result;
    int workers;
    bool pending;
    crux_network_lease_t lease;
    int lease_reads;
    int stops;   /* of the DHCP client alone */
    int applies; /* past the service, with the settings below */
    bool refuses;
    crux_network_settings_t applied;
    crux_log_level_t level;
    int lines;
    char line[CRUX_LOG_TEXT_MAX + 1];
} fake;

crux_network_result_t crux_network_settings_boot(const crux_network_settings_config_t *config,
                                                 crux_network_boot_report_t *report)
{
    fake.boots++;
    fake.defaults = config->defaults;
    if (!crux_network_settings_validate(&config->defaults, NULL)) {
        return CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    }
    *report = fake.report;
    return fake.boot_result;
}

static const crux_config_service_entry_t service_entries[CRUX_NETWORK_SETTINGS_ENTRY_COUNT] = {
    {.read_permission = "a"}, {.read_permission = "b"}, {.read_permission = "c"},
    {.read_permission = "d"}, {.read_permission = "e"},
};

const crux_config_service_entry_t *crux_network_settings_entries(size_t *count)
{
    *count = CRUX_NETWORK_SETTINGS_ENTRY_COUNT;
    return service_entries;
}

crux_network_result_t crux_network_settings_start(void)
{
    return fake.start_result;
}

crux_network_result_t crux_network_settings_start_worker(void)
{
    fake.workers++;
    return fake.worker_result;
}

bool crux_network_settings_save_pending(void)
{
    return fake.pending;
}

void crux_network_settings_lease(crux_network_lease_t *lease)
{
    fake.lease_reads++;
    *lease = fake.lease;
}

void crux_network_settings_port_dhcp_stop(void)
{
    fake.stops++;
}

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    fake.applies++;
    fake.applied = *settings;
    return !fake.refuses;
}

crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    CHECK(strlen(tag) <= CRUX_LOG_TAG_MAX && strlen(text) <= CRUX_LOG_TEXT_MAX);
    fake.level = level;
    fake.lines++;
    (void)snprintf(fake.line, sizeof fake.line, "%s", text);
    return CRUX_OK;
}

static const network_defaults_t defaults = {"192.0.2.1", "255.255.255.0", "192.0.2.254"};

static void boot(crux_network_boot_reason_t reason, bool applied, const char *address)
{
    memset(&fake, 0, sizeof fake);
    fake.report.source =
        reason == CRUX_NETWORK_BOOT_SAVED ? CRUX_NETWORK_SOURCE_SAVED : CRUX_NETWORK_SOURCE_DEFAULT;
    fake.report.reason = reason;
    fake.report.applied = applied;
    CHECK(crux_network_settings_parse_ipv4(address, strlen(address), &fake.report.values.address));
    fake.report.values.prefix_length = 24u;
    crux_framework_network_boot(&defaults);
    CHECK(fake.boots == 1 && fake.lines == 1);
}

static bool logged(const char *part)
{
    return strstr(fake.line, part) != NULL;
}

/* --- the tests --- */

static void test_the_defaults_come_from_the_texts_of_the_build(void)
{
    crux_network_settings_t settings;

    CHECK(crux_framework_network_defaults(&defaults, &settings));
    CHECK(settings.address == 0xC0000201u && settings.prefix_length == 24u);
    CHECK(settings.has_gateway && settings.gateway == 0xC00002FEu);

    static const struct {
        const char *netmask;
        uint32_t prefix_length;
    } masks[] = {{"255.255.255.252", 30u},
                 {"255.255.254.0", 23u},
                 {"128.0.0.0", 1u},
                 {"255.255.255.255", 32u},
                 {"0.0.0.0", 0u}};

    for (size_t index = 0u; index < sizeof masks / sizeof masks[0]; index++) {
        const network_defaults_t texts = {"192.0.2.1", masks[index].netmask, ""};

        CHECK(crux_framework_network_defaults(&texts, &settings));
        CHECK(settings.prefix_length == masks[index].prefix_length);
        CHECK(!settings.has_gateway && settings.gateway == 0u);
    }
}

static void test_a_text_that_is_no_address_or_mask_is_refused(void)
{
    static const network_defaults_t wrong[] = {
        {"", "255.255.255.0", ""},
        {"192.0.2.300", "255.255.255.0", ""},
        {"192.0.2.1", "", ""},
        {"192.0.2.1", "255.0.255.0", ""},
        {"192.0.2.1", "0.255.255.255", ""},
        {"192.0.2.1", "255.255.255.0", "router"},
    };
    crux_network_settings_t settings;

    for (size_t index = 0u; index < sizeof wrong / sizeof wrong[0]; index++) {
        CHECK(!crux_framework_network_defaults(&wrong[index], &settings));
        /* The boot then applies nothing and says so: the device keeps what the interface has. */
        memset(&fake, 0, sizeof fake);
        crux_framework_network_boot(&wrong[index]);
        CHECK(fake.boots == 0 && fake.lines == 1 && fake.level == CRUX_LOG_ERROR);
        CHECK(logged("CONFIG_NET_CONFIG_MY_IPV4"));
        CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
        CHECK(crux_framework_network_listen_address() == NULL);
        /* Zephyr may have started the client before main(), and no lease may take over either. */
        CHECK(fake.stops == 1 && fake.applies == 0);
    }
    /* Read as addresses, and refused by the service's own rules. */
    const network_defaults_t loopback = {"127.0.0.1", "255.0.0.0", ""};

    memset(&fake, 0, sizeof fake);
    crux_framework_network_boot(&loopback);
    CHECK(fake.boots == 1 && fake.level == CRUX_LOG_ERROR && logged("CONFIG_NET_CONFIG_MY_IPV4"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
    CHECK(crux_framework_network_listen_address() == NULL);
    CHECK(fake.stops == 1 && fake.applies == 0);
}

/* After a failed core part the service is not asked, because nothing can be read. */
static void test_without_storage_the_default_address_ends_the_client(void)
{
    memset(&fake, 0, sizeof fake);
    crux_framework_network_boot_default(&defaults);
    CHECK(fake.boots == 0 && fake.applies == 1);
    CHECK(fake.applied.address == 0xC0000201u && fake.applied.prefix_length == 24u);
    CHECK(fake.applied.has_gateway && fake.applied.gateway == 0xC00002FEu);
    CHECK(fake.lines == 1 && fake.level == CRUX_LOG_WARN);
    CHECK(logged("default address 192.0.2.1/24 applied: no saved settings could be read"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);

    memset(&fake, 0, sizeof fake);
    fake.refuses = true;
    crux_framework_network_boot_default(&defaults);
    CHECK(fake.applies == 1 && fake.lines == 1 && fake.level == CRUX_LOG_ERROR);
    CHECK(logged("no address applied"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
}

static void test_without_storage_and_without_a_usable_default_the_client_still_ends(void)
{
    static const network_defaults_t wrong[] = {{"192.0.2.1", "255.0.255.0", ""},
                                               {"127.0.0.1", "255.0.0.0", ""}};

    for (size_t index = 0u; index < sizeof wrong / sizeof wrong[0]; index++) {
        memset(&fake, 0, sizeof fake);
        crux_framework_network_boot_default(&wrong[index]);
        CHECK(fake.stops == 1 && fake.applies == 0 && fake.boots == 0);
        CHECK(fake.lines == 1 && fake.level == CRUX_LOG_ERROR);
        CHECK(logged("CONFIG_NET_CONFIG_MY_IPV4"));
        CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
    }
}

static void test_the_address_that_was_asked_for_is_healthy(void)
{
    boot(CRUX_NETWORK_BOOT_SAVED, true, "192.0.2.77");
    CHECK(fake.defaults.address == 0xC0000201u);
    CHECK(fake.level == CRUX_LOG_INFO && logged("saved address 192.0.2.77/24"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
    CHECK(strcmp(crux_framework_network_listen_address(), "192.0.2.77") == 0);

    boot(CRUX_NETWORK_BOOT_NOT_STORED, true, "192.0.2.1");
    CHECK(fake.level == CRUX_LOG_INFO && logged("default address 192.0.2.1/24"));
    CHECK(logged("nothing saved"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
    CHECK(strcmp(crux_framework_network_listen_address(), "192.0.2.1") == 0);

    /* An operator asked for the default with network recover. */
    boot(CRUX_NETWORK_BOOT_DISABLED, true, "192.0.2.1");
    CHECK(fake.level == CRUX_LOG_INFO && logged("network recover"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
}

static void test_saved_settings_that_cannot_be_used_leave_the_default_and_a_way_back(void)
{
    static const struct {
        crux_network_boot_reason_t reason;
        const char *word;
    } fallbacks[] = {
        {CRUX_NETWORK_BOOT_NOT_SUPPORTED, "no storage"},
        {CRUX_NETWORK_BOOT_STORE_ERROR, "not readable"},
        {CRUX_NETWORK_BOOT_RECORD_INVALID, "damaged"},
        {CRUX_NETWORK_BOOT_INCOMPLETE, "incomplete"},
        {CRUX_NETWORK_BOOT_VALUES_INVALID, "not usable"},
        {CRUX_NETWORK_BOOT_CHECK_MISMATCH, "mixed"},
        {CRUX_NETWORK_BOOT_APPLY_FAILED, "refused by the interface"},
    };

    for (size_t index = 0u; index < sizeof fallbacks / sizeof fallbacks[0]; index++) {
        boot(fallbacks[index].reason, true, "192.0.2.1");
        CHECK(fake.level == CRUX_LOG_WARN && logged(fallbacks[index].word));
        CHECK(logged("default address 192.0.2.1/24") && logged("network set"));
        CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
        /* The listener follows the address that runs, not the saved one. */
        CHECK(strcmp(crux_framework_network_listen_address(), "192.0.2.1") == 0);
    }
}

static void test_an_interface_that_takes_no_address_is_a_failure(void)
{
    /* Whatever was saved: without a default interface the port refuses the defaults too. */
    boot(CRUX_NETWORK_BOOT_NOT_STORED, false, "192.0.2.1");
    CHECK(fake.level == CRUX_LOG_ERROR && logged("no address applied"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
    CHECK(crux_framework_network_listen_address() == NULL);
    boot(CRUX_NETWORK_BOOT_APPLY_FAILED, false, "192.0.2.1");
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
}

/* The network's health is the worse of the interface's own (Crux NetIf) and the settings'. */
static void test_the_health_is_the_worse_of_the_interface_and_the_settings(void)
{
    boot(CRUX_NETWORK_BOOT_SAVED, true, "192.0.2.77");
    CHECK(crux_framework_network_health(SERVICE_DEGRADED) == SERVICE_DEGRADED); /* no link */
    CHECK(crux_framework_network_health(SERVICE_FAILED) == SERVICE_FAILED);
    CHECK(crux_framework_network_health(SERVICE_ABSENT) == SERVICE_HEALTHY); /* without NetIf */
    boot(CRUX_NETWORK_BOOT_RECORD_INVALID, true, "192.0.2.1");
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
    CHECK(crux_framework_network_health(SERVICE_FAILED) == SERVICE_FAILED);
}

/* A core part that failed: the boot call never ran, so the settings say nothing. */
static void test_before_the_boot_call_the_interface_alone_decides(void)
{
    CHECK(crux_framework_network_health(SERVICE_DEGRADED) == SERVICE_DEGRADED);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
    CHECK(crux_framework_network_listen_address() == NULL);
    CHECK(!crux_framework_network_save_pending(NULL));
}

static void test_the_table_holds_the_applications_entries_and_then_the_five(void)
{
    static const crux_config_service_entry_t application[CRUX_CONFIG_SERVICE_MAX] = {
        {.read_permission = "x"}, {.read_permission = "y"}};
    const crux_config_service_entry_t *table = NULL;
    size_t count = 0u;

    CHECK(crux_framework_network_table(application, 2u, &table, &count) && count == 7u);
    CHECK(strcmp(table[0].read_permission, "x") == 0 && strcmp(table[1].read_permission, "y") == 0);
    // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison): the entries are copied byte by byte
    CHECK(memcmp(&table[2], service_entries, sizeof service_entries) == 0);
    CHECK(crux_framework_network_table(NULL, 0u, &table, &count) && count == 5u);
    // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison): the entries are copied byte by byte
    CHECK(memcmp(table, service_entries, sizeof service_entries) == 0);

    CHECK(NETWORK_SETTINGS_TABLE_ROOM == 27u);
    CHECK(crux_framework_network_table(application, 27u, &table, &count) && count == 32u);
    CHECK(!crux_framework_network_table(application, 28u, &table, &count));
}

static void test_the_roles_get_the_two_permissions_and_never_the_private_one(void)
{
    const management_policy_t *policy = crux_framework_mgmt_policy_get();
    const char *added[NETWORK_SETTINGS_GRANTS];
    const char *list[16];

    for (size_t index = 0u; index < policy->role_count; index++) {
        const management_role_t *role = &policy->roles[index];
        const bool administrator = strcmp(role->name, MANAGEMENT_ROLE_ADMINISTRATOR) == 0;
        size_t count = 0u;
        bool reads = false;
        bool writes = false;

        CHECK(crux_framework_mgmt_role_with(
            role, added,
            crux_framework_mgmt_grants_for(role, crux_framework_network_grants,
                                           NETWORK_SETTINGS_GRANTS, added),
            list, 16u, &count));
        for (size_t entry = 0u; entry < count; entry++) {
            CHECK(strcmp(list[entry], CRUX_NETWORK_SETTINGS_PERMISSION_PRIVATE) != 0);
            reads = reads || strcmp(list[entry], CRUX_NETWORK_SETTINGS_PERMISSION_READ) == 0;
            writes = writes || strcmp(list[entry], CRUX_NETWORK_SETTINGS_PERMISSION_WRITE) == 0;
        }
        CHECK(reads);
        CHECK(writes == administrator);
    }
}

static void test_the_service_starts_and_a_restart_waits_for_its_save(void)
{
    boot(CRUX_NETWORK_BOOT_SAVED, true, "192.0.2.77");
    fake.pending = true;
    CHECK(!crux_framework_network_save_pending(NULL)); /* no worker yet: nothing to wait for */
    CHECK(crux_framework_network_start());
    CHECK(fake.workers == 1);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
    CHECK(crux_framework_network_save_pending(NULL));
    fake.pending = false;
    CHECK(!crux_framework_network_save_pending(NULL));
}

static void test_a_service_that_does_not_start_degrades_and_never_blocks_a_restart(void)
{
    for (int part = 0; part < 2; part++) {
        boot(CRUX_NETWORK_BOOT_SAVED, true, "192.0.2.77");
        fake.start_result = part == 0 ? CRUX_NETWORK_ERR_NOT_READY : CRUX_NETWORK_OK;
        fake.worker_result = CRUX_NETWORK_ERR_NOT_READY;
        fake.pending = true;
        CHECK(!crux_framework_network_start());
        CHECK(fake.workers == part);
        CHECK(fake.level == CRUX_LOG_ERROR && logged("not started"));
        CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
        CHECK(!crux_framework_network_save_pending(NULL));
    }
    /* A failure stays a failure. */
    boot(CRUX_NETWORK_BOOT_NOT_STORED, false, "192.0.2.1");
    fake.start_result = CRUX_NETWORK_ERR_NOT_READY;
    CHECK(!crux_framework_network_start());
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_FAILED);
}

/* --- DHCP --- */

static void boot_dhcp(void)
{
    memset(&fake, 0, sizeof fake);
    fake.report.source = CRUX_NETWORK_SOURCE_SAVED;
    fake.report.reason = CRUX_NETWORK_BOOT_SAVED_DHCP;
    fake.report.applied = true;
    fake.lease.state = CRUX_NETWORK_LEASE_SEARCHING;
    crux_framework_network_boot(&defaults);
    CHECK(fake.boots == 1 && fake.lines == 1);
}

/* One look at fake.lease, as the supervisor takes it; gives the lines that it logged. */
static int follow(void)
{
    const int before = fake.lines;

    crux_framework_network_follow_lease();
    return fake.lines - before;
}

static int follow_lease_of(uint32_t address)
{
    fake.lease = (crux_network_lease_t){
        .state = CRUX_NETWORK_LEASE_HELD,
        .remaining_s = 3600u,
        .values = {.address = address, .prefix_length = 24u},
    };
    return follow();
}

static int follow_without_lease(crux_network_lease_state_t state)
{
    fake.lease = (crux_network_lease_t){.state = state};
    return follow();
}

static void test_dhcp_listens_on_every_address_and_has_none_at_first(void)
{
    boot_dhcp();
    CHECK(fake.level == CRUX_LOG_INFO && logged("DHCP") && !logged("0.0.0.0"));
    CHECK(strcmp(crux_framework_network_listen_address(), "0.0.0.0") == 0);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
    CHECK(crux_framework_network_health(SERVICE_ABSENT) == SERVICE_DEGRADED);
    /* Still searching is no news. */
    CHECK(follow_without_lease(CRUX_NETWORK_LEASE_SEARCHING) == 0);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
}

static void test_each_change_of_the_lease_is_logged_once(void)
{
    boot_dhcp();
    CHECK(follow_lease_of(0xCB007132u) == 1);
    CHECK(fake.level == CRUX_LOG_INFO && logged("203.0.113.50/24"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
    CHECK(follow_lease_of(0xCB007132u) == 0);

    CHECK(follow_lease_of(0xCB00714Du) == 1);
    CHECK(fake.level == CRUX_LOG_INFO && logged("203.0.113.77/24"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);

    CHECK(follow_without_lease(CRUX_NETWORK_LEASE_SEARCHING) == 1);
    CHECK(fake.level == CRUX_LOG_WARN && logged("no address"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
    CHECK(follow_without_lease(CRUX_NETWORK_LEASE_SEARCHING) == 0);
    /* The address was gone already. */
    CHECK(follow_without_lease(CRUX_NETWORK_LEASE_LINK_DOWN) == 0);

    CHECK(follow_lease_of(0xCB007132u) == 1);
    CHECK(follow_without_lease(CRUX_NETWORK_LEASE_LINK_DOWN) == 1);
    CHECK(fake.level == CRUX_LOG_WARN && logged("link"));
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
}

static void test_a_lease_does_not_hide_a_service_that_did_not_start(void)
{
    boot_dhcp();
    fake.start_result = CRUX_NETWORK_ERR_NOT_READY;
    CHECK(!crux_framework_network_start());
    CHECK(follow_lease_of(0xCB007132u) == 1);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_DEGRADED);
}

static void test_a_static_address_has_no_lease_to_follow(void)
{
    boot(CRUX_NETWORK_BOOT_SAVED, true, "192.0.2.77");
    CHECK(follow_without_lease(CRUX_NETWORK_LEASE_NONE) == 0);
    CHECK(fake.lease_reads == 0);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
}

int main(void)
{
    test_before_the_boot_call_the_interface_alone_decides();
    test_the_defaults_come_from_the_texts_of_the_build();
    test_a_text_that_is_no_address_or_mask_is_refused();
    test_without_storage_the_default_address_ends_the_client();
    test_without_storage_and_without_a_usable_default_the_client_still_ends();
    test_the_address_that_was_asked_for_is_healthy();
    test_saved_settings_that_cannot_be_used_leave_the_default_and_a_way_back();
    test_an_interface_that_takes_no_address_is_a_failure();
    test_the_health_is_the_worse_of_the_interface_and_the_settings();
    test_the_table_holds_the_applications_entries_and_then_the_five();
    test_the_roles_get_the_two_permissions_and_never_the_private_one();
    test_the_service_starts_and_a_restart_waits_for_its_save();
    test_a_service_that_does_not_start_degrades_and_never_blocks_a_restart();
    test_dhcp_listens_on_every_address_and_has_none_at_first();
    test_each_change_of_the_lease_is_logged_once();
    test_a_lease_does_not_hide_a_service_that_did_not_start();
    test_a_static_address_has_no_lease_to_follow();
    printf("network_settings_start: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
