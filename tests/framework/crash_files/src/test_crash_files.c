/* SPDX-License-Identifier: Apache-2.0 */

/* The crash records as files on native_sim. One run, four boots, on LittleFS over the flash
 * simulator, whose file on the host keeps the volume across the restarts. Each boot prints what the
 * console harness of testcase.yaml matches:
 *
 *   1. No record is stored. The scenario writes one to the retained memory and restarts.
 *   2. The storage worker stores it. The administrator reads the files over the File service and
 *      sees the record with crash list. The read-only account has neither. crash clear removes the
 *      files and erases the RAM. The scenario writes another record and causes a fatal error.
 *   3. That fault leads to safe mode, where the record is stored too. A factory reset follows.
 *   4. No file and nothing in the RAM is left.
 *
 * The record is built here byte by byte, in the layout that scripts/crash_dump.py reads, and not
 * with the framework's own code, so that a change of the stored format fails this scenario.
 *
 * What this scenario cannot show: the dump of a real fault, for which native_sim has no core dump,
 * and that the RAM of a board keeps the record over a reset. The retained memory here is a test
 * driver (../common/retained_env.c). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/file_service.h>
#include <crux/security_event.h>
#include <crux_access_adapter.h>

#include <zephyr/device.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>

#include "scenario.h"

#define USER "operator"
#define READER "reader"
#define AREA "crashes"

/* The passwords of this test application. None has a meaning outside it. */
#define USER_PASSWORD "crash scenario password"
#define READER_PASSWORD "crash scenario reader password"

/* The layout of the record. */
#define RECORD_SIZE 2048u
#define CAUSE_AT 64u
#define CAUSE_SIZE 276u
#define DUMP_AT 512u
#define DUMP_SIZE 700u
#define STORED_SIZE (DUMP_AT + DUMP_SIZE)

#define POLLS 300
#define POLL_MS 100

static const struct device *const ram = DEVICE_DT_GET(DT_NODELABEL(crux_framework_crash));
static uint8_t record[RECORD_SIZE];
static uint8_t content[RECORD_SIZE];
static crux_access_session_t admin;

static void fail(const char *what)
{
    char text[200];

    (void)snprintf(text, sizeof text, "crash scenario FAILED: %s", what);
    scenario_say(text);
    k_sleep(K_FOREVER);
}

static void require(bool holds, const char *what)
{
    if (!holds) {
        fail(what);
    }
}

static void expect(const char *text)
{
    require(scenario_console_expect(text), text);
}

/* --- the application, which does nothing --- */

static int app_init(crux_app_context_t *context)
{
    (void)context;
    return 0;
}

static int app_start(crux_app_context_t *context)
{
    (void)context;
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

/* --- the record --- */

static void put_head(size_t at, const char mark[4], uint32_t length, uint32_t checksum)
{
    memcpy(&record[at], mark, 4u);
    sys_put_le32(length, &record[at + 4u]);
    sys_put_le32(checksum, &record[at + 8u]);
}

/* A cause and a dump as a fault of this place would leave them. */
static void write_record(uint32_t pc, uint32_t sequence)
{
    memset(record, 0, sizeof record);
    sys_put_le32(25u, &record[CAUSE_AT]);           /* reason */
    sys_put_le32(6023u, &record[CAUSE_AT + 4u]);    /* uptime in milliseconds */
    sys_put_le32(sequence, &record[CAUSE_AT + 8u]); /* number of the fault */
    sys_put_le32(1u, &record[CAUSE_AT + 12u]);      /* the registers are valid */
    sys_put_le32(pc, &record[CAUSE_AT + 16u + 6u * 4u]);
    (void)strcpy((char *)&record[CAUSE_AT + 84u], "scenario");
    (void)strcpy((char *)&record[CAUSE_AT + 116u], "scenario-image");
    for (size_t index = 0u; index < DUMP_SIZE; index++) {
        record[DUMP_AT + index] = (uint8_t)(index * 7u + sequence);
    }
    memcpy(record, "CRD1", 4u);
    put_head(4u, "CAUS", CAUSE_SIZE, crc32_ieee(&record[CAUSE_AT], CAUSE_SIZE));
    sys_put_le32(DUMP_SIZE, &record[40]);
    put_head(28u, "DUMP", DUMP_SIZE,
             crc32_ieee_update(crc32_ieee(&record[40], 4u), &record[DUMP_AT], DUMP_SIZE));
    require(retained_mem_write(ram, 0, record, sizeof record) == 0, "the write of the record");
}

static bool ram_is_blank(void)
{
    require(retained_mem_read(ram, 0, content, sizeof content) == 0, "a read of the RAM");
    for (size_t index = 0u; index < sizeof content; index++) {
        if (content[index] != 0u) {
            return false;
        }
    }
    return true;
}

/* --- the serial command line --- */

static void login(const char *user, const char *password)
{
    expect("login: ");
    scenario_console_type(user);
    expect("password: ");
    scenario_console_type(password);
    expect("> ");
}

static void setup_first_account(void)
{
    expect("login: ");
    scenario_console_type("!setup");
    expect("new user: ");
    scenario_console_type(USER);
    expect("password: ");
    scenario_console_type(USER_PASSWORD);
    expect("repeat: ");
    scenario_console_type(USER_PASSWORD);
    expect("account created");
}

/* Type a command and wait for its answer and the next prompt. */
static void command(const char *line, const char *answer)
{
    scenario_console_type(line);
    expect(answer);
    expect("> ");
}

/* --- Crux Access and the files --- */

static crux_access_session_t session_of(const char *user, const char *password)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    require(crux_access_login_password(user, password, strlen(password), &origin, &session,
                                       &retry_after_ms) == CRUX_ACCESS_OK,
            "a session");
    return session;
}

/* Read a file of the area into content. False while it is not there. */
static bool read_file(const char *name, size_t *length)
{
    crux_file_service_transfer_t *file = NULL;
    size_t got = 1u;

    *length = 0u;
    if (crux_file_service_open(admin, AREA, name, CRUX_FILE_SERVICE_OPEN_READ, 0u, &file) !=
        CRUX_FILE_SERVICE_OK) {
        return false;
    }
    while (got > 0u && *length < sizeof content) {
        require(crux_file_service_read(admin, file, *length, &content[*length],
                                       sizeof content - *length, &got) == CRUX_FILE_SERVICE_OK,
                "a read of a file");
        *length += got;
    }
    (void)crux_file_service_close(&file);
    return true;
}

static void wait_for_the_store(void)
{
    static const char first[] = "crux crash record 1\nreason=25 pc=0x";
    size_t length = 0u;

    for (int poll = 0; poll < POLLS && !read_file("crash-1.txt", &length); poll++) {
        k_msleep(POLL_MS);
    }
    require(length > sizeof first && memcmp(content, first, sizeof first - 1u) == 0,
            "the text of the record");
}

static void the_files_are_the_record(void)
{
    size_t length = 0u;

    require(read_file("crash-1.bin", &length) && length == STORED_SIZE, "the stored record");
    /* The word at 44 counts the starts that began to store it. */
    require(memcmp(content, record, 44u) == 0 &&
                memcmp(&content[CAUSE_AT], &record[CAUSE_AT], STORED_SIZE - CAUSE_AT) == 0,
            "the bytes of the record");
}

/* Wait until the drain has written every security event to the log. */
static void drain_events(void)
{
    for (int poll = 0; poll < POLLS; poll++) {
        crux_security_event_stats_t stats;

        if (crux_security_event_get_stats(&stats) == CRUX_OK &&
            (int32_t)(stats.delivered + stats.log_errors - stats.emitted) >= 0) {
            return;
        }
        k_msleep(10);
    }
    fail("the security events to drain");
}

/* --- the boots --- */

static void boot_1(void)
{
    setup_first_account();
    login(USER, USER_PASSWORD);
    admin = session_of(USER, USER_PASSWORD);
    require(crux_access_account_create(admin, READER, "read-only", READER_PASSWORD,
                                       strlen(READER_PASSWORD)) == CRUX_ACCESS_OK,
            "the read-only account");
    command("crash list", "no crash records");
    scenario_say("crash scenario: no record yet");
    write_record(0x1000u, 1u);
    scenario_console_type("reboot");
    expect("restart requested");
}

static void the_reader_is_kept_out(void)
{
    crux_access_session_t reader = session_of(READER, READER_PASSWORD);
    crux_file_service_dir_t *dir = NULL;

    require(crux_file_service_dir_open(reader, AREA, &dir) == CRUX_FILE_SERVICE_ERR_NOT_FOUND,
            "the read-only account lists the crash records");
    crux_access_logout(&reader);
    login(READER, READER_PASSWORD);
    command("crash list", "unknown command");
    command("crash clear", "unknown command");
    scenario_console_type("logout");
    scenario_say("crash scenario: the read-only account has no command and no file");
}

static void boot_2(void)
{
    admin = session_of(USER, USER_PASSWORD);
    require(retained_mem_read(ram, 0, record, sizeof record) == 0, "the record after the restart");
    wait_for_the_store();
    the_files_are_the_record();
    scenario_say("crash scenario: the files are the record in RAM");
    the_reader_is_kept_out();

    login(USER, USER_PASSWORD);
    scenario_console_type("crash list");
    expect("crash-1.bin 1212 bytes");
    expect("reason=25 pc=0x00001000");
    expect("> ");
    command("crash clear", "crash files removed: 2");
    command("crash list", "no crash records");
    require(ram_is_blank(), "a record in RAM after the clear");
    drain_events(); /* the fault below would lose the event of the clear */
    scenario_say("crash scenario: crash clear removed the files and the RAM");

    write_record(0x2000u, 2u);
    k_oops();
}

static void boot_3(void)
{
    admin = session_of(USER, USER_PASSWORD);
    require(retained_mem_read(ram, 0, record, sizeof record) == 0, "the record after the fault");
    wait_for_the_store();
    the_files_are_the_record();
    scenario_say("crash scenario: stored in safe mode");
    login(USER, USER_PASSWORD);
    scenario_say("crash scenario: factory reset requested");
    scenario_console_type("factory reset");
    expect("restart requested");
}

static void boot_4(void)
{
    require(ram_is_blank(), "a record in RAM after the factory reset");
    setup_first_account();
    login(USER, USER_PASSWORD);
    command("crash list", "no crash records");
    scenario_say("crash scenario: the factory reset removed the files and the RAM");
    scenario_say("crash scenario done");
}

int main(void)
{
    static void (*const boots[])(void) = {boot_1, boot_2, boot_3, boot_4};
    const int boot = scenario_boot_number();
    char text[64];

    scenario_forward_log();
    (void)snprintf(text, sizeof text, "crash scenario boot %d", boot);
    scenario_say(text);
    require(crux_framework_start(&app) == CRUX_FRAMEWORK_OK, "the start function");
    require(boot >= 1 && boot <= (int)ARRAY_SIZE(boots), "more boots than planned");
    boots[boot - 1]();
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
