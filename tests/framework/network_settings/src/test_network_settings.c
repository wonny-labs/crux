/* SPDX-License-Identifier: Apache-2.0 */

/* The network settings of the framework on native_sim. One run, six boots, on LittleFS over the
 * flash simulator, whose file on the host keeps the volume across the restarts. The interface is
 * Zephyr's loopback interface, so a TLS client of this test reaches the listener of web management
 * on the interface's own address in the same process. Each boot prints what the console harness of
 * testcase.yaml matches, in order:
 *
 *   1. Nothing is saved: the default address is applied, and the listener answers on it. A
 * read-only session sees network show only. The administrator sets an address and restarts at once,
 * so the restart waits for the save.
 *   2. The saved address is applied. The listener answers on it, and not on another address of the
 *      interface. The administrator runs network recover and restarts.
 *   3. The default address is back, on the interface and for the listener. An address is set again,
 *      and one of its stored records is damaged.
 *   4. The framework reports the damage, applies the default address and shows the network
 * degraded; the application runs. network set replaces the damaged settings.
 *   5. The address of boot 4 is applied. The administrator changes a parameter of the application,
 *      saves nothing, and runs the factory reset. After the settings file is removed, the test
 * tries to change and save settings through both services.
 *   6. Neither the address nor the parameter came back: the default address is applied because
 *      nothing is saved, and the parameter has its default.
 *
 * With CONFIG_CRUX_NETWORK_SETTINGS_DHCP three other boots run: DHCP is chosen, it starts without a
 * server, and network recover brings the static default back.
 *
 * With CONFIG_CRUX_NETWORK_SETTINGS_SECOND three other boots run: a second interface, whose other
 * end takes every packet and answers none, is set, starts with its saved address, and is recovered,
 * and the first one keeps its address throughout.
 *
 * What this scenario cannot show: a link, a remote client, a gateway, conflict detection, or a
 * lease (tests/framework/network_dhcp). */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/app_management.h>
#include <crux/config_service.h>
#include <crux/configuration.h>
#include <crux/credential_store.h>
#include <crux/management_status.h>
#include <crux/network_settings.h>

#include <crux_access_adapter.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/net/dummy.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/socket.h>
#include <zephyr/settings/settings.h>

#include "https.h"
#include "scenario.h"

#define USER "operator"
#define PASSWORD "network scenario password"
#define READER "reader"
#define READER_PASSWORD "network scenario reader"

/* Documentation addresses (RFC 5737): the default of prj.conf, the ones that the boots set, and one
 * that the interface holds and the listener does not serve. */
#define DEFAULT_ADDRESS "192.0.2.1"
#define SECOND_ADDRESS "192.0.2.77"
#define THIRD_ADDRESS "192.0.2.88"
#define FOURTH_ADDRESS "192.0.2.99"
#define UNSERVED_ADDRESS "192.0.2.200"
/* The record of the saved address in the settings file (Crux's Settings provider). */
#define ADDRESS_RECORD "cfg/" CRUX_NETWORK_SETTINGS_KEY_ADDRESS

#define LEVEL_KEY "scenario.level"
#define LEVEL_DEFAULT 10u
#define LEVEL_UNSAVED "25"
#define POLLS 100
#define POLL_MS 100
#define STATUS_POLLS 20
#define RESET_TEST_MS 10000

static int boot;
static bool application_started;

static const crux_config_spec_t level_spec = {
    .key = LEVEL_KEY,
    .schema_version = 1u,
    .default_value = {.type = CRUX_CONFIG_U32, .data = {.u32 = LEVEL_DEFAULT}},
};
static crux_config_param_t level;
static crux_config_result_t level_loaded = CRUX_CONFIG_ERR_INVALID_STATE;

static const crux_config_service_entry_t parameters[] = {
    {&level, CRUX_MGMT_STATUS_PERMISSION_READ, CRUX_CONFIG_SERVICE_PERMISSION_SAVE, false,
     CRUX_CONFIG_ACTIVATION_APPLICATION},
};

static void fail(const char *what)
{
    char text[200];

    (void)snprintf(text, sizeof text, "network scenario FAILED: %s", what);
    scenario_say(text);
    /* The scenario ends here, with no later step. On the framework's reboot thread this also stops
     * its watchdog feed, so a restart can follow; the line above already failed the run. */
    k_sleep(K_FOREVER);
}

static bool expect(const char *text)
{
    if (!scenario_console_expect(text)) {
        fail(text);
        return false;
    }
    return true;
}

/* --- the application: init loads and registers one parameter --- */

static int app_init(crux_app_context_t *context)
{
    if (crux_config_init(&level, &level_spec) != CRUX_CONFIG_OK) {
        return -1;
    }
    level_loaded = crux_config_load(&level);
    return crux_app_parameters_register(context, parameters, 1u) == CRUX_APP_OK ? 0 : -1;
}

static int app_start(crux_app_context_t *context)
{
    (void)context;
    application_started = true;
    return 0;
}

static int app_stop(crux_app_context_t *context, crux_app_stop_reason_t reason)
{
    (void)context;
    (void)reason;
    return 0;
}

static void app_safe_state(crux_app_context_t *context)
{
    (void)context;
}

static const crux_app_t app = {app_init, app_start, app_stop, app_safe_state, NULL};

/* --- the factory reset of boot 5: the settings file is gone, the accounts are not yet --- */

static K_SEM_DEFINE(settings_removed, 0, 1);
static K_SEM_DEFINE(saves_tried, 0, 1);

crux_credential_result_t __real_crux_credential_erase_accounts(void);
crux_credential_result_t __wrap_crux_credential_erase_accounts(void);

/* Holds the reset while main() tries to save, on its own larger stack. */
crux_credential_result_t __wrap_crux_credential_erase_accounts(void)
{
    if (boot == 5) {
        k_sem_give(&settings_removed);
        if (k_sem_take(&saves_tried, K_MSEC(RESET_TEST_MS)) != 0) {
            fail("the attempts to save did not end");
        }
    }
    return __real_crux_credential_erase_accounts();
}

/* --- the serial command line --- */

static bool login(const char *user, const char *password)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type(user);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(password);
    return expect("> ");
}

static bool setup_first_account(void)
{
    if (!expect("login: ")) {
        return false;
    }
    scenario_console_type("!setup");
    if (!expect("new user: ")) {
        return false;
    }
    scenario_console_type(USER);
    if (!expect("password: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    if (!expect("repeat: ")) {
        return false;
    }
    scenario_console_type(PASSWORD);
    return expect("account created") && login(USER, PASSWORD);
}

/* Type a command and wait for its answer and the next prompt. */
static bool command(const char *line, const char *answer)
{
    scenario_console_type(line);
    return expect(answer) && expect("> ");
}

/* network show, with the running address, what is saved and where the running one came from. */
static bool network_shows(const char *running, const char *saved, const char *source)
{
    char line[64];

    scenario_console_type("network show");
    (void)snprintf(line, sizeof line, "running: %s", running);
    if (!expect(line)) {
        return false;
    }
    (void)snprintf(line, sizeof line, "saved: %s", saved);
    if (!expect(line)) {
        return false;
    }
    (void)snprintf(line, sizeof line, "source: %s", source);
    return expect(line) && expect("> ");
}

/* network set, answered with the accepted values. */
static bool network_set(const char *values)
{
    char line[64];
    char answer[96];

    (void)snprintf(line, sizeof line, "network set %s", values);
    (void)snprintf(answer, sizeof answer, "accepted: %s applies at the next restart", values);
    return command(line, answer);
}

/* network show until the queued save has ended well. */
static bool network_saved(void)
{
    for (int poll = 0; poll < POLLS; poll++) {
        scenario_console_type("network show");
        const int state = scenario_console_expect_either("last save: none", "last save: pending");

        if (state == 0) {
            break;
        }
        if (!expect("> ")) {
            return false;
        }
        if (state == 1) {
            return true;
        }
        k_msleep(POLL_MS);
    }
    fail("the save of the network settings");
    return false;
}

static void restart(const char *what)
{
    scenario_console_type("reboot");
    if (expect("restart requested")) {
        scenario_say(what);
    }
}

static bool network_health_is(const char *value)
{
    char item[160];

    (void)snprintf(item, sizeof item,
                   "{\"name\":\"device.health.network\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"%s\"}",
                   value);
    for (int poll = 0; poll < STATUS_POLLS; poll++) {
        scenario_console_type("status");
        if (scenario_console_expect(item)) {
            return expect("> ");
        }
        k_msleep(500);
    }
    fail(item);
    return false;
}

/* --- Crux Access in the administrator's name, without the serial console --- */

static bool admin_session(crux_access_session_t *session)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    uint32_t retry_after_ms = 0u;

    if (crux_access_login_password(USER, PASSWORD, strlen(PASSWORD), &origin, session,
                                   &retry_after_ms) != CRUX_ACCESS_OK) {
        fail("a session of the administrator");
        return false;
    }
    return true;
}

/* --- the interface and the listener --- */

static bool parsed(const char *text, struct net_in_addr *address)
{
    return zsock_inet_pton(NET_AF_INET, text, address) == 1;
}

static bool interface_has(const char *text)
{
    struct net_in_addr address;
    struct net_if *found = NULL;

    return parsed(text, &address) && net_if_ipv4_addr_lookup(&address, &found) != NULL &&
           found == net_if_get_default();
}

static bool listener_answers_on(const char *address)
{
    static char response[8192];

    https_use_address(address);
    return https_request("GET", "/", NULL, NULL, response, sizeof response) == 200;
}

/* The interface holds a second address, and a connection to the listener's port on it fails. */
static bool only_the_applied_address_is_served(void)
{
    struct net_if *iface = net_if_get_default();
    struct net_sockaddr_in server = {
        .sin_family = NET_AF_INET,
        .sin_port = net_htons(CONFIG_CRUX_WEB_PORT),
    };

    if (!parsed(UNSERVED_ADDRESS, &server.sin_addr) ||
        net_if_ipv4_addr_add(iface, &server.sin_addr, NET_ADDR_MANUAL, 0u) == NULL) {
        fail("the second address of the interface");
        return false;
    }
    const int sock = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);

    if (sock < 0) {
        fail("a socket");
        return false;
    }
    const int connected = zsock_connect(sock, (const struct net_sockaddr *)&server, sizeof server);

    (void)zsock_close(sock);
    (void)net_if_ipv4_addr_rm(iface, &server.sin_addr);
    return connected != 0;
}

/* The interface holds address and the listener answers there: the line of this boot, or a failure.
 */
static bool address_in_use(const char *address)
{
    char text[128];

    if (!interface_has(address)) {
        fail("the address of the interface");
        return false;
    }
    if (!listener_answers_on(address)) {
        fail("the listener on the applied address");
        return false;
    }
    (void)snprintf(text, sizeof text, "network scenario: the interface and the listener use %s",
                   address);
    scenario_say(text);
    return true;
}

static bool level_is_default(void)
{
    crux_config_value_t value = {0};

    return level_loaded == CRUX_CONFIG_DEFAULT_MISSING &&
           crux_config_read(&level, &value) == CRUX_CONFIG_OK && value.data.u32 == LEVEL_DEFAULT;
}

/* --- the boots --- */

static void boot_1(void)
{
    crux_access_session_t session = {0u};

    if (!setup_first_account() || !address_in_use(DEFAULT_ADDRESS) || !admin_session(&session)) {
        return;
    }
    const crux_access_result_t created = crux_access_account_create(
        session, READER, "read-only", READER_PASSWORD, strlen(READER_PASSWORD));

    crux_access_logout(&session);
    if (created != CRUX_ACCESS_OK) {
        fail("the read-only account");
        return;
    }
    scenario_console_type("logout");
    if (!login(READER, READER_PASSWORD) ||
        !network_shows(DEFAULT_ADDRESS "/24", "none", "default") ||
        !command("network set " SECOND_ADDRESS "/24", "unknown command") ||
        !command("network recover", "unknown command")) {
        return;
    }
    scenario_say("network scenario: the read-only account sees network show only");
    scenario_console_type("logout");
    if (!login(USER, PASSWORD) || !network_set(SECOND_ADDRESS "/24")) {
        return;
    }
    /* No wait for the save here: the restart waits for it. */
    restart("network scenario: an address is set, restart requested");
}

static void boot_2(void)
{
    if (!login(USER, PASSWORD) ||
        !network_shows(SECOND_ADDRESS "/24", SECOND_ADDRESS "/24", "saved") ||
        !address_in_use(SECOND_ADDRESS)) {
        return;
    }
    if (interface_has(DEFAULT_ADDRESS)) {
        fail("the default address is still on the interface");
        return;
    }
    if (!only_the_applied_address_is_served()) {
        fail("the listener also serves another address");
        return;
    }
    scenario_say("network scenario: no other address is served");
    if (!command("network recover", "saved address ignored at the next boot")) {
        return;
    }
    restart("network scenario: recovery saved, restart requested");
}

static void boot_3(void)
{
    static const uint8_t damage[] = {0xffu, 0xffu, 0xffu};

    if (!login(USER, PASSWORD) || !address_in_use(DEFAULT_ADDRESS) ||
        !network_set(THIRD_ADDRESS "/24") || !network_saved()) {
        return;
    }
    if (settings_save_one(ADDRESS_RECORD, damage, sizeof damage) != 0) {
        fail("the damage to the stored address");
        return;
    }
    restart("network scenario: the stored address is damaged, restart requested");
}

static void boot_4(void)
{
    if (!login(USER, PASSWORD) || !address_in_use(DEFAULT_ADDRESS) ||
        !network_health_is("degraded")) {
        return;
    }
    if (!application_started) {
        fail("the application did not start");
        return;
    }
    scenario_say("network scenario: the network is degraded and the application runs");
    if (!network_set(FOURTH_ADDRESS "/24") || !network_saved()) {
        return;
    }
    restart("network scenario: the damaged settings are replaced, restart requested");
}

/* After the settings file is removed and before the accounts are erased, as an open session could:
 * a changed value is refused, a save writes nothing, and the network worker cannot save. */
static void try_to_save(crux_access_session_t session)
{
    crux_config_service_item_t applied = {0};
    crux_config_service_save_report_t report = {0};
    crux_network_settings_t settings = {.prefix_length = 24u};
    char text[128];

    const crux_config_service_result_t updated = crux_config_service_update(
        session, LEVEL_KEY, LEVEL_UNSAVED, strlen(LEVEL_UNSAVED), &applied);
    const crux_config_service_result_t saved = crux_config_service_save(session, &report);

    (void)crux_network_settings_parse_ipv4(SECOND_ADDRESS, strlen(SECOND_ADDRESS),
                                           &settings.address);
    const crux_network_result_t requested = crux_network_settings_request(session, &settings, NULL);

    for (int poll = 0; poll < 20 && crux_network_settings_save_pending(); poll++) {
        k_msleep(POLL_MS);
    }
    (void)snprintf(text, sizeof text,
                   "network scenario: during the reset update=%d save=%d saved=%u network=%d",
                   (int)updated, (int)saved, (unsigned)report.saved, (int)requested);
    scenario_say(text);
    if (updated != CRUX_CONFIG_SERVICE_ERR_NOT_FOUND || report.saved != 0u) {
        fail("a setting changed or was saved during the factory reset");
    }
}

static void boot_5(void)
{
    crux_access_session_t session = {0u};
    crux_config_service_item_t applied = {0};

    if (!login(USER, PASSWORD) || !address_in_use(FOURTH_ADDRESS) || !admin_session(&session)) {
        return;
    }
    if (crux_config_service_update(session, LEVEL_KEY, LEVEL_UNSAVED, strlen(LEVEL_UNSAVED),
                                   &applied) != CRUX_CONFIG_SERVICE_OK) {
        fail("a changed parameter");
        return;
    }
    scenario_console_type("factory reset");
    if (!expect("restart requested")) {
        return;
    }
    scenario_say("network scenario: factory reset requested");
    if (k_sem_take(&settings_removed, K_SECONDS(60)) != 0) {
        fail("the factory reset did not reach the account erase");
        return;
    }
    try_to_save(session);
    k_sem_give(&saves_tried);
}

static void boot_6(void)
{
    if (!setup_first_account() || !address_in_use(DEFAULT_ADDRESS) ||
        !network_shows(DEFAULT_ADDRESS "/24", "none", "default")) {
        return;
    }
    if (!level_is_default()) {
        fail("the parameter came back after the factory reset");
        return;
    }
    scenario_say("network scenario: nothing came back after the factory reset");
    scenario_say("network scenario done");
}

/* --- the boots of an image with DHCP --- */

static void dhcp_boot_1(void)
{
    if (!setup_first_account() || !address_in_use(DEFAULT_ADDRESS) ||
        !command("network set dhcp", "accepted: dhcp applies at the next restart")) {
        return;
    }
    restart("network scenario: DHCP is chosen, restart requested");
}

static void dhcp_boot_2(void)
{
    struct net_in_addr later;

    if (!login(USER, PASSWORD) || !network_shows("none", "dhcp", "saved") ||
        !command("network show", "lease: none, searching") || !network_health_is("degraded")) {
        return;
    }
    if (interface_has(DEFAULT_ADDRESS) || !application_started) {
        fail("an address without a lease, or no application");
        return;
    }
    scenario_say("network scenario: no address, and the application runs");
    /* An address that the interface gets while the listener runs, as a lease gives it. */
    if (!parsed(SECOND_ADDRESS, &later) ||
        net_if_ipv4_addr_add(net_if_get_default(), &later, NET_ADDR_MANUAL, 0u) == NULL ||
        !listener_answers_on(SECOND_ADDRESS)) {
        fail("the listener on a later address");
        return;
    }
    scenario_say("network scenario: the listener answers on an address that comes later");
    if (!command("network recover", "saved address ignored at the next boot")) {
        return;
    }
    restart("network scenario: recovery saved, restart requested");
}

static void dhcp_boot_3(void)
{
    if (!login(USER, PASSWORD) || !address_in_use(DEFAULT_ADDRESS) ||
        !command("network show", "mode: static")) {
        return;
    }
    scenario_say("network scenario done");
}

/* --- the boots of an image with a second interface --- */

#if DT_HAS_CHOSEN(crux_network_port2)

#define PORT2 DT_CHOSEN(crux_network_port2)
#define PORT2_DEFAULT "198.18.0.1"
#define PORT2_ADDRESS "198.18.7.7"

static uint8_t port2_mac[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x02}; /* RFC 7042, documentation */

static void port2_init(struct net_if *iface)
{
    (void)net_if_set_link_addr(iface, port2_mac, sizeof port2_mac, NET_LINK_ETHERNET);
}

static int port2_send(const struct device *dev, struct net_pkt *pkt)
{
    ARG_UNUSED(dev);
    ARG_UNUSED(pkt);
    return 0;
}

static const struct dummy_api port2_api = {.iface_api.init = port2_init, .send = port2_send};

NET_DEVICE_DT_DEFINE(PORT2, NULL, NULL, NULL, NULL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &port2_api,
                     DUMMY_L2, NET_L2_GET_CTX_TYPE(DUMMY_L2), 576);

/* Zephyr's default is the first interface of its list, which the link sorts by name. The settings
 * of the first interface need the loopback interface, so the image says so, as a product does. */
static int choose_default_interface(void)
{
    STRUCT_SECTION_FOREACH(net_if, iface)
    {
        if (net_if_get_device(iface) != DEVICE_DT_GET(PORT2)) {
            net_if_set_default(iface);
            return 0;
        }
    }
    return -ENODEV;
}
SYS_INIT(choose_default_interface, APPLICATION, 0);

static bool port2_has(const char *text)
{
    struct net_in_addr address;
    struct net_if *found = NULL;

    return parsed(text, &address) && net_if_ipv4_addr_lookup(&address, &found) != NULL &&
           net_if_get_device(found) == DEVICE_DT_GET(PORT2);
}

static void second_boot_1(void)
{
    if (!setup_first_account() || !address_in_use(DEFAULT_ADDRESS) ||
        !command("network show", "port2 running: " PORT2_DEFAULT "/24") ||
        !command("network set port2 " SECOND_ADDRESS "/24", "rejected: address subnet_in_use") ||
        !command("network set port2 " PORT2_ADDRESS "/24",
                 "accepted: port2 " PORT2_ADDRESS "/24 applies at the next restart")) {
        return;
    }
    if (!port2_has(PORT2_DEFAULT)) {
        fail("the default address of port 2");
        return;
    }
    /* No wait for the save here: the restart waits for it. */
    restart("network scenario: port 2 is set, restart requested");
}

static void second_boot_2(void)
{
    if (!login(USER, PASSWORD) || !address_in_use(DEFAULT_ADDRESS) ||
        !network_shows(DEFAULT_ADDRESS "/24", "none", "default") ||
        !command("network show", "port2 source: saved")) {
        return;
    }
    if (!port2_has(PORT2_ADDRESS) || port2_has(PORT2_DEFAULT)) {
        fail("the saved address of port 2");
        return;
    }
    if (!command("network recover port2", "saved address of port2 ignored at the next boot")) {
        return;
    }
    restart("network scenario: port 2 is recovered, restart requested");
}

static void second_boot_3(void)
{
    if (!login(USER, PASSWORD) || !address_in_use(DEFAULT_ADDRESS)) {
        return;
    }
    if (!port2_has(PORT2_DEFAULT)) {
        fail("the default address of port 2");
        return;
    }
    scenario_say("network scenario done");
}

#else

static void no_second_boot(void)
{
    fail("no second interface in the devicetree");
}

#define second_boot_1 no_second_boot
#define second_boot_2 no_second_boot
#define second_boot_3 no_second_boot

#endif

int main(void)
{
    static void (*const static_boots[])(void) = {boot_1, boot_2, boot_3, boot_4, boot_5, boot_6};
    static void (*const dhcp_boots[])(void) = {dhcp_boot_1, dhcp_boot_2, dhcp_boot_3};
    static void (*const second_boots[])(void) = {second_boot_1, second_boot_2, second_boot_3};
    void (*const *boots)(void) = static_boots;
    int count = ARRAY_SIZE(static_boots);
    char text[64];

    if (IS_ENABLED(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)) {
        boots = second_boots;
        count = ARRAY_SIZE(second_boots);
    } else if (IS_ENABLED(CONFIG_CRUX_NETWORK_SETTINGS_DHCP)) {
        boots = dhcp_boots;
        count = ARRAY_SIZE(dhcp_boots);
    }
    boot = scenario_boot_number();
    scenario_forward_log();
    (void)snprintf(text, sizeof text, "network scenario boot %d", boot);
    scenario_say(text);
    if (crux_framework_start(&app) != CRUX_FRAMEWORK_OK) {
        fail("the start function");
    }
    if (boot >= 1 && boot <= count) {
        boots[boot - 1]();
    } else {
        fail("more boots than planned");
    }
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
