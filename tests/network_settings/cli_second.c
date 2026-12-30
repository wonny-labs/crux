/* SPDX-License-Identifier: Apache-2.0 */
/* The network commands in an image with a second interface: the word `port2`, the lines that
 * `network show` adds, and that a command without it still means the first interface. The image has
 * DHCP too. cli.c and cli_dhcp.c hold everything that the images share. */
#include "../support/child_exit/child_exit.h"
#include "cli_session_test.h"
#include "fault_provider.h"
#include "network_settings_internal.h"
#include "network_settings_port.h"

#include <crux/config_service.h>
#include <crux/network_settings.h>
#include <crux/network_settings_cli.h>
#include <crux/network_settings_dhcp_port.h>
#include <crux/network_settings_second.h>
#include <crux/network_settings_second_port.h>

#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

/* Two interfaces, each with the address that was applied last or that its lease has. */
static struct fake_interface {
    bool set;
    crux_network_settings_t values;
    crux_network_lease_t lease;
} interfaces[2];

static bool apply(struct fake_interface *interface, const crux_network_settings_t *settings)
{
    interface->values = *settings;
    interface->set = true;
    return true;
}

static bool running(const struct fake_interface *interface, crux_network_settings_t *settings)
{
    if (interface->set) {
        *settings = interface->values;
    }
    return interface->set;
}

static bool start(struct fake_interface *interface)
{
    interface->set = false;
    interface->lease = (crux_network_lease_t){.state = CRUX_NETWORK_LEASE_SEARCHING};
    return true;
}

bool crux_network_settings_port_apply(const crux_network_settings_t *settings)
{
    return apply(&interfaces[0], settings);
}

bool crux_network_settings_port_running(crux_network_settings_t *settings)
{
    return running(&interfaces[0], settings);
}

bool crux_network_settings_port_dhcp_start(void)
{
    return start(&interfaces[0]);
}

void crux_network_settings_port_dhcp_stop(void)
{
    interfaces[0].set = false;
}

void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease)
{
    *lease = interfaces[0].lease;
}

bool crux_network_second_port_apply(const crux_network_settings_t *settings)
{
    return apply(&interfaces[1], settings);
}

bool crux_network_second_port_running(crux_network_settings_t *settings)
{
    return running(&interfaces[1], settings);
}

bool crux_network_second_port_dhcp_start(void)
{
    return start(&interfaces[1]);
}

void crux_network_second_port_dhcp_stop(void)
{
    interfaces[1].set = false;
}

void crux_network_second_port_dhcp_lease(crux_network_lease_t *lease)
{
    *lease = interfaces[1].lease;
}

void crux_network_settings_port_event(crux_network_settings_event_t event,
                                      crux_access_session_t session)
{
    (void)event;
    (void)session;
}

/* Boots with a saved text for the second interface, or none. */
static void boot_with(const char *text)
{
    static crux_config_service_entry_t
        entries[CRUX_NETWORK_SETTINGS_ENTRY_COUNT + CRUX_NETWORK_SECOND_ENTRY_COUNT];
    size_t count = 0;
    size_t commands = 0;
    const crux_cli_command_t *table = crux_network_settings_cli_commands(&commands);
    crux_network_settings_config_t config = {{0xC000020Au, 24u, false, 0u}};

    config_fault_reset();
    if (text != NULL) {
        uint8_t wire[32] = {1, CRUX_CONFIG_STRING, 1, 0};

        /* A record has a length and no terminator.
         * NOLINTNEXTLINE(bugprone-not-null-terminated-result) */
        memcpy(&wire[4], text, strlen(text));
        config_fault_record(CRUX_NETWORK_SECOND_KEY, wire, 4u + strlen(text));
    }
    cli_test_begin_table(table, commands);
    CHECK(crux_network_settings_boot(&config, NULL) == CRUX_NETWORK_OK);
    config.defaults = (crux_network_settings_t){0xC612000Au, 24u, false, 0u};
    CHECK(crux_network_second_boot(&config, NULL) == CRUX_NETWORK_OK);
    memcpy(entries, crux_network_settings_entries(&count),
           CRUX_NETWORK_SETTINGS_ENTRY_COUNT * sizeof(entries[0]));
    entries[count] = crux_network_second_entries(NULL)[0];
    CHECK(crux_config_service_start(entries, count + 1u) == CRUX_CONFIG_SERVICE_OK);
    CHECK(crux_network_settings_start() == CRUX_NETWORK_OK);
    cli_test_grant("network.read");
    cli_test_grant("network.write");
}

static int run_on(const char *line, uint8_t channel)
{
    int status = -1;

    cli_test_output_clear();
    CHECK(cli_test_exec(line, channel, &status) == CRUX_CLI_OK);
    return status;
}

static int run(const char *line)
{
    return run_on(line, CRUX_ACCESS_CHANNEL_SSH);
}

#define FIRST_LINES                                                                                \
    "running: 192.0.2.10/24\nsaved: none\nsource: default\nrestart needed: no\n"                   \
    "last save: none\nmode: static\n"

static void show_has_both_interfaces(void)
{
    boot_with(NULL);
    CHECK(run("network show") == 0);
    CHECK_TEXT(cli_test_output(), FIRST_LINES "port2 running: 198.18.0.10/24\n"
                                              "port2 saved: none\n"
                                              "port2 source: default\n"
                                              "port2 restart needed: no\n"
                                              "port2 last save: none\n"
                                              "port2 mode: static\n");
}

static void set_port2_saves_only_the_second(void)
{
    boot_with(NULL);
    CHECK(run("network set port2 198.18.5.20/24") == 0);
    CHECK_TEXT(cli_test_output(), "accepted: port2 198.18.5.20/24 applies at the next restart\n");
    CHECK_TEXT(cli_fake_access.last_permission, "network.write");
    CHECK(run("network set port2 198.18.5.20/24") == 1);
    CHECK_TEXT(cli_test_output(), "busy, try again\ncommand failed\n");
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "port2 last save: pending\n") != NULL);
    CHECK(crux_network_settings_work_once());
    CHECK(run("network show") == 0);
    CHECK_TEXT(cli_test_output(), FIRST_LINES "port2 running: 198.18.0.10/24\n"
                                              "port2 saved: 198.18.5.20/24\n"
                                              "port2 source: default\n"
                                              "port2 restart needed: yes\n"
                                              "port2 last save: none\n"
                                              "port2 mode: static\n");
}

static void a_command_without_a_port_means_the_first(void)
{
    boot_with(NULL);
    CHECK(run("network set 198.51.100.20/24 198.51.100.1") == 0);
    CHECK_TEXT(cli_test_output(), "accepted: 198.51.100.20/24 gateway 198.51.100.1 applies at the "
                                  "next restart\n");
    CHECK(crux_network_settings_work_once());
    CHECK(network_test_reboot(NULL) == CRUX_NETWORK_BOOT_SAVED);
    CHECK(network_second_test_reboot(NULL) == CRUX_NETWORK_BOOT_NOT_STORED);
}

static void set_port2_dhcp(void)
{
    boot_with(NULL);
    CHECK(run("network set port2 dhcp") == 0);
    CHECK_TEXT(cli_test_output(), "accepted: port2 dhcp applies at the next restart\n");
    CHECK(crux_network_settings_work_once());
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "port2 saved: dhcp\n") != NULL);
    CHECK(strstr(cli_test_output(), "\nsaved: none\n") != NULL);
}

static void show_says_what_the_lease_is(void)
{
    boot_with("dhcp");
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "port2 mode: dhcp\nport2 lease: none, searching\n") != NULL);
    interfaces[1].values = (crux_network_settings_t){0xC0000263u, 24u, false, 0u};
    interfaces[1].set = true;
    interfaces[1].lease =
        (crux_network_lease_t){CRUX_NETWORK_LEASE_HELD, 60u, interfaces[1].values};
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "port2 mode: dhcp\nport2 lease: held, 60 s left\n") != NULL);
    CHECK(crux_network_second_check_leases(1u) == CRUX_NETWORK_REFUSED_SECOND);
    CHECK(run("network show") == 0);
    CHECK(strstr(cli_test_output(), "port2 running: none\n") != NULL);
    CHECK(strstr(cli_test_output(),
                 "port2 lease: none, refused: in the network of the other port, or no usable "
                 "netmask\n") != NULL);
}

static void an_overlap_is_refused_by_name(void)
{
    boot_with(NULL);
    CHECK(run("network set port2 192.0.2.77/24") == 1);
    CHECK_TEXT(cli_test_output(), "rejected: address subnet_in_use\ncommand failed\n");
    CHECK(run("network set 198.18.0.99/16") == 1);
    CHECK_TEXT(cli_test_output(), "rejected: address subnet_in_use\ncommand failed\n");
}

static void recover_takes_a_port(void)
{
    boot_with("198.18.5.20/24");
    CHECK(run_on("network recover", CRUX_ACCESS_CHANNEL_SERIAL) == 0);
    CHECK_TEXT(cli_test_output(), "saved address ignored at the next boot\n");
    CHECK(network_second_test_reboot(NULL) == CRUX_NETWORK_BOOT_SAVED);
    CHECK(run_on("network recover port2", CRUX_ACCESS_CHANNEL_SERIAL) == 0);
    CHECK_TEXT(cli_test_output(), "saved address of port2 ignored at the next boot\n");
    CHECK(network_second_test_reboot(NULL) == CRUX_NETWORK_BOOT_DISABLED);
}

static void other_words_are_a_usage_error(void)
{
    static const char *const lines[] = {
        "network set port2",
        "network set port2 198.18.5.20",
        "network set port2 DHCP",
        "network set port2 198.18.5.20/24 198.18.5.1",
        "network set port1 198.18.5.20/24",
        "network set 198.18.5.20/24 port2",
        "network recover port1",
        "network recover port2 now",
    };

    boot_with("198.18.5.20/24");
    for (size_t index = 0; index < sizeof(lines) / sizeof(lines[0]); ++index) {
        CHECK(run_on(lines[index], CRUX_ACCESS_CHANNEL_SERIAL) == 2);
        CHECK(strstr(cli_test_output(), "port2") != NULL);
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

#define RUN(body) run_case(#body, body)

int main(void)
{
    RUN(show_has_both_interfaces);
    RUN(set_port2_saves_only_the_second);
    RUN(a_command_without_a_port_means_the_first);
    RUN(set_port2_dhcp);
    RUN(show_says_what_the_lease_is);
    RUN(an_overlap_is_refused_by_name);
    RUN(recover_takes_a_port);
    RUN(other_words_are_a_usage_error);
    printf("network_settings_cli_second: %u cases, %u failed\n", cases_run, cases_failed);
    return cases_failed == 0 ? 0 : 1;
}
