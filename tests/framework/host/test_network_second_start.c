/* SPDX-License-Identifier: Apache-2.0 */

/* The framework's part of the second network interface (framework/src/network_second_start.h), and
 * what the table and the listener of network_settings_start.h do in an image that has it. The
 * address rules are Crux's own; the service, Logging, the interfaces and the filter are fakes. The
 * file is built three times: without and with management on the second interface, and in an image
 * without DHCP. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "network_second_start.h"
#include "network_settings_start.h"

#include <crux/logging.h>
#include <crux/network_settings_apply_port.h>
#include <crux/network_settings_dhcp_port.h>
#include <crux/network_settings_second.h>
#include <crux/network_settings_second_port.h>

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
    crux_network_result_t boot_result;
    crux_network_boot_report_t report;
    crux_network_settings_t defaults; /* what the last boot call was given */
    int boots;
    int filters;       /* calls of the filter */
    int filters_first; /* the calls that came before the interface could get an address */
    int applies;
    int first_applies; /* of the first interface, past the service */
    crux_network_settings_t first;
    bool refuses;
    crux_network_refused_t refused;
    uint64_t checked_at;
    int lease_checks;
    crux_network_lease_t lease;
    crux_log_level_t level;
    int lines;
    char line[CRUX_LOG_TEXT_MAX + 1];
} fake;

crux_network_result_t crux_network_settings_boot(const crux_network_settings_config_t *config,
                                                 crux_network_boot_report_t *report)
{
    *report = (crux_network_boot_report_t){.source = CRUX_NETWORK_SOURCE_DEFAULT,
                                           .reason = CRUX_NETWORK_BOOT_NOT_STORED,
                                           .applied = true,
                                           .values = config->defaults};
    return CRUX_NETWORK_OK;
}

static const crux_config_service_entry_t first_entries[CRUX_NETWORK_SETTINGS_ENTRY_COUNT] = {
    {.read_permission = "a"}, {.read_permission = "b"}, {.read_permission = "c"},
    {.read_permission = "d"}, {.read_permission = "e"},
};
static const crux_config_service_entry_t second_entry = {.read_permission = "f"};

const crux_config_service_entry_t *crux_network_settings_entries(size_t *count)
{
    *count = CRUX_NETWORK_SETTINGS_ENTRY_COUNT;
    return first_entries;
}

const crux_config_service_entry_t *crux_network_second_entries(size_t *count)
{
    *count = CRUX_NETWORK_SECOND_ENTRY_COUNT;
    return &second_entry;
}

crux_network_result_t crux_network_settings_start(void)
{
    return CRUX_NETWORK_OK;
}

crux_network_result_t crux_network_settings_start_worker(void)
{
    return CRUX_NETWORK_OK;
}

bool crux_network_settings_save_pending(void)
{
    return false;
}

void crux_network_settings_lease(crux_network_lease_t *lease)
{
    memset(lease, 0, sizeof *lease);
}

void crux_network_settings_port_dhcp_stop(void)
{
}

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    fake.first_applies++;
    fake.first = *settings;
    CHECK(fake.applies == 0); /* the first interface comes first */
    return true;
}

crux_network_result_t crux_network_second_boot(const crux_network_settings_config_t *config,
                                               crux_network_boot_report_t *report)
{
    fake.boots++;
    fake.filters_first += fake.filters > 0;
    fake.defaults = config->defaults;
    *report = fake.report;
    return fake.boot_result;
}

bool crux_network_second_port_apply(const crux_network_settings_t *settings)
{
    fake.applies++;
    fake.filters_first += fake.filters > 0;
    fake.defaults = *settings;
    return !fake.refuses;
}

crux_network_refused_t crux_network_second_check_leases(uint64_t now_ms)
{
    const crux_network_refused_t refused = fake.refused;

    fake.lease_checks++;
    fake.checked_at = now_ms;
    fake.refused = CRUX_NETWORK_REFUSED_NONE;
    return refused;
}

void crux_network_second_lease(crux_network_lease_t *lease)
{
    *lease = fake.lease;
}

void crux_network_second_refuse_tcp(const uint16_t *ports, size_t count)
{
    CHECK(count == 2u && ports[0] == 443u && ports[1] == 22u);
    fake.filters++;
}

crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    CHECK(strlen(tag) <= CRUX_LOG_TAG_MAX && strlen(text) <= CRUX_LOG_TEXT_MAX);
    fake.level = level;
    fake.lines++;
    (void)snprintf(fake.line, sizeof fake.line, "%s", text);
    return CRUX_OK;
}

static const network_defaults_t first_defaults = {"192.0.2.1", "255.255.255.0", ""};
static const network_defaults_t defaults = {"198.18.0.1", "255.255.255.0", ""};

static bool logged(const char *part)
{
    return strstr(fake.line, part) != NULL;
}

/* A boot of the second interface with this result, after the first one's. */
static void boot(crux_network_boot_reason_t reason, bool applied, uint32_t address)
{
    crux_framework_network_boot(&first_defaults);
    memset(&fake, 0, sizeof fake);
    fake.report.reason = reason;
    fake.report.applied = applied;
    fake.report.values.address = address;
    fake.report.values.prefix_length = 24u;
    crux_framework_port2_boot(&defaults);
    CHECK(fake.boots == 1 && fake.lines == 1 && logged("port 2"));
}

/* One look of the supervisor; gives the lines that it logged. */
static int follow(uint64_t now_ms)
{
    const int before = fake.lines;

    crux_framework_port2_follow(now_ms);
    return fake.lines - before;
}

/* --- the tests --- */

static void test_before_its_boot_there_is_nothing_to_follow(void)
{
    CHECK(follow(1u) == 0 && fake.lease_checks == 0);
}

static void test_the_boot_gets_the_defaults_and_its_result_is_logged(void)
{
    boot(CRUX_NETWORK_BOOT_NOT_STORED, true, 0xC6120001u);
    CHECK(fake.defaults.address == 0xC6120001u && fake.defaults.prefix_length == 24u);
    CHECK(!fake.defaults.has_gateway);
    CHECK(fake.level == CRUX_LOG_INFO && logged("default address 198.18.0.1/24 applied"));

    boot(CRUX_NETWORK_BOOT_SAVED, true, 0xC6120514u);
    CHECK(fake.level == CRUX_LOG_INFO && logged("saved address 198.18.5.20/24 applied"));

    boot(CRUX_NETWORK_BOOT_VALUES_INVALID, true, 0xC6120001u);
    CHECK(fake.level == CRUX_LOG_WARN && logged("default address 198.18.0.1/24 applied"));
    CHECK(logged("not usable") && logged("network set port2"));

    boot(CRUX_NETWORK_BOOT_OVERLAP, true, 0xC6120001u);
    CHECK(fake.level == CRUX_LOG_WARN && logged("in the network of the other port"));

    boot(CRUX_NETWORK_BOOT_OVERLAP, false, 0u);
    CHECK(fake.level == CRUX_LOG_ERROR && logged("no address applied"));
    CHECK(logged("in the network of the other port"));

    boot(CRUX_NETWORK_BOOT_APPLY_FAILED, false, 0u);
    CHECK(fake.level == CRUX_LOG_ERROR && logged("no address applied"));
}

static void test_a_refused_boot_call_says_so(void)
{
    memset(&fake, 0, sizeof fake);
    fake.boot_result = CRUX_NETWORK_ERR_INVALID_ARGUMENT;
    crux_framework_port2_boot(&defaults);
    CHECK(fake.level == CRUX_LOG_ERROR && logged("port 2") && logged("no usable default"));
    CHECK(follow(1u) == 0 && fake.lease_checks == 0);

    const network_defaults_t broken = {"198.18.0.1", "255.0.255.0", ""};

    memset(&fake, 0, sizeof fake);
    crux_framework_port2_boot(&broken);
    CHECK(fake.boots == 0 && fake.level == CRUX_LOG_ERROR && logged("no usable default"));
}

static void test_it_never_changes_the_health_of_the_network(void)
{
    boot(CRUX_NETWORK_BOOT_APPLY_FAILED, false, 0u);
    CHECK(crux_framework_network_health(SERVICE_HEALTHY) == SERVICE_HEALTHY);
}

static void test_without_storage_the_default_address_applies(void)
{
    memset(&fake, 0, sizeof fake);
    crux_framework_port2_boot_default(&defaults);
    CHECK(fake.boots == 0 && fake.applies == 1 && fake.defaults.address == 0xC6120001u);
    CHECK(fake.level == CRUX_LOG_WARN && logged("port 2: default address 198.18.0.1/24 applied"));

    memset(&fake, 0, sizeof fake);
    fake.refuses = true;
    crux_framework_port2_boot_default(&defaults);
    CHECK(fake.level == CRUX_LOG_ERROR && logged("port 2: no address applied"));
}

/* The apply port makes the gateway of the first interface the way out, so the first one's settings
 * go through it also when Zephyr has set the same address already. */
static void test_without_storage_the_first_interface_gets_its_gateway_again(void)
{
    static const network_defaults_t with_gateway = {"192.0.2.1", "255.255.255.0", "192.0.2.254"};

    memset(&fake, 0, sizeof fake);
    crux_framework_network_boot_default(&with_gateway);
    crux_framework_port2_boot_default(&defaults);
    CHECK(fake.first_applies == 1 && fake.applies == 1);
    CHECK(fake.first.address == 0xC0000201u && fake.first.prefix_length == 24u);
    CHECK(fake.first.has_gateway && fake.first.gateway == 0xC00002FEu);
}

static void test_each_change_of_its_lease_is_logged_once(void)
{
    boot(CRUX_NETWORK_BOOT_SAVED_DHCP, true, 0u);
    CHECK(fake.level == CRUX_LOG_INFO && logged("DHCP started"));
    fake.lease.state = CRUX_NETWORK_LEASE_SEARCHING;
    CHECK(follow(5u) == 0 && fake.lease_checks == 1 && fake.checked_at == 5u);

    fake.lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_HELD,
                                        .remaining_s = 3600u,
                                        .values = {.address = 0xCB007132u, .prefix_length = 24u}};
    CHECK(follow(6u) == 1);
    CHECK(fake.level == CRUX_LOG_INFO && logged("port 2: address 203.0.113.50/24 from DHCP"));
    CHECK(follow(7u) == 0);

    fake.lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_LINK_DOWN};
    CHECK(follow(8u) == 1);
    CHECK(fake.level == CRUX_LOG_WARN && logged("port 2: no address: the link is down"));
    CHECK(follow(9u) == 0);
}

static void test_a_refused_lease_is_logged_once_for_its_port(void)
{
    boot(CRUX_NETWORK_BOOT_SAVED_DHCP, true, 0u);
    fake.refused = CRUX_NETWORK_REFUSED_SECOND;
    fake.lease.state = CRUX_NETWORK_LEASE_REFUSED;
    CHECK(follow(1u) == 1);
    CHECK(fake.level == CRUX_LOG_WARN && logged("port 2: DHCP lease refused"));
    CHECK(logged("the network of the other port") && logged("netmask") && logged("5 minutes"));
    CHECK(follow(2u) == 0);

    fake.refused = CRUX_NETWORK_REFUSED_FIRST;
    CHECK(follow(3u) == 1);
    CHECK(fake.level == CRUX_LOG_WARN && logged("DHCP lease refused"));
    CHECK(logged("the network of port 2") && logged("netmask") && logged("5 minutes"));
    CHECK(strncmp(fake.line, "port 2", 6u) != 0);

    /* One that was logged as held is only refused, not refused and ended. */
    fake.lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_HELD,
                                        .values = {.address = 0xCB007132u, .prefix_length = 24u}};
    CHECK(follow(4u) == 1);
    fake.refused = CRUX_NETWORK_REFUSED_SECOND;
    fake.lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_REFUSED};
    CHECK(follow(5u) == 1);
    CHECK(logged("refused"));
}

static void test_the_table_holds_the_entry_of_both(void)
{
    static const crux_config_service_entry_t application[CRUX_CONFIG_SERVICE_MAX] = {
        {.read_permission = "x"}};
    const crux_config_service_entry_t *table = NULL;
    size_t count = 0u;

    CHECK(crux_framework_network_table(application, 1u, &table, &count) && count == 7u);
    CHECK(strcmp(table[0].read_permission, "x") == 0);
    CHECK(strcmp(table[1].read_permission, "a") == 0 && strcmp(table[5].read_permission, "e") == 0);
    CHECK(strcmp(table[6].read_permission, "f") == 0);
    CHECK(NETWORK_SETTINGS_TABLE_ROOM == 26u);
    CHECK(crux_framework_network_table(application, 26u, &table, &count) && count == 32u);
    CHECK(!crux_framework_network_table(application, 27u, &table, &count));
}

static void test_who_reaches_the_management_ports(void)
{
    boot(CRUX_NETWORK_BOOT_NOT_STORED, true, 0xC6120001u);
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT
    CHECK(fake.filters == 0);
    CHECK(strcmp(crux_framework_network_listen_address(), "0.0.0.0") == 0);
#else
    /* The filter comes first: SSH, and HTTPS with DHCP, listen on every address. */
    CHECK(fake.filters == 1 && fake.filters_first == 1);
    CHECK(strcmp(crux_framework_network_listen_address(), "192.0.2.1") == 0);
    memset(&fake, 0, sizeof fake);
    crux_framework_port2_boot_default(&defaults);
    CHECK(fake.filters == 1 && fake.filters_first == 1);
#endif
}

int main(void)
{
    test_before_its_boot_there_is_nothing_to_follow();
    test_the_boot_gets_the_defaults_and_its_result_is_logged();
    test_a_refused_boot_call_says_so();
    test_it_never_changes_the_health_of_the_network();
    test_without_storage_the_default_address_applies();
    test_without_storage_the_first_interface_gets_its_gateway_again();
    test_each_change_of_its_lease_is_logged_once();
    test_a_refused_lease_is_logged_once_for_its_port();
    test_the_table_holds_the_entry_of_both();
    test_who_reaches_the_management_ports();
    printf("network_second_start: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
