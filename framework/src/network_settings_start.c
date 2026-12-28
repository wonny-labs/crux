/* SPDX-License-Identifier: Apache-2.0 */

#include "network_settings_start.h"

#include <crux/logging.h>
#if defined(CONFIG_CRUX_NETWORK_SETTINGS_DHCP) || defined(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)
#include <crux/network_settings_apply_port.h>
#endif
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_DHCP
#include <crux/network_settings_dhcp_port.h>
#endif

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LOG_TAG "network"

const management_grant_t crux_framework_network_grants[NETWORK_SETTINGS_GRANTS] = {
    {MANAGEMENT_PERMISSION_STATUS_READ, CRUX_NETWORK_SETTINGS_PERMISSION_READ},
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, CRUX_NETWORK_SETTINGS_PERMISSION_READ},
    {MANAGEMENT_PERMISSION_ACCESS_MANAGE, CRUX_NETWORK_SETTINGS_PERMISSION_WRITE},
};

/* Written on the start function's thread; the supervisor reads the health on its own thread and
 * Crux Reboot asks for the worker on the framework's reboot thread. */
static atomic_int health;
static atomic_int lease_health; /* absent: the boot did not start DHCP */
static atomic_bool worker_runs;

static char listen_address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE]; /* empty: none applied */

static uint32_t leased_address; /* the last one logged, 0 for none; the supervisor's thread */

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

static bool parse(const char *text, uint32_t *value)
{
    return crux_network_settings_parse_ipv4(text, strlen(text), value);
}

bool crux_framework_network_defaults(const network_defaults_t *texts,
                                     crux_network_settings_t *settings)
{
    crux_network_settings_t found = {.has_gateway = texts->gateway[0] != '\0'};
    uint32_t mask = 0u;

    if (!parse(texts->address, &found.address) || !parse(texts->netmask, &mask) ||
        (found.has_gateway && !parse(texts->gateway, &found.gateway))) {
        return false;
    }
    while (found.prefix_length < 32u && (mask & (UINT32_C(1) << 31)) != 0u) {
        mask <<= 1;
        found.prefix_length++;
    }
    if (mask != 0u) {
        return false; /* a mask with a gap has no prefix length */
    }
    *settings = found;
    return true;
}

const char *crux_framework_network_fallback(crux_network_boot_reason_t reason)
{
    switch (reason) {
    case CRUX_NETWORK_BOOT_SAVED:
    case CRUX_NETWORK_BOOT_SAVED_DHCP:
    case CRUX_NETWORK_BOOT_NOT_STORED:
    case CRUX_NETWORK_BOOT_DISABLED:
        return NULL;
    case CRUX_NETWORK_BOOT_NOT_SUPPORTED:
        return "no storage";
    case CRUX_NETWORK_BOOT_STORE_ERROR:
        return "not readable";
    case CRUX_NETWORK_BOOT_RECORD_INVALID:
        return "damaged";
    case CRUX_NETWORK_BOOT_INCOMPLETE:
        return "incomplete";
    case CRUX_NETWORK_BOOT_VALUES_INVALID:
        return "not usable";
    case CRUX_NETWORK_BOOT_CHECK_MISMATCH:
        return "mixed from two saves";
    case CRUX_NETWORK_BOOT_APPLY_FAILED:
        return "refused by the interface";
    case CRUX_NETWORK_BOOT_OVERLAP:
        return "in the network of the other port";
    default:
        return "not used";
    }
}

/* The interface keeps the address that Zephyr gave it, and no lease may replace it. */
static void refuse_defaults(void)
{
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_DHCP
    crux_network_settings_port_dhcp_stop();
#endif
    atomic_store(&health, (int)SERVICE_FAILED);
    say(CRUX_LOG_ERROR, "network settings off: CONFIG_NET_CONFIG_MY_IPV4_ADDR, _NETMASK and "
                        "_GW are no usable default");
}

static void report_no_address(void)
{
    atomic_store(&health, (int)SERVICE_FAILED);
    say(CRUX_LOG_ERROR, "no address applied: no default network interface, or it refused");
}

void crux_framework_network_boot(const network_defaults_t *texts)
{
    crux_network_settings_config_t config;
    crux_network_boot_report_t report;
    char text[CRUX_LOG_TEXT_MAX];
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    listen_address[0] = '\0';
    leased_address = 0u;
    atomic_store(&lease_health, (int)SERVICE_ABSENT);
    atomic_store(&worker_runs, false);
    if (!crux_framework_network_defaults(texts, &config.defaults) ||
        crux_network_settings_boot(&config, &report) != CRUX_NETWORK_OK) {
        refuse_defaults();
        return;
    }
    if (!report.applied) {
        report_no_address();
        return;
    }
    if (report.reason == CRUX_NETWORK_BOOT_SAVED_DHCP) {
        /* The address comes later and can change, so a listener takes every address. */
        crux_network_settings_format_ipv4(0u, listen_address);
        atomic_store(&health, (int)SERVICE_HEALTHY);
        atomic_store(&lease_health, (int)SERVICE_DEGRADED);
        say(CRUX_LOG_INFO, "DHCP started: no address until a server gives one");
        return;
    }
    crux_network_settings_format_ipv4(report.values.address, address);
    (void)memcpy(listen_address, address, sizeof listen_address);

    const char *const why = crux_framework_network_fallback(report.reason);
    const unsigned int prefix_length = (unsigned int)report.values.prefix_length;

    if (why != NULL) {
        atomic_store(&health, (int)SERVICE_DEGRADED);
        (void)snprintf(text, sizeof text,
                       "default address %s/%u applied: the saved settings are %s; network set "
                       "replaces them",
                       address, prefix_length, why);
        say(CRUX_LOG_WARN, text);
        return;
    }
    atomic_store(&health, (int)SERVICE_HEALTHY);
    (void)snprintf(text, sizeof text, "%s address %s/%u applied%s",
                   report.reason == CRUX_NETWORK_BOOT_SAVED ? "saved" : "default", address,
                   prefix_length,
                   report.reason == CRUX_NETWORK_BOOT_NOT_STORED ? ": nothing saved"
                   : report.reason == CRUX_NETWORK_BOOT_DISABLED ? ": asked for by network recover"
                                                                 : "");
    say(CRUX_LOG_INFO, text);
}

void crux_framework_network_boot_default(const network_defaults_t *texts)
{
#if defined(CONFIG_CRUX_NETWORK_SETTINGS_DHCP) || defined(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)
    crux_network_settings_t settings;
    char text[CRUX_LOG_TEXT_MAX];
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    if (!crux_framework_network_defaults(texts, &settings) ||
        !crux_network_settings_validate(&settings, NULL)) {
        refuse_defaults();
        return;
    }
    if (!crux_network_settings_port_apply(&settings)) {
        report_no_address();
        return;
    }
    atomic_store(&health, (int)SERVICE_DEGRADED);
    crux_network_settings_format_ipv4(settings.address, address);
    (void)snprintf(text, sizeof text,
                   "default address %s/%u applied: no saved settings could be read", address,
                   (unsigned int)settings.prefix_length);
    say(CRUX_LOG_WARN, text);
#else
    (void)texts;
#endif
}

void crux_framework_network_follow_lease(void)
{
    crux_network_lease_t lease;
    char text[CRUX_LOG_TEXT_MAX];
    char address[CRUX_NETWORK_SETTINGS_IPV4_TEXT_SIZE];

    if (atomic_load(&lease_health) == (int)SERVICE_ABSENT) {
        return;
    }
    crux_network_settings_lease(&lease);
    if (lease.state != CRUX_NETWORK_LEASE_HELD) {
        atomic_store(&lease_health, (int)SERVICE_DEGRADED);
        if (leased_address != 0u) {
            leased_address = 0u;
            say(CRUX_LOG_WARN, lease.state == CRUX_NETWORK_LEASE_LINK_DOWN
                                   ? "no address: the link is down"
                                   : "no address: the DHCP lease ended");
        }
        return;
    }
    atomic_store(&lease_health, (int)SERVICE_HEALTHY);
    if (lease.values.address != leased_address) {
        leased_address = lease.values.address;
        crux_network_settings_format_ipv4(leased_address, address);
        (void)snprintf(text, sizeof text, "address %s/%u from DHCP", address,
                       (unsigned int)lease.values.prefix_length);
        say(CRUX_LOG_INFO, text);
    }
}

service_health_t crux_framework_network_health(service_health_t interface)
{
    const service_health_t settings = (service_health_t)atomic_load(&health);
    const service_health_t lease = (service_health_t)atomic_load(&lease_health);
    /* The enumeration goes from absent to failed, so the greater value is the worse one. */
    const service_health_t own = settings > lease ? settings : lease;

    return own > interface ? own : interface;
}

const char *crux_framework_network_listen_address(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND_MANAGEMENT
    return "0.0.0.0"; /* the addresses of both interfaces */
#else
    return listen_address[0] != '\0' ? listen_address : NULL;
#endif
}

bool crux_framework_network_table(const crux_config_service_entry_t *application, size_t count,
                                  const crux_config_service_entry_t **table, size_t *table_count)
{
    static crux_config_service_entry_t entries[CRUX_CONFIG_SERVICE_MAX];
    size_t own = 0u;
    const crux_config_service_entry_t *service = crux_network_settings_entries(&own);

    if (count > NETWORK_SETTINGS_TABLE_ROOM || own != CRUX_NETWORK_SETTINGS_ENTRY_COUNT) {
        return false;
    }
    if (count > 0u) {
        (void)memcpy(entries, application, count * sizeof entries[0]);
    }
    (void)memcpy(&entries[count], service, own * sizeof entries[0]);
    count += own;
#ifdef CONFIG_CRUX_NETWORK_SETTINGS_SECOND
    service = crux_network_second_entries(&own);
    if (own != CRUX_NETWORK_SECOND_ENTRY_COUNT) {
        return false;
    }
    (void)memcpy(&entries[count], service, own * sizeof entries[0]);
    count += own;
#endif
    *table = entries;
    *table_count = count;
    return true;
}

bool crux_framework_network_start(void)
{
    char text[CRUX_LOG_TEXT_MAX];
    crux_network_result_t result = crux_network_settings_start();

    if (result == CRUX_NETWORK_OK) {
        result = crux_network_settings_start_worker();
    }
    if (result == CRUX_NETWORK_OK) {
        atomic_store(&worker_runs, true);
        return true;
    }
    if (atomic_load(&health) == (int)SERVICE_HEALTHY) {
        atomic_store(&health, (int)SERVICE_DEGRADED);
    }
    (void)snprintf(text, sizeof text,
                   "network settings service not started result=%d: the address cannot be changed",
                   (int)result);
    say(CRUX_LOG_ERROR, text);
    return false;
}

bool crux_framework_network_save_pending(void *context)
{
    (void)context;
    return atomic_load(&worker_runs) && crux_network_settings_save_pending();
}
