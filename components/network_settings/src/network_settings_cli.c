/* SPDX-License-Identifier: Apache-2.0 */
/* The network commands, as one command table. They add no rule of their own: the registry hides
 * each from a session without its permission, and the service checks that permission again,
 * validates the values with the rules of PUT /api/v1/network and decides whether a save can start.
 */
#include "network_settings_commands.h"

#include <crux/network_settings.h>
#include <crux/network_settings_cli.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* "255.255.255.255/4294967295 gateway 255.255.255.255" and a terminator. */
#define SETTINGS_TEXT_SIZE 64u
#define LINE_SIZE 128u
#define PREFIX_DIGITS_MAX 10u

static crux_cli_result_t say(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

/* A line of fixed words that the session has already seen, and then the registry's failure line. */
static crux_cli_result_t refuse(crux_cli_call_t *call, const char *text)
{
    crux_cli_result_t result = say(call, text);

    return result == CRUX_CLI_OK ? CRUX_CLI_ERR_FAILED : result;
}

static void format_settings(const crux_network_settings_t *settings, char *text)
{
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];
    char gateway[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    crux_network_settings_format_ipv4(settings->address, address);
    if (settings->has_gateway) {
        crux_network_settings_format_ipv4(settings->gateway, gateway);
        (void)snprintf(text, SETTINGS_TEXT_SIZE, "%s/%lu gateway %s", address,
                       (unsigned long)settings->prefix_length, gateway);
    } else {
        (void)snprintf(text, SETTINGS_TEXT_SIZE, "%s/%lu", address,
                       (unsigned long)settings->prefix_length);
    }
}

/* network recover */

static crux_cli_result_t recover(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    switch (crux_network_settings_recover(crux_cli_session(call))) {
    case CRUX_NETWORK_OK:
        return say(call, "saved address ignored at the next boot\n");
    case CRUX_NETWORK_ERR_NOT_SUPPORTED:
        return say(call, "nothing can be saved on this device\n");
    case CRUX_NETWORK_ERR_BUSY:
        return say(call, "busy, try again\n");
    case CRUX_NETWORK_ERR_STORE:
        return say(call, "not saved, run the command again\n");
    case CRUX_NETWORK_ERR_DENIED:
    case CRUX_NETWORK_ERR_SESSION_INVALID:
        return CRUX_CLI_ERR_DENIED;
    case CRUX_NETWORK_ERR_INVALID_ARGUMENT:
    case CRUX_NETWORK_ERR_NOT_READY:
    case CRUX_NETWORK_ERR_REJECTED:
    default:
        return CRUX_CLI_ERR_FAILED;
    }
}

/* network show */

static crux_cli_result_t say_settings(crux_cli_call_t *call, const char *label, bool present,
                                      const crux_network_settings_t *settings)
{
    char values[SETTINGS_TEXT_SIZE];
    char line[LINE_SIZE];

    if (present) {
        format_settings(settings, values);
    } else {
        (void)snprintf(values, sizeof(values), "none");
    }
    (void)snprintf(line, sizeof(line), "%s: %s\n", label, values);
    return say(call, line);
}

/* The lines of an image with DHCP, after those that every image prints. */
static crux_cli_result_t say_mode(crux_cli_call_t *call, const crux_network_state_t *state)
{
    char line[LINE_SIZE];

    if (!state->dhcp) {
        return say(call, "mode: static\n");
    }
    switch (state->lease.state) {
    case CRUX_NETWORK_LEASE_HELD:
        if (state->lease.remaining_s == CRUX_NETWORK_LEASE_NO_END) {
            return say(call, "mode: dhcp\nlease: held, no end\n");
        }
        (void)snprintf(line, sizeof(line), "mode: dhcp\nlease: held, %lu s left\n",
                       (unsigned long)state->lease.remaining_s);
        return say(call, line);
    case CRUX_NETWORK_LEASE_LINK_DOWN:
        return say(call, "mode: dhcp\nlease: none, link down\n");
    case CRUX_NETWORK_LEASE_NONE:
    case CRUX_NETWORK_LEASE_SEARCHING:
    default:
        return say(call, "mode: dhcp\nlease: none, searching\n");
    }
}

static crux_cli_result_t show(crux_cli_call_t *call, size_t argc, const char *const *argv,
                              void *context)
{
    crux_network_state_t state;
    crux_cli_result_t result;
    const char *save = "none";

    (void)argc;
    (void)argv;
    (void)context;
    switch (crux_network_settings_get(crux_cli_session(call), &state)) {
    case CRUX_NETWORK_OK:
        break;
    case CRUX_NETWORK_ERR_BUSY:
        return refuse(call, "busy, try again\n");
    case CRUX_NETWORK_ERR_DENIED:
    case CRUX_NETWORK_ERR_SESSION_INVALID:
        return CRUX_CLI_ERR_DENIED;
    case CRUX_NETWORK_ERR_INVALID_ARGUMENT:
    case CRUX_NETWORK_ERR_NOT_READY:
    case CRUX_NETWORK_ERR_REJECTED:
    case CRUX_NETWORK_ERR_NOT_SUPPORTED:
    case CRUX_NETWORK_ERR_STORE:
    default:
        return CRUX_CLI_ERR_NOT_READY;
    }
    if (state.save == CRUX_NETWORK_SAVE_PENDING) {
        save = "pending";
    } else if (state.save == CRUX_NETWORK_SAVE_FAILED) {
        save = "failed";
    }
    result = say_settings(call, "running", state.has_running, &state.running);
    if (result == CRUX_CLI_OK) {
        result = state.saved_dhcp ? say(call, "saved: dhcp\n")
                                  : say_settings(call, "saved", state.has_saved, &state.saved);
    }
    if (result == CRUX_CLI_OK) {
        result = say(call, state.source == CRUX_NETWORK_SOURCE_SAVED ? "source: saved\n"
                                                                     : "source: default\n");
    }
    if (result == CRUX_CLI_OK) {
        result =
            say(call, state.reboot_required ? "restart needed: yes\n" : "restart needed: no\n");
    }
    if (result == CRUX_CLI_OK) {
        char line[LINE_SIZE];

        (void)snprintf(line, sizeof(line), "last save: %s\n", save);
        result = say(call, line);
    }
    if (result == CRUX_CLI_OK && crux_network_settings_dhcp_supported()) {
        result = say_mode(call, &state);
    }
    return result;
}

/* network set */

/* A prefix length: decimal digits with no sign and no leading zero, and at most what a 32-bit
 * number holds. Its value is for the rules to judge. A sign or a larger number is a usage error
 * here, where PUT answers prefix_not_usable; both refuse it. */
static bool parse_prefix(const char *text, uint32_t *value)
{
    size_t length = strlen(text);
    uint64_t number = 0u;

    if (length == 0u || length > PREFIX_DIGITS_MAX || (length > 1u && text[0] == '0')) {
        return false;
    }
    for (size_t index = 0; index < length; ++index) {
        if (text[index] < '0' || text[index] > '9') {
            return false;
        }
        number = number * 10u + (uint64_t)(text[index] - '0');
    }
    if (number > UINT32_MAX) {
        return false;
    }
    *value = (uint32_t)number;
    return true;
}

/* <address>/<prefix length> [<gateway>] */
static bool parse_settings(size_t argc, const char *const *argv, crux_network_settings_t *settings)
{
    const char *slash = strchr(argv[0], '/');

    memset(settings, 0, sizeof(*settings));
    if (slash == NULL ||
        !crux_network_settings_parse_ipv4(argv[0], (size_t)(slash - argv[0]), &settings->address) ||
        !parse_prefix(slash + 1, &settings->prefix_length)) {
        return false;
    }
    if (argc == 2u) {
        settings->has_gateway = true;
        return crux_network_settings_parse_ipv4(argv[1], strlen(argv[1]), &settings->gateway);
    }
    return true;
}

static const char *field_name(crux_network_field_t field)
{
    switch (field) {
    case CRUX_NETWORK_FIELD_ADDRESS:
        return "address";
    case CRUX_NETWORK_FIELD_PREFIX_LENGTH:
        return "prefix_length";
    case CRUX_NETWORK_FIELD_GATEWAY:
    default:
        return "gateway";
    }
}

static const char *problem_name(crux_network_problem_t problem)
{
    switch (problem) {
    case CRUX_NETWORK_PROBLEM_NOT_UNICAST:
        return "not_unicast";
    case CRUX_NETWORK_PROBLEM_PREFIX_NOT_USABLE:
        return "prefix_not_usable";
    case CRUX_NETWORK_PROBLEM_GATEWAY_OUTSIDE_SUBNET:
    default:
        return "gateway_outside_subnet";
    }
}

static crux_cli_result_t say_findings(crux_cli_call_t *call,
                                      const crux_network_findings_t *findings)
{
    char line[LINE_SIZE];
    crux_cli_result_t result = CRUX_CLI_OK;

    for (size_t index = 0; index < findings->count && result == CRUX_CLI_OK; ++index) {
        (void)snprintf(line, sizeof(line), "rejected: %s %s\n",
                       field_name(findings->items[index].field),
                       problem_name(findings->items[index].problem));
        result = say(call, line);
    }
    return result == CRUX_CLI_OK ? CRUX_CLI_ERR_FAILED : result;
}

static crux_cli_result_t set(crux_cli_call_t *call, size_t argc, const char *const *argv,
                             void *context)
{
    crux_network_settings_t settings;
    crux_network_findings_t findings = {0};
    crux_network_result_t result;
    char values[SETTINGS_TEXT_SIZE] = "dhcp";
    char line[LINE_SIZE];
    const bool dhcp = argc == 1u && strcmp(argv[0], "dhcp") == 0;

    (void)context;
    if (dhcp) {
        if (!crux_network_settings_dhcp_supported()) {
            return refuse(call, "DHCP is not available in this image\n");
        }
        result = crux_network_settings_request_dhcp(crux_cli_session(call));
    } else {
        if (!parse_settings(argc, argv, &settings)) {
            return CRUX_CLI_ERR_USAGE;
        }
        format_settings(&settings, values);
        result = crux_network_settings_request(crux_cli_session(call), &settings, &findings);
    }
    switch (result) {
    case CRUX_NETWORK_OK:
        /* The values are what the service accepted, so the session sees what the next boot gets. */
        (void)snprintf(line, sizeof(line), "accepted: %s applies at the next restart\n", values);
        return say(call, line);
    case CRUX_NETWORK_ERR_REJECTED:
        return say_findings(call, &findings);
    case CRUX_NETWORK_ERR_NOT_SUPPORTED:
        return refuse(call, "nothing can be saved on this device\n");
    case CRUX_NETWORK_ERR_BUSY:
        return refuse(call, "busy, try again\n");
    case CRUX_NETWORK_ERR_DENIED:
    case CRUX_NETWORK_ERR_SESSION_INVALID:
        return CRUX_CLI_ERR_DENIED;
    case CRUX_NETWORK_ERR_INVALID_ARGUMENT:
    case CRUX_NETWORK_ERR_NOT_READY:
    case CRUX_NETWORK_ERR_STORE:
    default:
        return CRUX_CLI_ERR_NOT_READY;
    }
}

#ifdef CRUX_NETWORK_SETTINGS_DHCP
#define SET_SUMMARY "dhcp, or <address>/<prefix length> [<gateway>], for the next restart"
#else
#define SET_SUMMARY "<address>/<prefix length> [<gateway>], for the next restart"
#endif

const crux_cli_command_t crux_network_settings_commands[NETWORK_SETTINGS_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("network recover", "ignore the saved address at the next boot",
                     CRUX_CLI_PERMISSION(CRUX_NETWORK_SETTINGS_PERMISSION_WRITE), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL, recover, NULL),
    CRUX_CLI_COMMAND("network show",
                     "show the running and saved address, and whether a restart is needed",
                     CRUX_CLI_PERMISSION(CRUX_NETWORK_SETTINGS_PERMISSION_READ), 0, 0,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, show, NULL),
    CRUX_CLI_COMMAND("network set", SET_SUMMARY,
                     CRUX_CLI_PERMISSION(CRUX_NETWORK_SETTINGS_PERMISSION_WRITE), 1, 2,
                     CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH, set, NULL),
};

const crux_cli_command_t *crux_network_settings_cli_commands(size_t *count)
{
    if (count != NULL) {
        *count = NETWORK_SETTINGS_COMMAND_COUNT;
    }
    return crux_network_settings_commands;
}
