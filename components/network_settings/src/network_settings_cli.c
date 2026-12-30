/* SPDX-License-Identifier: Apache-2.0 */
/* The network commands, as one command table. They add no rule of their own: the registry hides
 * each from a session without its permission, and the service checks that permission again,
 * validates the values with the rules of PUT /api/v1/network and decides whether a save can start.
 */
#include "network_settings_commands.h"

#include <crux/network_settings.h>
#include <crux/network_settings_cli.h>
#ifdef CRUX_NETWORK_SETTINGS_SECOND
#include <crux/network_settings_second.h>
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* "255.255.255.255/4294967295 gateway 255.255.255.255" and a terminator. */
#define SETTINGS_TEXT_SIZE 64u
#define LINE_SIZE 128u
#define PREFIX_SIZE 16u /* More than the longest prefix of a line of `network show`. */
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

/* The second interface, which a command names with the word port2 before its other words. An image
 * without it does not know the word. */

#ifdef CRUX_NETWORK_SETTINGS_SECOND
static bool names_second(size_t argc, const char *const *argv)
{
    return argc > 0u && strcmp(argv[0], "port2") == 0;
}

static crux_network_result_t recover_second(crux_cli_call_t *call)
{
    return crux_network_second_recover(crux_cli_session(call));
}

static crux_network_result_t get_second(crux_cli_call_t *call, crux_network_state_t *state)
{
    return crux_network_second_get(crux_cli_session(call), state);
}

static crux_network_result_t request_second(crux_cli_call_t *call, bool dhcp,
                                            const crux_network_settings_t *settings,
                                            crux_network_findings_t *findings)
{
    return dhcp ? crux_network_second_request_dhcp(crux_cli_session(call))
                : crux_network_second_request(crux_cli_session(call), settings, findings);
}
#else
static bool names_second(size_t argc, const char *const *argv)
{
    (void)argc;
    (void)argv;
    return false;
}

static crux_network_result_t recover_second(crux_cli_call_t *call)
{
    (void)call;
    return CRUX_NETWORK_ERR_NOT_READY;
}

static crux_network_result_t request_second(crux_cli_call_t *call, bool dhcp,
                                            const crux_network_settings_t *settings,
                                            crux_network_findings_t *findings)
{
    (void)call;
    (void)dhcp;
    (void)settings;
    (void)findings;
    return CRUX_NETWORK_ERR_NOT_READY;
}
#endif

/* network recover */

static crux_cli_result_t recover(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    const bool second = names_second(argc, argv);

    (void)context;
    if (argc != (second ? 1u : 0u)) {
        return CRUX_CLI_ERR_USAGE;
    }
    switch (second ? recover_second(call) : crux_network_settings_recover(crux_cli_session(call))) {
    case CRUX_NETWORK_OK:
        return say(call, second ? "saved address of port2 ignored at the next boot\n"
                                : "saved address ignored at the next boot\n");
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

/* Every line of an interface starts with its prefix, which is empty for the first one. */
static crux_cli_result_t say_line(crux_cli_call_t *call, const char *prefix, const char *text)
{
    char line[LINE_SIZE];

    (void)snprintf(line, sizeof(line), "%s%s\n", prefix, text);
    return say(call, line);
}

static crux_cli_result_t say_settings(crux_cli_call_t *call, const char *prefix, bool present,
                                      const crux_network_settings_t *settings, const char *label)
{
    char values[SETTINGS_TEXT_SIZE];
    char line[LINE_SIZE - PREFIX_SIZE];

    if (present) {
        format_settings(settings, values);
    } else {
        (void)snprintf(values, sizeof(values), "none");
    }
    (void)snprintf(line, sizeof(line), "%s: %s", label, values);
    return say_line(call, prefix, line);
}

/* The lines of an image with DHCP, after those that every image prints. */
static crux_cli_result_t say_mode(crux_cli_call_t *call, const char *prefix,
                                  const crux_network_state_t *state)
{
    char line[LINE_SIZE - PREFIX_SIZE];
    crux_cli_result_t result = say_line(call, prefix, state->dhcp ? "mode: dhcp" : "mode: static");

    if (result != CRUX_CLI_OK || !state->dhcp) {
        return result;
    }
    switch (state->lease.state) {
    case CRUX_NETWORK_LEASE_HELD:
        if (state->lease.remaining_s == CRUX_NETWORK_LEASE_NO_END) {
            return say_line(call, prefix, "lease: held, no end");
        }
        (void)snprintf(line, sizeof(line), "lease: held, %lu s left",
                       (unsigned long)state->lease.remaining_s);
        return say_line(call, prefix, line);
    case CRUX_NETWORK_LEASE_LINK_DOWN:
        return say_line(call, prefix, "lease: none, link down");
    case CRUX_NETWORK_LEASE_REFUSED:
        return say_line(
            call, prefix,
            "lease: none, refused: in the network of the other port, or no usable netmask");
    case CRUX_NETWORK_LEASE_NONE:
    case CRUX_NETWORK_LEASE_SEARCHING:
    default:
        return say_line(call, prefix, "lease: none, searching");
    }
}

static crux_cli_result_t say_state(crux_cli_call_t *call, const char *prefix,
                                   const crux_network_state_t *state)
{
    const char *save = "last save: none";
    crux_cli_result_t result;

    if (state->save == CRUX_NETWORK_SAVE_PENDING) {
        save = "last save: pending";
    } else if (state->save == CRUX_NETWORK_SAVE_FAILED) {
        save = "last save: failed";
    }
    result = say_settings(call, prefix, state->has_running, &state->running, "running");
    if (result == CRUX_CLI_OK) {
        result = state->saved_dhcp
                     ? say_line(call, prefix, "saved: dhcp")
                     : say_settings(call, prefix, state->has_saved, &state->saved, "saved");
    }
    if (result == CRUX_CLI_OK) {
        result = say_line(call, prefix,
                          state->source == CRUX_NETWORK_SOURCE_SAVED ? "source: saved"
                                                                     : "source: default");
    }
    if (result == CRUX_CLI_OK) {
        result = say_line(call, prefix,
                          state->reboot_required ? "restart needed: yes" : "restart needed: no");
    }
    if (result == CRUX_CLI_OK) {
        result = say_line(call, prefix, save);
    }
    if (result == CRUX_CLI_OK && crux_network_settings_dhcp_supported()) {
        result = say_mode(call, prefix, state);
    }
    return result;
}

static crux_cli_result_t refuse_show(crux_cli_call_t *call, crux_network_result_t result)
{
    switch (result) {
    case CRUX_NETWORK_ERR_BUSY:
        return refuse(call, "busy, try again\n");
    case CRUX_NETWORK_ERR_DENIED:
    case CRUX_NETWORK_ERR_SESSION_INVALID:
        return CRUX_CLI_ERR_DENIED;
    case CRUX_NETWORK_OK:
    case CRUX_NETWORK_ERR_INVALID_ARGUMENT:
    case CRUX_NETWORK_ERR_NOT_READY:
    case CRUX_NETWORK_ERR_REJECTED:
    case CRUX_NETWORK_ERR_NOT_SUPPORTED:
    case CRUX_NETWORK_ERR_STORE:
    default:
        return CRUX_CLI_ERR_NOT_READY;
    }
}

static crux_cli_result_t show(crux_cli_call_t *call, size_t argc, const char *const *argv,
                              void *context)
{
    crux_network_state_t state;
    crux_network_result_t got = crux_network_settings_get(crux_cli_session(call), &state);
    crux_cli_result_t result;
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    crux_network_state_t second;

    /* Both before the first line, so that a refusal is the whole answer. */
    if (got == CRUX_NETWORK_OK) {
        got = get_second(call, &second);
    }
#endif

    (void)argc;
    (void)argv;
    (void)context;
    if (got != CRUX_NETWORK_OK) {
        return refuse_show(call, got);
    }
    result = say_state(call, "", &state);
#ifdef CRUX_NETWORK_SETTINGS_SECOND
    if (result == CRUX_CLI_OK) {
        result = say_state(call, "port2 ", &second);
    }
#endif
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
    case CRUX_NETWORK_PROBLEM_SUBNET_IN_USE:
        return "subnet_in_use";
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
    const bool second = names_second(argc, argv);
    const char *const *words = second ? &argv[1] : argv;
    const size_t count = second ? argc - 1u : argc;
    const bool dhcp = count == 1u && strcmp(words[0], "dhcp") == 0;

    (void)context;
    if (count == 0u) {
        return CRUX_CLI_ERR_USAGE; /* port2 alone. */
    }
    if (dhcp) {
        if (!crux_network_settings_dhcp_supported()) {
            return refuse(call, "DHCP is not available in this image\n");
        }
        result = second ? request_second(call, true, NULL, NULL)
                        : crux_network_settings_request_dhcp(crux_cli_session(call));
    } else {
        if (!parse_settings(count, words, &settings)) {
            return CRUX_CLI_ERR_USAGE;
        }
        format_settings(&settings, values);
        result = second
                     ? request_second(call, false, &settings, &findings)
                     : crux_network_settings_request(crux_cli_session(call), &settings, &findings);
    }
    switch (result) {
    case CRUX_NETWORK_OK:
        /* The values are what the service accepted, so the session sees what the next boot gets. */
        (void)snprintf(line, sizeof(line), "accepted: %s%s applies at the next restart\n",
                       second ? "port2 " : "", values);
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
#define SET_VALUES "dhcp, or <address>/<prefix length> [<gateway>], for the next restart"
#else
#define SET_VALUES "<address>/<prefix length> [<gateway>], for the next restart"
#endif
#ifdef CRUX_NETWORK_SETTINGS_SECOND
#define SET_SUMMARY "[port2] " SET_VALUES "; port2 has no gateway"
#define RECOVER_SUMMARY "[port2], ignore the saved address at the next boot"
#define RECOVER_ARGS_MAX 1
#else
#define SET_SUMMARY SET_VALUES
#define RECOVER_SUMMARY "ignore the saved address at the next boot"
#define RECOVER_ARGS_MAX 0
#endif

const crux_cli_command_t crux_network_settings_commands[NETWORK_SETTINGS_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("network recover", RECOVER_SUMMARY,
                     CRUX_CLI_PERMISSION(CRUX_NETWORK_SETTINGS_PERMISSION_WRITE), 0,
                     RECOVER_ARGS_MAX, CRUX_CLI_CHANNEL_SERIAL, recover, NULL),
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
