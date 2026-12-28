/* SPDX-License-Identifier: Apache-2.0 */
/* The syslog output's portable core, over the real queue, with a clock and a server that the test
 * sets. The thread and the locks are covered in tests/logging/zephyr/syslog. */
#include "check.h"
#include "syslog_core.h"

#include <stdlib.h>
#include <string.h>

static uint8_t storage[2048];
static crux_log_queue_t queue;
static crux_syslog_core_t core;
static crux_syslog_target_t target;

static uint64_t now_ms;
static bool wall_set;
static uint32_t random_value;
static bool panicked;

static crux_syslog_error_t open_result;
static crux_syslog_error_t send_result;
static bool panic_in_call;
static unsigned opens, closes;
static bool connection_open;
static char server[8192]; /* What the server got. */
static size_t server_used;

static uint64_t up_ms(void)
{
    return now_ms;
}

static bool wall(crux_syslog_wall_t *out)
{
    out->wall_ms = INT64_C(1766532000000) + (int64_t)now_ms;
    out->synchronized = true;
    return wall_set;
}

static uint32_t random_number(void)
{
    return random_value;
}

static bool take(crux_log_record_t *record, char *text, size_t capacity, size_t *length)
{
    return crux_log_queue_get_record(&queue, record, text, capacity, length);
}

static bool halted(void)
{
    return panicked;
}

static crux_syslog_error_t open_connection(const crux_syslog_target_t *to, uint8_t host[4])
{
    static const uint8_t own[4] = {192, 0, 2, 17};
    CHECK(!connection_open && !panicked && to->port == 6514);
    ++opens;
    panicked = panic_in_call;
    if (open_result == CRUX_SYSLOG_ERROR_NONE) {
        connection_open = true;
        memcpy(host, own, sizeof(own));
    }
    return open_result;
}

static crux_syslog_error_t send_frame(const void *data, size_t length)
{
    CHECK(connection_open && !panicked);
    panicked = panic_in_call;
    if (send_result != CRUX_SYSLOG_ERROR_NONE) {
        return send_result;
    }
    CHECK(server_used + length < sizeof(server));
    memcpy(&server[server_used], data, length);
    server_used += length;
    server[server_used] = '\0';
    return CRUX_SYSLOG_ERROR_NONE;
}

static void close_connection(void)
{
    CHECK(connection_open && !panicked);
    connection_open = false;
    ++closes;
}

static const crux_syslog_ports_t ports = {
    .up_ms = up_ms,
    .wall = wall,
    .to_utc = crux_realtime_to_utc,
    .random = random_number,
    .take = take,
    .halted = halted,
    .open = open_connection,
    .send = send_frame,
    .close = close_connection,
};

static bool log_text(const char *text)
{
    const crux_log_record_t record = {
        .up_ms = now_ms, .source = "crux.network", .level = (uint8_t)CRUX_LOG_INFO};
    return crux_log_queue_put_record(&queue, &record, text, strlen(text));
}

static const crux_syslog_fingerprint_t fingerprints[2] = {{{1}}, {{2}}};
static const uint8_t der[3] = {0x30, 0x01, 0x00};
static const crux_syslog_certificate_t authorities[2] = {{der, sizeof(der)}, {der, 2}};

static crux_syslog_config_t by_fingerprint(void)
{
    return (crux_syslog_config_t){.address = {198, 51, 100, 5},
                                  .port = CRUX_SYSLOG_DEFAULT_PORT,
                                  .fingerprints = fingerprints,
                                  .fingerprint_count = 1};
}

static crux_syslog_config_t by_authority(void)
{
    return (crux_syslog_config_t){.address = {198, 51, 100, 5},
                                  .port = CRUX_SYSLOG_DEFAULT_PORT,
                                  .server_name = "syslog.example.com",
                                  .authorities = authorities,
                                  .authority_count = 2};
}

static void boot(const crux_syslog_config_t *config)
{
    memset(&core, 0, sizeof(core));
    CHECK(crux_log_queue_init(&queue, storage, sizeof(storage)));
    now_ms = 1000;
    wall_set = false;
    random_value = 20; /* No variation. */
    panicked = panic_in_call = connection_open = false;
    open_result = send_result = CRUX_SYSLOG_ERROR_NONE;
    opens = closes = 0;
    server_used = 0;
    server[0] = '\0';
    CHECK(crux_syslog_target_set(&target, config));
}

static void begin(void)
{
    const crux_syslog_config_t config = by_fingerprint();
    boot(&config);
    crux_syslog_core_start(&core, &ports, &target);
}

/* Steps until the core wants to wait, and returns for how long. */
static uint32_t run(void)
{
    for (unsigned steps = 0; steps < 100u; ++steps) {
        uint32_t wait = crux_syslog_core_step(&core);
        if (wait != 0u) {
            return wait;
        }
    }
    return 0;
}

static unsigned count_of(const char *part)
{
    unsigned count = 0;
    for (const char *at = server; (at = strstr(at, part)) != NULL; ++at) {
        ++count;
    }
    return count;
}

/* Which number the server got with this text, or 0. */
static unsigned long number_of(const char *text)
{
    const char *at = strstr(server, text);
    static const char name[] = "sequenceId=\"";
    if (at == NULL) {
        return 0;
    }
    while (at > server && strncmp(at, name, sizeof(name) - 1u) != 0) {
        --at;
    }
    return strtoul(at + sizeof(name) - 1u, NULL, 10);
}

/* A refused configuration must leave the target as it is, also its bytes between the members. */
static bool set(const crux_syslog_config_t *config)
{
    unsigned char before[sizeof(target)];
    unsigned char after[sizeof(target)];
    memcpy(before, &target, sizeof(target));
    bool valid = crux_syslog_target_set(&target, config);
    memcpy(after, &target, sizeof(target));
    CHECK(valid || memcmp(before, after, sizeof(after)) == 0);
    return valid;
}

static void test_no_connection_without_a_check_of_the_server(void)
{
    crux_syslog_config_t config = by_fingerprint();
    CHECK(set(&config));
    config.fingerprint_count = 2;
    CHECK(set(&config) && target.fingerprints[1].bytes[0] == 2);
    config.fingerprint_count = 3;
    CHECK(!set(&config));
    config.fingerprint_count = 0;
    CHECK(!set(&config));
    config = by_fingerprint();
    config.fingerprints = NULL;
    CHECK(!set(&config));
    config = by_authority();
    CHECK(set(&config) && strcmp(target.server_name, "syslog.example.com") == 0);
    config.authorities = NULL;
    CHECK(!set(&config));
    config = by_authority();
    config.authority_count = 3;
    CHECK(!set(&config));
    config = by_authority();
    config.server_name = NULL;
    CHECK(!set(&config));
    config.server_name = "";
    CHECK(!set(&config));
    /* Both kinds of trust. */
    config = by_authority();
    config.fingerprints = fingerprints;
    config.fingerprint_count = 1;
    CHECK(!set(&config));
    static const crux_syslog_certificate_t empty[2] = {{der, sizeof(der)}, {der, 0}};
    static const crux_syslog_certificate_t missing[1] = {{NULL, 5}};
    config = by_authority();
    config.authorities = empty;
    CHECK(!set(&config));
    config.authorities = missing;
    config.authority_count = 1;
    CHECK(!set(&config));
}

static void test_address_and_name_are_checked(void)
{
    CHECK(!crux_syslog_target_set(&target, NULL));
    crux_syslog_config_t config = by_fingerprint();
    config.port = 0;
    CHECK(!set(&config));
    config = by_fingerprint();
    memset(config.address, 0, sizeof(config.address));
    CHECK(!set(&config));
    char name[CRUX_SYSLOG_SERVER_NAME_MAX + 2];
    memset(name, 'n', sizeof(name));
    name[CRUX_SYSLOG_SERVER_NAME_MAX] = '\0';
    config = by_fingerprint();
    config.server_name = name;
    CHECK(set(&config) && strcmp(target.server_name, name) == 0);
    name[CRUX_SYSLOG_SERVER_NAME_MAX] = 'n';
    name[CRUX_SYSLOG_SERVER_NAME_MAX + 1] = '\0';
    CHECK(!set(&config));
    config.server_name = "a b";
    CHECK(!set(&config));
    config.server_name = "a\n";
    CHECK(!set(&config));
}

static void test_waiting_and_new_messages_are_sent(void)
{
    const crux_syslog_config_t config = by_fingerprint();
    boot(&config);
    CHECK(log_text("before the start"));
    CHECK(crux_syslog_core_step(&core) == CRUX_SYSLOG_WAIT_FOREVER && opens == 0u);
    crux_syslog_core_start(&core, &ports, &target);
    CHECK(core.state == CRUX_SYSLOG_WAITING);
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(core.state == CRUX_SYSLOG_CONNECTED && opens == 1u);
    CHECK(strstr(server, " - 192.0.2.17 crux.network - - ") != NULL);
    CHECK(number_of("before the start") == 1u);
    now_ms += 5000;
    wall_set = true;
    CHECK(log_text("later"));
    now_ms += 1500; /* The time is that of the message, not of the sending. */
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && number_of("later") == 2u);
    CHECK(strstr(server, " 2025-12-23T23:20:06.000Z ") != NULL);
    CHECK(core.sent == 2u && opens == 1u && closes == 0u);
}

static void test_dropped_messages_leave_a_gap(void)
{
    begin();
    CHECK(log_text("one"));
    crux_log_queue_add_dropped(&queue, 12);
    CHECK(log_text("after"));
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(number_of("one") == 1u && number_of("after") == 14u);
    /* The notice is a warning without a number, so that the gap keeps its size. */
    CHECK(strstr(server, "<132>1 - 192.0.2.17 crux_syslog - - ") != NULL);
    CHECK(strstr(server, "[meta sysUpTime=\"100\"] --- 12 log messages dropped ---") != NULL);
    CHECK(core.sent == 2u);
}

static void test_the_number_wraps_to_one(void)
{
    begin();
    core.sequence = CRUX_SYSLOG_SEQUENCE_MAX - 1u;
    CHECK(log_text("last") && log_text("first"));
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(number_of("last") == CRUX_SYSLOG_SEQUENCE_MAX && number_of("first") == 1u);
    core.sequence = CRUX_SYSLOG_SEQUENCE_MAX;
    crux_log_queue_add_dropped(&queue, UINT32_MAX); /* Twice around, and one more. */
    CHECK(log_text("around"));
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && number_of("around") == 2u);
}

static void test_a_failed_message_is_sent_again(void)
{
    begin();
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(log_text("kept") && log_text("next"));
    send_result = CRUX_SYSLOG_ERROR_TIMEOUT;
    CHECK(run() == CRUX_SYSLOG_RETRY_MIN_MS);
    CHECK(core.state == CRUX_SYSLOG_FAILED && core.error == CRUX_SYSLOG_ERROR_TIMEOUT);
    CHECK(closes == 1u && core.sent == 0u);
    send_result = CRUX_SYSLOG_ERROR_NONE;
    CHECK(run() == CRUX_SYSLOG_RETRY_MIN_MS && opens == 1u); /* Not before the time. */
    now_ms += CRUX_SYSLOG_RETRY_MIN_MS;
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && opens == 2u);
    CHECK(core.state == CRUX_SYSLOG_CONNECTED && core.error == CRUX_SYSLOG_ERROR_NONE);
    CHECK(count_of("kept") == 1u && number_of("kept") == 1u && number_of("next") == 2u);
    CHECK(core.sent == 2u);
}

static void test_the_wait_grows_to_its_limit(void)
{
    static const uint32_t waits[] = {5000, 10000, 20000, 40000, 80000, 160000, 300000, 300000};
    begin();
    open_result = CRUX_SYSLOG_ERROR_CERTIFICATE;
    for (size_t index = 0; index < sizeof(waits) / sizeof(waits[0]); ++index) {
        CHECK(run() == waits[index]);
        CHECK(core.state == CRUX_SYSLOG_FAILED && core.error == CRUX_SYSLOG_ERROR_CERTIFICATE);
        now_ms += waits[index];
    }
    CHECK(opens == 8u && closes == 0u && server_used == 0u);
    random_value = 0;
    CHECK(run() == 240000u);
    now_ms += 240000u;
    random_value = 40;
    CHECK(run() == 360000u);
    now_ms += 360000u;
    random_value = UINT32_MAX; /* Any number keeps within 20 %. */
    uint32_t wait = run();
    CHECK(wait >= 240000u && wait <= 360000u);
}

/* A server that accepts and then closes must not be asked every five seconds for ever. */
static void test_only_a_lasting_connection_shortens_the_wait(void)
{
    begin();
    open_result = CRUX_SYSLOG_ERROR_NETWORK;
    CHECK(run() == 5000u);
    now_ms += 5000u;
    open_result = CRUX_SYSLOG_ERROR_NONE;
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    now_ms += CRUX_SYSLOG_STABLE_MS - 1u;
    CHECK(log_text("x"));
    send_result = CRUX_SYSLOG_ERROR_CLOSED;
    CHECK(run() == 10000u);
    now_ms += 10000u;
    send_result = CRUX_SYSLOG_ERROR_NONE;
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    now_ms += CRUX_SYSLOG_STABLE_MS;
    CHECK(log_text("y"));
    send_result = CRUX_SYSLOG_ERROR_CLOSED;
    CHECK(run() == 5000u);
}

static void test_authorities_wait_for_the_clock(void)
{
    const crux_syslog_config_t config = by_authority();
    boot(&config);
    crux_syslog_core_start(&core, &ports, &target);
    for (unsigned count = 0; count < 5u; ++count) {
        CHECK(run() == CRUX_SYSLOG_CLOCK_MS && opens == 0u);
        CHECK(core.state == CRUX_SYSLOG_WAITING && core.error == CRUX_SYSLOG_ERROR_NO_CLOCK);
        now_ms += CRUX_SYSLOG_CLOCK_MS;
    }
    wall_set = true;
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(core.state == CRUX_SYSLOG_CONNECTED && core.error == CRUX_SYSLOG_ERROR_NONE);
}

static void test_stop_keeps_what_was_not_sent(void)
{
    begin();
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(log_text("kept"));
    send_result = CRUX_SYSLOG_ERROR_CLOSED;
    CHECK(run() == 5000u && closes == 1u);
    crux_syslog_core_stop(&core);
    CHECK(core.state == CRUX_SYSLOG_OFF && core.error == CRUX_SYSLOG_ERROR_NONE && closes == 1u);
    CHECK(crux_syslog_core_step(&core) == CRUX_SYSLOG_WAIT_FOREVER);
    send_result = CRUX_SYSLOG_ERROR_NONE;
    crux_syslog_core_start(&core, &ports, &target); /* At once, not after the wait. */
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && number_of("kept") == 1u);
    crux_syslog_core_stop(&core);
    CHECK(closes == 2u && !connection_open);
    crux_syslog_core_stop(&core);
    CHECK(closes == 2u);
}

/* The fake refuses every network call after the panic. */
static void test_no_network_call_after_a_panic(void)
{
    begin();
    panic_in_call = true;
    CHECK(log_text("x"));
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && core.state == CRUX_SYSLOG_OFF && opens == 1u);
    begin();
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(log_text("x"));
    panic_in_call = true;
    send_result = CRUX_SYSLOG_ERROR_CLOSED;
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && core.state == CRUX_SYSLOG_OFF && closes == 0u);
    begin();
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    CHECK(log_text("x"));
    panicked = true;
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER && server_used == 0u);
    begin();
    CHECK(run() == CRUX_SYSLOG_WAIT_FOREVER);
    panicked = true;
    crux_syslog_core_stop(&core);
    CHECK(core.state == CRUX_SYSLOG_OFF && closes == 0u);
}

int main(void)
{
    (void)setvbuf(stdout, NULL, _IONBF, 0);
    test_no_connection_without_a_check_of_the_server();
    test_address_and_name_are_checked();
    test_waiting_and_new_messages_are_sent();
    test_dropped_messages_leave_a_gap();
    test_the_number_wraps_to_one();
    test_a_failed_message_is_sent_again();
    test_the_wait_grows_to_its_limit();
    test_only_a_lasting_connection_shortens_the_wait();
    test_authorities_wait_for_the_clock();
    test_stop_keeps_what_was_not_sent();
    test_no_network_call_after_a_panic();
    printf("syslog_core: %u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
