/* SPDX-License-Identifier: Apache-2.0 */

#include "network_second_start.h"

#include <crux/logging.h>
#include <crux/network_settings_second.h>
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_FILTER
#include <crux/network_settings_second_filter.h>
#endif
#include <crux/network_settings_second_port.h>

#include <stdatomic.h>
#include <stdio.h>

#define LOG_TAG "network"

_Static_assert(CRUX_NETWORK_SECOND_RETRY_MS == 300000u, "the lines below say 5 minutes");

/* Set on the start function's thread when the boot call is done, for the supervisor's. */
static atomic_bool booted;

static uint32_t leased_address; /* the last one logged, 0 for none; the supervisor's thread */

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

/* Read the defaults, with the filter in place before anything can apply them. */
static bool prepare(const network_defaults_t *texts, crux_network_settings_t *settings)
{
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_FILTER
    static const uint16_t management[] = {
#ifdef CONFIG_CRUX_WEB_PORT
        CONFIG_CRUX_WEB_PORT,
#endif
#ifdef CONFIG_CRUX_SSH_PORT
        CONFIG_CRUX_SSH_PORT,
#endif
    };

    crux_network_second_refuse_tcp(management, sizeof management / sizeof management[0]);
#endif
    return crux_framework_network_defaults(texts, settings);
}

static void report_defaults(void)
{
    say(CRUX_LOG_ERROR, "port 2: off: CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_ADDRESS and _NETMASK "
                        "are no usable default beside the first port's");
}

static void report_no_address(const char *why)
{
    char text[CRUX_LOG_TEXT_MAX];

    (void)snprintf(text, sizeof text, "port 2: no address applied: %s", why);
    say(CRUX_LOG_ERROR, text);
}

void crux_framework_port2_boot(const network_defaults_t *texts)
{
    crux_network_settings_config_t config;
    crux_network_boot_report_t report;
    char text[CRUX_LOG_TEXT_MAX];
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    atomic_store(&booted, false);
    leased_address = 0u;
    if (!prepare(texts, &config.defaults) ||
        crux_network_second_boot(&config, &report) != CRUX_NETWORK_OK) {
        report_defaults();
        return;
    }
    atomic_store(&booted, true);
    if (!report.applied) {
        report_no_address(report.reason == CRUX_NETWORK_BOOT_OVERLAP
                              ? "every choice is in the network of the other port"
                              : "no interface, or it refused");
        return;
    }
    if (report.reason == CRUX_NETWORK_BOOT_SAVED_DHCP) {
        say(CRUX_LOG_INFO, "port 2: DHCP started: no address until a server gives one");
        return;
    }

    const char *const why = crux_framework_network_fallback(report.reason);
    const unsigned int prefix_length = (unsigned int)report.values.prefix_length;

    crux_network_settings_format_ipv4(report.values.address, address);
    if (why != NULL) {
        (void)snprintf(text, sizeof text,
                       "port 2: default address %s/%u applied: the saved settings are %s; network "
                       "set port2 replaces them",
                       address, prefix_length, why);
        say(CRUX_LOG_WARN, text);
        return;
    }
    (void)snprintf(text, sizeof text, "port 2: %s address %s/%u applied",
                   report.reason == CRUX_NETWORK_BOOT_SAVED ? "saved" : "default", address,
                   prefix_length);
    say(CRUX_LOG_INFO, text);
}

void crux_framework_port2_boot_default(const network_defaults_t *texts)
{
    crux_network_settings_t settings;
    char text[CRUX_LOG_TEXT_MAX];
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    if (!prepare(texts, &settings) || !crux_network_settings_validate(&settings, NULL)) {
        report_defaults();
        return;
    }
    if (!crux_network_second_port_apply(&settings)) {
        report_no_address("no interface, or it refused");
        return;
    }
    crux_network_settings_format_ipv4(settings.address, address);
    (void)snprintf(text, sizeof text,
                   "port 2: default address %s/%u applied: no saved settings could be read",
                   address, (unsigned int)settings.prefix_length);
    say(CRUX_LOG_WARN, text);
}

static void follow_lease(void)
{
    crux_network_lease_t lease;
    char text[CRUX_LOG_TEXT_MAX];
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    crux_network_second_lease(&lease);
    if (lease.state != CRUX_NETWORK_LEASE_HELD) {
        if (leased_address != 0u) {
            leased_address = 0u;
            say(CRUX_LOG_WARN, lease.state == CRUX_NETWORK_LEASE_LINK_DOWN
                                   ? "port 2: no address: the link is down"
                                   : "port 2: no address: the DHCP lease ended");
        }
        return;
    }
    if (lease.values.address != leased_address) {
        leased_address = lease.values.address;
        crux_network_settings_format_ipv4(leased_address, address);
        (void)snprintf(text, sizeof text, "port 2: address %s/%u from DHCP", address,
                       (unsigned int)lease.values.prefix_length);
        say(CRUX_LOG_INFO, text);
    }
}

void crux_framework_port2_follow(uint64_t now_ms)
{
    if (!atomic_load(&booted)) {
        return;
    }
    switch (crux_network_second_check_leases(now_ms)) {
    case CRUX_NETWORK_REFUSED_FIRST:
        say(CRUX_LOG_WARN,
            "DHCP lease refused: it is in the network of port 2, or its netmask is not "
            "usable; the next attempt is in 5 minutes");
        break;
    case CRUX_NETWORK_REFUSED_SECOND:
        leased_address = 0u;
        say(CRUX_LOG_WARN, "port 2: DHCP lease refused: it is in the network of the other port, "
                           "or its netmask is not usable; the next attempt is in 5 minutes");
        break;
    case CRUX_NETWORK_REFUSED_NONE:
    default:
        break;
    }
    follow_lease();
}
