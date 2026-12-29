/* SPDX-License-Identifier: Apache-2.0 */
/* The network commands in an image that is built with DHCP: `network set dhcp`, and the lines that
 * `network show` adds. cli.c holds everything that both images share. */
#include "../support/child_exit/child_exit.h"
#include "cli_session_test.h"
#include "fault_provider.h"
#include "network_settings_internal.h"
#include "network_settings_port.h"

#include <crux/config_service.h>
#include <crux/network_settings.h>
#include <crux/network_settings_cli.h>
#include <crux/network_settings_dhcp_port.h>

#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

/* The interface: the static address that was applied last, or the address of the lease. */
static bool interface_set;
static crux_network_settings_t interface_values;
static crux_network_lease_t lease_now;

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    interface_values = *settings;
    interface_set = true;
    return true;
}

bool crux_network_settings_port_running(crux_network_settings_t *settings)
{
    if (interface_set) {
        *settings = interface_values;
    }
    return interface_set;
}

bool crux_network_settings_port_dhcp_start(void)
{
    interface_set = false;
    lease_now = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_SEARCHING};
    return true;
}

void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease)
{
    *lease = lease_now;
}

void crux_network_settings_port_event(crux_network_settings_event_t event,
                                      crux_access_session_t session)
{
    (void)event;
    (void)session;
}

/* Boots on what the store holds. */
static void boot_and_start(void)
{
    size_t count = 0;
    size_t commands = 0;
    const crux_config_service_entry_t *entries = crux_network_settings_entries(&count);
    const crux_cli_command_t *table = crux_network_settings_cli_commands(&commands);
    crux_network_settings_config_t config = {{0xC000020Au, 24u, false, 0u}};

    cli_test_begin_table(table, commands);
    CHECK(crux_network_settings_boot(&config, NULL) == CRUX_NETWORK_OK);
    CHECK(crux_config_service_start(entries, count) == CRUX_CONFIG_SERVICE_OK);
    CHECK(crux_network_settings_start() == CRUX_NETWORK_OK);
    cli_test_grant("network.read");
    cli_test_grant("network.write");
}

static void store_u32(const char *key, uint32_t value)
{
    const uint8_t wire[8] = {1,
                             CRUX_CONFIG_U32,
                             1,
                             0,
                             (uint8_t)value,
                             (uint8_t)(value >> 8),
                             (uint8_t)(value >> 16),
                             (uint8_t)(value >> 24)};

    config_fault_record(key, wire, sizeof(wire));
}

static void boot_on_dhcp(void)
{
    const uint8_t flag[5] = {1, CRUX_CONFIG_BOOL, 1, 0, 1};

    config_fault_reset();
    store_u32(CRUX_NETWORK_SETTINGS_KEY_ADDRESS, 0u);
    store_u32(CRUX_NETWORK_SETTINGS_KEY_PREFIX, 0u);
    store_u32(CRUX_NETWORK_SETTINGS_KEY_GATEWAY, 0u);
    store_u32(CRUX_NETWORK_SETTINGS_KEY_CHECK, network_dhcp_check_key());
    config_fault_record(CRUX_NETWORK_SETTINGS_KEY_USE_SAVED, flag, sizeof(flag));
    boot_and_start();
}

static int run(const char *line)
{
    int status = -1;

    cli_test_output_clear();
    CHECK(cli_test_exec(line, CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    return status;
}

static void set_dhcp_saves_it_for_the_next_boot(void)
{
    config_fault_reset();
    boot_and_start();
    CHECK(run("network show") == 0);
    CHECK_TEXT(cli_test_output(), "running: 192.0.2.10/24\n"
                                  "saved: none\n"
                                  "source: default\n"
                                  "restart needed: no\n"
                                  "last save: none\n"
                                  "mode: static\n");
    CHECK(run("network set dhcp") == 0);
    CHECK_TEXT(cli_test_output(), "accepted: dhcp applies at the next restart\n");
    CHECK_TEXT(cli_fake_access.last_permission, "network.write");
    CHECK(run("network set dhcp") == 1);
    CHECK_TEXT(cli_test_output(), "busy, try again\ncommand failed\n");
    CHECK(crux_network_settings_work_once());
    CHECK(run("network show") == 0);
    CHECK_TEXT(cli_test_output(), "running: 192.0.2.10/24\n"
                                  "saved: dhcp\n"
                                  "source: default\n"
                                  "restart needed: yes\n"
                                  "last save: none\n"
                                  "mode: static\n");
    CHECK(network_test_reboot(NULL) == CRUX_NETWORK_BOOT_SAVED_DHCP);
}

static void show_says_what_the_lease_is(void)
{
    boot_on_dhcp();
    CHECK(run("network show") == 0);
    CHECK_TEXT(cli_test_output(), "running: none\n"
                                  "saved: dhcp\n"
                                  "source: saved\n"
                                  "restart needed: no\n"
                                  "last save: none\n"
                                  "mode: dhcp\n"
                                  "lease: none, searching\n");
    lease_now.state = CRUX_NETWORK_LEASE_LINK_DOWN;
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "mode: dhcp\nlease: none, link down\n") != NULL);

    interface_values = (crux_network_settings_t){0xCB007132u, 24u, true, 0xCB007101u};
    interface_set = true;
    lease_now = (crux_network_lease_t){CRUX_NETWORK_LEASE_HELD, 3541u, interface_values};
    CHECK(run("network show") == 0);
    CHECK_TEXT(cli_test_output(), "running: 203.0.113.50/24 gateway 203.0.113.1\n"
                                  "saved: dhcp\n"
                                  "source: saved\n"
                                  "restart needed: no\n"
                                  "last save: none\n"
                                  "mode: dhcp\n"
                                  "lease: held, 3541 s left\n");
    lease_now.remaining_s = CRUX_NETWORK_LEASE_NO_END;
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "lease: held, no end\n") != NULL);
}

static void a_static_address_can_be_set_again(void)
{
    boot_on_dhcp();
    CHECK(run("network set 198.51.100.20/24") == 0);
    CHECK(crux_network_settings_work_once());
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "saved: 198.51.100.20/24\n") != NULL);
    CHECK(strstr(cli_test_output(), "restart needed: yes\n") != NULL);
    CHECK(strstr(cli_test_output(), "mode: dhcp\n") != NULL);
}

static void only_the_one_word_is_dhcp(void)
{
    static const char *const lines[] = {"network set dhcp 192.0.2.1", "network set DHCP",
                                        "network set dhcp/24", "network set dhcpv4"};

    config_fault_reset();
    boot_and_start();
    for (size_t index = 0; index < sizeof(lines) / sizeof(lines[0]); ++index) {
        CHECK(run(lines[index]) == 2);
        CHECK(strncmp(cli_test_output(), "usage: network set: ", 20) == 0);
        CHECK(strstr(cli_test_output(), "dhcp") != NULL);
    }
    CHECK(config_fault_writes() == 0u && !crux_network_settings_save_pending());
}

/* The services start once, so each case runs in a child that starts them. */
static unsigned cases_run, cases_failed;

static void run_case(const char *name, void (*body)(void))
{
    int status = 0;
    pid_t child;

    fflush(NULL);
    child = fork();
    if (child == 0) {
        body();
        fflush(NULL);
        crux_test_child_exit(cli_test_failures == 0 ? 0 : 1);
    }
    waitpid(child, &status, 0);
    ++cases_run;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("CASE FAILED: %s (status %d)\n", name, status);
        ++cases_failed;
    }
}

int main(void)
{
    run_case("set dhcp saves it for the next boot", set_dhcp_saves_it_for_the_next_boot);
    run_case("show says what the lease is", show_says_what_the_lease_is);
    run_case("a static address can be set again", a_static_address_can_be_set_again);
    run_case("only the one word is dhcp", only_the_one_word_is_dhcp);
    printf("network_settings_cli_dhcp: %u cases, %u failed\n", cases_run, cases_failed);
    return cases_failed == 0 ? 0 : 1;
}
