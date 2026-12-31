/* SPDX-License-Identifier: Apache-2.0 */

/* The file log of the framework on native_sim. One run, six boots, on LittleFS over the flash
 * simulator, whose file on the host keeps the volume across the restarts. Each boot prints what the
 * console harness of testcase.yaml matches, in order:
 *
 *   1. The files hold the log from its first line on, from before the mount. The read-only account
 *      sees log status and no other log command, and only the administrator may read the files. The
 *      scenario has used passwords and a key whose values it knows, and none of them is in the
 *      files. While a write to the medium takes longer than the watchdog's timeout, the console
 *      goes on. The administrator turns the file log off and sets its level.
 *   2. Both settings survived. A clear leaves a file that is being read, and the next one removes
 *      it.
 *   3. A line logged just before the planned restart is in the files. A write to the medium then
 *      never ends: the console and the application's thread go on, and the reset comes from the
 *      framework's storage worker, which waits for the same volume.
 *   4. What was written before the hang is there, and so are the lines that the hang kept out of
 * the files: they were in RAM that the reset did not clear, and stand before this start. While a
 * write hangs again, log status answers, and a factory reset gives up before it removes anything.
 * Its restart goes on.
 *   5. The account and the files are still there. The factory reset now removes them.
 *   6. The files hold this start only, and the settings have their defaults.
 *
 * What this scenario cannot show: a real medium, its timing or its wear, and a power cut inside a
 * write, which the scenario persistent_volume covers on the eMMC model. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <crux/access.h>
#include <crux/app.h>
#include <crux/file_service.h>
#include <crux/log_file.h>
#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux_access_adapter.h>

#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/atomic.h>

#include "scenario.h"

#define USER "operator"
#define READER "reader"
#define AREA "logs"

/* The known secrets of this test application. None has a meaning outside it. */
#define FIRST_PASSWORD "log scenario first password"
#define SECOND_PASSWORD "log scenario second password"
#define READER_PASSWORD "log scenario reader password"
#define WRONG_PASSWORD "log scenario wrong password"
#define PASSWORD_AS_NAME "log-scenario-password-as-name"
#define KEY_BYTE 0xDEu

#define MARKER_SLOW "log scenario marker: logged during the write"
#define MARKER_LAST "log scenario marker: just before the planned restart"
#define MARKER_KEPT "log scenario marker: written before the hang"
#define MARKER_HANGS "log scenario marker: logged while the medium hangs"

#define WRITTEN_MS 20000u
#define POLLS 100
#define POLL_MS 100
#define SLOW_WRITE_MS 5000

static char content[CONFIG_CRUX_LOG_FILE_FILES * CONFIG_CRUX_LOG_FILE_FILE_BYTES + 1];
static size_t content_length;
static crux_access_session_t admin;

static void fail(const char *what)
{
    char text[200];

    (void)snprintf(text, sizeof text, "log scenario FAILED: %s", what);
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

/* --- the application, whose thread uses no file --- */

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

/* --- the medium --- */

enum { MEDIUM_WORKS = 0, MEDIUM_IS_SLOW, MEDIUM_HANGS };
static atomic_t medium;
static atomic_t writing;

int __real_flash_area_write(const struct flash_area *fa, off_t off, const void *src, size_t len);
int __wrap_flash_area_write(const struct flash_area *fa, off_t off, const void *src, size_t len);

int __wrap_flash_area_write(const struct flash_area *fa, off_t off, const void *src, size_t len)
{
    if (atomic_get(&medium) != MEDIUM_WORKS) {
        atomic_set(&writing, 1);
        if (atomic_get(&medium) == MEDIUM_HANGS) {
            k_sleep(K_FOREVER);
        }
        atomic_set(&medium, MEDIUM_WORKS);
        k_msleep(SLOW_WRITE_MS);
        atomic_set(&writing, 0);
    }
    return __real_flash_area_write(fa, off, src, len);
}

/* The next write of the file log reaches the medium in this mode. */
static void hold_the_next_write(int mode)
{
    atomic_set(&medium, mode);
    (void)crux_log_file_sync(200u);
    for (int poll = 0; poll < POLLS && atomic_get(&writing) == 0; poll++) {
        k_msleep(POLL_MS);
    }
    require(atomic_get(&writing) != 0, "no write reached the medium");
}

/* --- the serial command line --- */

static void login(const char *user, const char *password)
{
    expect("login: ");
    scenario_console_type(user);
    expect("password: ");
    scenario_console_type(password);
}

static void setup_first_account(void)
{
    expect("login: ");
    scenario_console_type("!setup");
    expect("new user: ");
    scenario_console_type(USER);
    expect("password: ");
    scenario_console_type(FIRST_PASSWORD);
    expect("repeat: ");
    scenario_console_type(FIRST_PASSWORD);
    expect("account created");
}

/* Type a command and wait for its answer and the next prompt. */
static void command(const char *line, const char *answer)
{
    scenario_console_type(line);
    expect(answer);
    expect("> ");
}

static void restart(const char *what)
{
    scenario_console_type("reboot");
    expect("restart requested");
    scenario_say(what);
}

/* --- Crux Access and the log files --- */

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

/* Read all of the area through the File service, one file after the other, into content. */
static void read_files(void)
{
    crux_file_service_dir_t *dir = NULL;
    char name[64];
    crux_file_info_t info;
    bool end = false;

    content_length = 0u;
    require(crux_file_service_dir_open(admin, AREA, &dir) == CRUX_FILE_SERVICE_OK,
            "the listing of the log files");
    while (crux_file_service_dir_read(admin, dir, name, sizeof name, &info, &end) ==
               CRUX_FILE_SERVICE_OK &&
           !end) {
        crux_file_service_transfer_t *file = NULL;
        uint64_t at = 0u;
        size_t got = 0u;

        require(crux_file_service_open(admin, AREA, name, CRUX_FILE_SERVICE_OPEN_READ, 0u, &file) ==
                    CRUX_FILE_SERVICE_OK,
                "a log file");
        do {
            require(content_length < sizeof content - 1u, "the log files exceed their limit");
            require(crux_file_service_read(admin, file, at, &content[content_length],
                                           sizeof content - 1u - content_length,
                                           &got) == CRUX_FILE_SERVICE_OK,
                    "a read of a log file");
            at += got;
            content_length += got;
        } while (got > 0u && at < info.size);
        (void)crux_file_service_close(&file);
    }
    (void)crux_file_service_dir_close(&dir);
    require(end, "the end of the listing");
    content[content_length] = '\0';
}

static bool holds(const void *bytes, size_t length)
{
    const char *const wanted = bytes;

    for (size_t at = 0u; at + length <= content_length; at++) {
        if (memcmp(&content[at], wanted, length) == 0) {
            return true;
        }
    }
    return false;
}

static bool holds_text(const char *text)
{
    return holds(text, strlen(text));
}

/* Everything that was logged so far is in the files, which are then read. */
static void write_and_read(void)
{
    require(crux_log_file_sync(WRITTEN_MS) == CRUX_OK, "the write of the waiting lines");
    read_files();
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

/* --- boot 1 --- */

/* An SSH public key of a type that Access takes, with known bytes. */
static size_t known_key(uint8_t key[64])
{
    static const uint8_t head[] = {0u,  0u,  0u,  0x0bu, 's', 's', 'h', '-', 'e',  'd',
                                   '2', '5', '5', '1',   '9', 0u,  0u,  0u,  0x20u};

    memcpy(key, head, sizeof head);
    memset(&key[sizeof head], KEY_BYTE, 32u);
    return sizeof head + 32u;
}

/* Log in, change a password, install a key and type a password in the wrong place. */
static void use_the_secrets(void)
{
    uint8_t key[64];
    const size_t key_length = known_key(key);

    setup_first_account();
    login(USER, WRONG_PASSWORD);
    expect("login failed");
    login(PASSWORD_AS_NAME, WRONG_PASSWORD);
    expect("login failed");
    login(USER, FIRST_PASSWORD);
    expect("> ");
    scenario_console_type("passwd");
    expect("current password: ");
    scenario_console_type(FIRST_PASSWORD);
    expect("new password: ");
    scenario_console_type(SECOND_PASSWORD);
    expect("repeat: ");
    scenario_console_type(SECOND_PASSWORD);
    expect("password changed");
    expect("> ");
    scenario_console_type("logout");

    admin = session_of(USER, SECOND_PASSWORD);
    require(crux_access_account_create(admin, READER, "read-only", READER_PASSWORD,
                                       strlen(READER_PASSWORD)) == CRUX_ACCESS_OK,
            "the read-only account");
    require(crux_access_account_add_key(admin, READER, key, key_length) == CRUX_ACCESS_OK,
            "the key of the read-only account");
}

static void no_secret_is_in_the_files(void)
{
    static const char *const secrets[] = {
        FIRST_PASSWORD,
        SECOND_PASSWORD,
        READER_PASSWORD,
        WRONG_PASSWORD,
        PASSWORD_AS_NAME,
        /* The key bytes as base64, where each group of three gives the same text, and as
         * hexadecimal. */
        "3t7e3t7e",
        "dededede",
        "DEDEDEDE",
    };
    uint8_t raw[8];

    memset(raw, KEY_BYTE, sizeof raw);
    drain_events();
    write_and_read();
    /* The files do hold what happened, so the search below looks in the right place. */
    require(holds_text("access.provisioned") && holds_text("access.login_failed") &&
                holds_text("access.key_added"),
            "the events of the accounts in the files");
    for (size_t index = 0u; index < ARRAY_SIZE(secrets); index++) {
        require(!holds_text(secrets[index]), "a known secret is in the files");
    }
    require(!holds(raw, sizeof raw), "the key is in the files");
    scenario_say("log scenario: no known secret is in the files");
}

static void the_reader_is_kept_out(void)
{
    crux_file_service_dir_t *dir = NULL;
    crux_access_session_t reader;

    login(READER, READER_PASSWORD);
    expect("> ");
    scenario_console_type("log status");
    expect("file log: running");
    expect("level: info");
    expect("files: ");
    expect("> ");
    command("log file off", "unknown command");
    command("log file clear", "unknown command");
    scenario_console_type("logout");
    scenario_say("log scenario: the read-only account sees log status only");

    reader = session_of(READER, READER_PASSWORD);
    require(crux_file_service_dir_open(reader, AREA, &dir) == CRUX_FILE_SERVICE_ERR_NOT_FOUND,
            "the read-only account lists the log files");
    crux_access_logout(&reader);
    read_files();
    require(content_length > 0u, "the administrator reads no log file");
    scenario_say("log scenario: only the administrator reads the files");
}

static void boot_1(void)
{
    use_the_secrets();
    write_and_read();
    require(strncmp(content, "up=", 3u) == 0 && holds_text(" boot 0 ") && holds_text(" crux ") &&
                holds_text("boot class=") && !holds_text("messages dropped"),
            "the first lines of the start");
    scenario_say("log scenario: the files hold this start from its first line on");
    the_reader_is_kept_out();
    no_secret_is_in_the_files();

    scenario_say("log scenario: a write to the medium takes 5 s");
    (void)crux_log_write(CRUX_LOG_INFO, "scenario", "for the slow write");
    hold_the_next_write(MEDIUM_IS_SLOW);
    (void)crux_log_write(CRUX_LOG_INFO, "scenario", MARKER_SLOW);
    k_msleep(CONFIG_CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS + 1000);
    scenario_say("log scenario: the write still runs, and the console and the watchdog go on");
    require(atomic_get(&writing) != 0, "the write ended early");
    k_msleep(SLOW_WRITE_MS);
    write_and_read();
    require(holds_text(MARKER_SLOW), "the line that was logged during the slow write");

    login(USER, SECOND_PASSWORD);
    expect("> ");
    command("log file verbose", "usage");
    command("log file level warn", "file log level warn");
    command("log file off", "file log off");
    drain_events();
    restart("log scenario: the file log is off, restart requested");
}

/* --- the later boots --- */

static void boot_2(void)
{
    crux_file_service_transfer_t *file = NULL;
    crux_file_service_dir_t *dir = NULL;
    crux_log_file_status_t status = {0};
    char name[64];
    crux_file_info_t info;
    bool end = true;

    login(USER, SECOND_PASSWORD);
    expect("> ");
    scenario_console_type("log status");
    expect("file log: off, turned off");
    expect("level: warn");
    expect("> ");
    require(crux_log_file_get_status(&status) == CRUX_OK && status.state == CRUX_LOG_FILE_OFF,
            "the file log runs although it is turned off");
    scenario_say("log scenario: turning it off survived the restart");

    admin = session_of(USER, SECOND_PASSWORD);
    /* Read before the file log is on again, so the line reached the files before the stop. */
    read_files();
    require(holds_text("file log off requested user=" USER),
            "who turned the file log off, in the files");
    command("log file on", "file log on");
    require(crux_file_service_dir_open(admin, AREA, &dir) == CRUX_FILE_SERVICE_OK &&
                crux_file_service_dir_read(admin, dir, name, sizeof name, &info, &end) ==
                    CRUX_FILE_SERVICE_OK &&
                !end,
            "a log file of the first boot");
    (void)crux_file_service_dir_close(&dir);
    write_and_read();
    require(crux_file_service_open(admin, AREA, name, CRUX_FILE_SERVICE_OPEN_READ, 0u, &file) ==
                CRUX_FILE_SERVICE_OK,
            "the reader's file");
    command("log file clear", "left: 1, in use or not removable");
    (void)crux_file_service_close(&file);
    command("log file clear", "log files removed: ");
    drain_events();
    read_files();
    require(!holds_text(MARKER_SLOW), "a line that the clear should have removed");
    scenario_say("log scenario: a file that is read stays, and goes with the next clear");
    (void)crux_log_write(CRUX_LOG_WARN, "scenario", MARKER_LAST);
    restart("log scenario: restart requested");
}

static void boot_3(void)
{
    login(USER, SECOND_PASSWORD);
    expect("> ");
    admin = session_of(USER, SECOND_PASSWORD);
    write_and_read();
    require(holds_text(MARKER_LAST), "the line before the planned restart");
    require(!holds_text(MARKER_SLOW), "a line that was cleared in the boot before");
    scenario_say("log scenario: the line before the planned restart is in the files");

    (void)crux_log_write(CRUX_LOG_WARN, "scenario", MARKER_KEPT);
    write_and_read();
    scenario_say("log scenario: a write to the medium never ends");
    (void)crux_log_write(CRUX_LOG_WARN, "scenario", "for the write that hangs");
    hold_the_next_write(MEDIUM_HANGS);
    (void)crux_log_write(CRUX_LOG_WARN, "scenario", MARKER_HANGS);
    /* Longer than the watchdog's timeout, so the supervisor still feeds it. */
    k_msleep(CONFIG_CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS + 1000);
    scenario_say("log scenario: the application and the console output go on");
    /* The channel of the storage worker, which lists the application's files, now ends the boot. */
}

static void boot_4(void)
{
    login(USER, SECOND_PASSWORD);
    expect("> ");
    admin = session_of(USER, SECOND_PASSWORD);
    write_and_read();
    require(holds_text(MARKER_KEPT), "the line that was written before the hang");
    scenario_say("log scenario: the files kept what was written before the hang");

    /* An earlier, planned restart can have left such a marker too, so look behind the line. */
    const char *const last = strstr(content, MARKER_HANGS);
    const char *const marker =
        last != NULL ? strstr(last, " lines above kept in RAM over a reset, start: boot ") : NULL;

    require(marker != NULL && strstr(marker, "crux_log_file: start: boot ") != NULL,
            "the last lines of the start before, from RAM");
    require(strstr(last + 1, MARKER_HANGS) == NULL, "a line that came twice");
    scenario_say("log scenario: the lines that the hang kept out of the files came from RAM");

    (void)crux_log_write(CRUX_LOG_WARN, "scenario", "for the write that hangs");
    hold_the_next_write(MEDIUM_HANGS);
    scenario_console_type("log status");
    expect("file log: running");
    expect("files: at most 4 of 16384 bytes each");
    expect("> ");
    scenario_say("log scenario: log status answers while the medium hangs");
    scenario_console_type("factory reset");
    expect("restart requested");
    scenario_say("log scenario: factory reset requested while the medium hangs");
    /* It gives up after LOG_FILE_CLOSE_MS, well before the channel of the storage worker ends. */
}

static void boot_5(void)
{
    login(USER, SECOND_PASSWORD);
    expect("> ");
    admin = session_of(USER, SECOND_PASSWORD);
    write_and_read();
    require(holds_text(MARKER_KEPT), "a line that the refused factory reset should have left");
    scenario_say("log scenario: the refused factory reset removed nothing");
    scenario_console_type("factory reset");
    expect("restart requested");
    scenario_say("log scenario: factory reset requested");
}

static void boot_6(void)
{
    setup_first_account();
    login(USER, FIRST_PASSWORD);
    expect("> ");
    admin = session_of(USER, FIRST_PASSWORD);
    write_and_read();
    require(strncmp(content, "up=", 3u) == 0 && holds_text(" crux ") && !holds_text(MARKER_LAST) &&
                !holds_text(MARKER_KEPT) && !holds_text("over a reset"),
            "a line of an earlier start");
    scenario_console_type("log status");
    expect("file log: running");
    expect("level: info");
    expect("> ");
    scenario_say("log scenario: the factory reset removed the files and the settings");
    scenario_say("log scenario done");
}

int main(void)
{
    static void (*const boots[])(void) = {boot_1, boot_2, boot_3, boot_4, boot_5, boot_6};
    const int boot = scenario_boot_number();
    char text[64];

    scenario_forward_log();
    (void)snprintf(text, sizeof text, "log scenario boot %d", boot);
    scenario_say(text);
    require(crux_framework_start(&app) == CRUX_FRAMEWORK_OK, "the start function");
    require(boot >= 1 && boot <= (int)ARRAY_SIZE(boots), "more boots than planned");
    boots[boot - 1]();
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
