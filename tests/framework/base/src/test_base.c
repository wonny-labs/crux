/* SPDX-License-Identifier: Apache-2.0 */

/* The base composition of the controller framework on native_sim, built as a product builds it:
 * the framework comes from the Zephyr module of this repository and the Kconfig symbol
 * CONFIG_CRUX_CONTROLLER_FRAMEWORK, the test calls the start function of
 * <controller/framework.h>, and the CMake file of this scenario names no source or include
 * directory of the framework (only the shared HTTPS test client and the test-only include of Crux
 * Access's adapter header, for the read-only account). It runs the real Crux services, Zephyr's
 * HTTP server with Mbed TLS and the SNTP library over the loopback interface, and the Crux serial
 * console on an emulated UART, into which the test types as a person types at a terminal.
 *
 * One image runs the cases in order, because the start function runs once per program.
 *
 * Health supervision runs in its production watchdog configuration with no watchdog behind the
 * alias crux-watchdog0, so the watchdog is not armed and the controller is degraded (criterion 19,
 * base image part), and the scenario shows the start order of criterion 6: the reset cause read
 * once and cleared, the supervisor step before the step that mounts the volume, the captured copy
 * in the status service, and the end of startup supervision in step 12 with no application.
 *
 * Criterion 26: the account made over the console logs in through web management over HTTPS, with
 * the shared test client of tests/framework/common, which does not verify the server's certificate
 * (the management_listener scenario tests the certificate). Criteria 29 and 34 (serial part): every
 * registered serial command, typed at the login prompt before and after the first account exists,
 * is refused, and the volume and the account are unchanged afterwards. The list of commands is
 * bound to the registry at run time: the administrator's help, which lists every registered serial
 * command that the session may run, must name exactly the commands of the list, and the
 * administrator holds every permission that a framework command names
 * (tests/tooling/test_framework_cli.py). Criterion 34 (permission part): an account of the
 * read-only role, which the test makes through Crux Access itself because no command or route of
 * the image makes a second account, sees in help only the commands its role permits, every other
 * registered command is refused as unknown with the volume unchanged, and the one web route whose
 * access class names a permission (POST /api/v1/config/save, config.save) answers 403.
 *
 * What this scenario cannot show: anything on a board, the Ethernet interface, the board's UART for
 * the console, the RT1060 entropy source (the entropy here is the simulator's test source), an
 * account that outlives a restart (the disk is a RAM disk), a synchronised clock (no SNTP server
 * answers on the loopback address), an armed watchdog, a retained region or a reset (the scenarios
 * recovery and no_watchdog show those), stack use or timing. */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "https.h"

#include <controller/framework.h>
#include <crux/access.h>
/* Test-only: the session creation of Crux Access for channel adapters (CMakeLists.txt). */
#include <crux_access_adapter.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))
#define CONSOLE_UART DEVICE_DT_GET(DT_NODELABEL(serial_test))
/* The listener opens on Zephyr's own thread, so the first connects can be refused. */
#define CONNECT_ATTEMPTS 40
#define CONNECT_RETRY_MS 100
/* The console polls in steps of this length, up to the number of attempts. */
#define CONSOLE_POLL_MS 10
#define CONSOLE_ATTEMPTS 1000

#define FIRST_USER "operator"
#define FIRST_PASSWORD "base image test password"
#define WRONG_PASSWORD "this is the wrong password"
/* The first eight bytes of each, which no prompt or reply of the console contains. */
#define FIRST_PASSWORD_START "base ima"
#define WRONG_PASSWORD_START "this is "

/* The serial commands that the registry of this image holds: Crux's built-in commands at the pin
 * (components/cli/src/cli_commands.c) and the framework's table (framework/compose/
 * supervision_start.c, with health supervision and Crux Reboot). test_13 compares the list with the
 * administrator's help, so a command added to either table fails the scenario until it is listed
 * here, and every command of the list is typed at the login prompt. */
static const char *const serial_commands[] = {
    "help",
    "logout",
    "passwd",
    "account list",
    "status",
    "application stop",
    "application start",
    "reboot",
    "recovery clear",
    "recovery exit",
    "factory reset",
};
#define SERIAL_COMMAND_COUNT (sizeof serial_commands / sizeof serial_commands[0])

/* The account of the read-only role (framework/src/management_policy.c), which holds status.read
 * only. */
#define READER "reader"
#define READER_PASSWORD "base image reader password"
#define READER_ROLE "read-only"

/* The commands of the list that the read-only role may run: Crux's session-only commands and the
 * commands that name status.read. test_15 compares the list with the reader's help, and
 * tests/tooling/test_framework_cli.py derives it from the framework's table and the role. */
static const char *const reader_commands[] = {
    "help",
    "logout",
    "passwd",
    "status",
};
#define READER_COMMAND_COUNT (sizeof reader_commands / sizeof reader_commands[0])

/* The longest delay that Crux Access puts on serial logins after failed ones, in seconds
 * (CRUX_ACCESS_DELAY_CAP_MS in components/access/src/access_port.h at the pin), and one more. The
 * serial channel has one delay bucket that a successful login does not clear, so a case that ends
 * with refused logins waits this long before a later case logs in. NATIVE_SIM_SLOWDOWN_TO_REAL_TIME
 * defaults to y only with BT_USERCHAN or without TEST (Zephyr's boards/native/native_sim/Kconfig,
 * read at v4.4.0, not at the pin), and ZTEST selects TEST, so the wait is simulated time. */
#define LOGIN_DELAY_WAIT_S 61

/* The mount point of the volume (app.overlay, entry controller_storage). */
#define VOLUME "/RAM:"

static char log_text[32768];
static size_t log_length;

/* Everything that Crux Logging wrote since the last call, appended to what was read before. */
static const char *drain_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text + log_length,
                                        sizeof log_text - 1u - log_length);
    log_text[log_length] = '\0';
    /* A full buffer would hide later lines from every check that reads the log. */
    zassert_true(log_length < sizeof log_text - 1u, "the log buffer is full");
    return log_text;
}

/* What the console has written and no expectation has consumed yet. */
static char console_text[8192];
static size_t console_length;

static void console_drain(void)
{
    uint8_t chunk[64];
    uint32_t got;

    while ((got = uart_emul_get_tx_data(CONSOLE_UART, chunk, sizeof chunk)) > 0u) {
        zassert_true(console_length + got < sizeof console_text, "the console wrote too much");
        memcpy(&console_text[console_length], chunk, got);
        console_length += got;
        console_text[console_length] = '\0';
        /* A password is read without echo: neither a whole one nor its first bytes come back. */
        zassert_is_null(strstr(console_text, FIRST_PASSWORD_START), "a password was echoed");
        zassert_is_null(strstr(console_text, WRONG_PASSWORD_START), "a password was echoed");
    }
}

/* Wait for the console to write text, then drop everything up to and including it. With first,
 * nothing may come before it. */
static void console_expect(const char *text, bool first)
{
    const size_t length = strlen(text);

    for (int attempt = 0; attempt < CONSOLE_ATTEMPTS; attempt++) {
        console_drain();
        const char *found = strstr(console_text, text);

        if (first && console_length >= length) {
            zassert_equal(strncmp(console_text, text, length), 0, "first output: %s", console_text);
        }
        if (found != NULL) {
            const size_t consumed = (size_t)(found - console_text) + length;

            memmove(console_text, &console_text[consumed], console_length - consumed + 1u);
            console_length -= consumed;
            return;
        }
        k_msleep(CONSOLE_POLL_MS);
    }
    zassert_unreachable("the console did not write \"%s\"; it wrote \"%s\"", text, console_text);
}

/* Type a line as a terminal does: the bytes and a carriage return. */
static void console_type(const char *text)
{
    char line[96];
    const size_t length = strlen(text);

    zassert_true(length + 1u < sizeof line);
    memcpy(line, text, length);
    line[length] = '\r';
    zassert_equal(uart_emul_put_rx_data(CONSOLE_UART, (const uint8_t *)line, length + 1u),
                  length + 1u);
}

/* Wait for the console to write text, copy what came before it into out without carriage returns
 * and line feeds, and drop both. */
static void console_take_until(const char *text, char *out, size_t capacity)
{
    const size_t length = strlen(text);

    for (int attempt = 0; attempt < CONSOLE_ATTEMPTS; attempt++) {
        console_drain();
        const char *found = strstr(console_text, text);

        if (found != NULL) {
            const size_t before = (size_t)(found - console_text);
            size_t used = 0;

            for (size_t index = 0; index < before && used + 1u < capacity; index++) {
                if (console_text[index] != '\r' && console_text[index] != '\n') {
                    out[used++] = console_text[index];
                }
            }
            out[used] = '\0';
            memmove(console_text, &console_text[before + length],
                    console_length - before - length + 1u);
            console_length -= before + length;
            return;
        }
        k_msleep(CONSOLE_POLL_MS);
    }
    zassert_unreachable("the console did not write \"%s\"; it wrote \"%s\"", text, console_text);
}

/* Type a registered command at the login prompt, and a password, as a person who has not logged in
 * does. The console must take the line as an account name and refuse the login: it answers only
 * "login failed", or the login delay of Crux Access ("try again in N s"), and prompts again. Any
 * other output, such as the session prompt or a command's reply, fails the case. */
static void refused_without_login(const char *command)
{
    char reply[160];

    console_type(command);
    console_expect("password: ", false);
    console_type(WRONG_PASSWORD);
    console_take_until("login: ", reply, sizeof reply);

    const char delayed[] = "try again in ";
    bool refused = strcmp(reply, "login failed") == 0;

    if (!refused && strncmp(reply, delayed, sizeof delayed - 1u) == 0) {
        const char *digits = &reply[sizeof delayed - 1u];
        const char *end = digits;

        while (*end >= '0' && *end <= '9') {
            end++;
        }
        refused = end > digits && strcmp(end, " s") == 0;
    }
    zassert_true(refused, "\"%s\" without a login was answered with \"%s\"", command, reply);
}

/* A 32-bit FNV-1a hash of a file's content, or false when it cannot be read. */
static bool file_hash(const char *path, uint32_t *hash)
{
    struct fs_file_t file;
    uint8_t chunk[128];
    ssize_t got;

    fs_file_t_init(&file);
    if (fs_open(&file, path, FS_O_READ) != 0) {
        return false;
    }
    *hash = 2166136261u;
    while ((got = fs_read(&file, chunk, sizeof chunk)) > 0) {
        for (ssize_t index = 0; index < got; index++) {
            *hash = (*hash ^ chunk[index]) * 16777619u;
        }
    }
    (void)fs_close(&file);
    return got == 0;
}

#define SNAPSHOT_ENTRIES 16
#define SNAPSHOT_PATH 96

/* Append one line per directory and file below path to out: "d path", or "f path size hash". Every
 * file must be readable, so that each one is compared by content. The entries of a directory are
 * read and the directory closed before its subdirectories are read. */
static void snapshot_tree(const char *path, char *out, size_t capacity, size_t *used, int depth)
{
    struct fs_dir_t dir;
    struct fs_dirent entry;
    char names[SNAPSHOT_ENTRIES][SNAPSHOT_PATH];
    bool is_dir[SNAPSHOT_ENTRIES];
    size_t sizes[SNAPSHOT_ENTRIES];
    size_t count = 0;

    zassert_true(depth < 6, "the volume is deeper than expected at %s", path);
    fs_dir_t_init(&dir);
    zassert_equal(fs_opendir(&dir, path), 0, "cannot open %s", path);
    while (fs_readdir(&dir, &entry) == 0 && entry.name[0] != '\0') {
        zassert_true(count < SNAPSHOT_ENTRIES, "more entries than expected in %s", path);
        const int length = snprintf(names[count], SNAPSHOT_PATH, "%s/%s", path, entry.name);

        zassert_true(length > 0 && length < SNAPSHOT_PATH, "a path too long below %s", path);
        is_dir[count] = entry.type == FS_DIR_ENTRY_DIR;
        sizes[count] = entry.size;
        count++;
    }
    zassert_equal(fs_closedir(&dir), 0);
    for (size_t index = 0; index < count; index++) {
        uint32_t hash = 0;
        int length;

        if (is_dir[index]) {
            length = snprintf(&out[*used], capacity - *used, "d %s\n", names[index]);
        } else {
            zassert_true(file_hash(names[index], &hash), "cannot read %s", names[index]);
            length = snprintf(&out[*used], capacity - *used, "f %s %u %08x\n", names[index],
                              (unsigned)sizes[index], (unsigned)hash);
        }
        zassert_true(length > 0 && (size_t)length < capacity - *used, "the snapshot is too long");
        *used += (size_t)length;
        if (is_dir[index]) {
            snapshot_tree(names[index], out, capacity, used, depth + 1);
        }
    }
}

/* Every directory and file of the volume, with sizes and content hashes: the credential store
 * roots, which hold the device identity and the accounts, and every other file. */
static void snapshot_volume(char *out, size_t capacity)
{
    size_t used = 0;

    out[0] = '\0';
    snapshot_tree(VOLUME, out, capacity, &used, 0);
    /* The device identity made at this boot is a file on the volume. */
    zassert_not_null(strstr(out, "f " VOLUME "/"), "no file on the volume: %s", out);
}

static char volume_before[4096];
static char volume_after[4096];

/* Type every command of the list at the login prompt; each is refused, the volume is the same
 * afterwards, and no operator action reached the log. Ends after the longest login delay, so that a
 * later case can log in. */
static void every_command_refused_without_login(void)
{
    const size_t log_mark = strlen(drain_log());

    snapshot_volume(volume_before, sizeof volume_before);
    for (size_t index = 0; index < SERIAL_COMMAND_COUNT; index++) {
        refused_without_login(serial_commands[index]);
    }
    snapshot_volume(volume_after, sizeof volume_after);
    zassert_str_equal(volume_before, volume_after, "the volume changed:\n%s\nbecame\n%s",
                      volume_before, volume_after);
    k_sleep(K_SECONDS(LOGIN_DELAY_WAIT_S));
    const char *log = drain_log();

    /* The framework logs each operator action of its table "... by an operator" (factory reset,
     * recovery clear, recovery exit); a restart would end or restart the program and fail the
     * run. */
    zassert_is_null(strstr(&log[log_mark], "by an operator"), "%s", &log[log_mark]);
}

ZTEST_SUITE(base, NULL, NULL, NULL, NULL, NULL);

ZTEST(base, test_01_start_runs_every_phase)
{
    zassert_equal(controller_framework_start(NULL), CONTROLLER_FRAMEWORK_OK);
    const char *log = drain_log();

    zassert_not_null(strstr(log, "phase clock ok"), "%s", log);
    zassert_not_null(strstr(log, "phase supervisor ok"), "%s", log);
    zassert_not_null(strstr(log, "phase storage access ok"), "%s", log);
    zassert_not_null(strstr(log, "phase web management ok"), "%s", log);
    zassert_not_null(strstr(log, "phase command line ok"), "%s", log);
    zassert_not_null(strstr(log, "phase time synchronisation ok"), "%s", log);
    zassert_not_null(strstr(log, "phase application ok"), "%s", log);
    /* With no application, the application's own steps (init and the start prerequisites) are
     * left out and not counted. */
    zassert_not_null(strstr(log, "phase app init left out: no application"), "%s", log);
    zassert_not_null(strstr(log, "phase start prerequisites left out: no application"), "%s", log);
    zassert_not_null(strstr(log, "startup done phases=7 failed=0"), "%s", log);
}

ZTEST(base, test_02_phases_run_in_order)
{
    const char *log = drain_log();
    const char *clock = strstr(log, "phase clock ok");
    const char *supervisor = strstr(log, "phase supervisor ok");
    const char *storage = strstr(log, "phase storage access ok");
    const char *web = strstr(log, "phase web management ok");
    const char *cli = strstr(log, "phase command line ok");
    const char *time = strstr(log, "phase time synchronisation ok");
    const char *application = strstr(log, "phase application ok");

    zassert_true(clock != NULL && supervisor != NULL && storage != NULL && web != NULL &&
                     cli != NULL && time != NULL && application != NULL,
                 "%s", log);
    zassert_true(clock < supervisor && supervisor < storage && storage < web && web < cli &&
                     cli < time && time < application,
                 "%s", log);
    zassert_not_null(strstr(log, "https management started on 127.0.0.1 port 443"), "%s", log);
    zassert_not_null(strstr(log, "serial command line started on crux-serial0"), "%s", log);
}

ZTEST(base, test_03_a_second_start_is_refused)
{
    zassert_equal(controller_framework_start(NULL), CONTROLLER_FRAMEWORK_ERR_ALREADY_STARTED);
}

ZTEST(base, test_04_the_listener_accepts_a_connection)
{
    struct net_sockaddr_in address = {
        .sin_family = NET_AF_INET,
        .sin_port = net_htons(443),
    };
    int last_errno = 0;
    bool connected = false;

    zassert_equal(zsock_inet_pton(NET_AF_INET, "127.0.0.1", &address.sin_addr), 1);
    for (int attempt = 0; attempt < CONNECT_ATTEMPTS && !connected; attempt++) {
        const int sock = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);

        zassert_true(sock >= 0, "no socket (errno %d)", errno);
        if (zsock_connect(sock, (const struct net_sockaddr *)&address, sizeof address) == 0) {
            connected = true;
        } else {
            last_errno = errno;
            k_msleep(CONNECT_RETRY_MS);
        }
        (void)zsock_close(sock);
    }
    zassert_true(connected, "no connection to the listener (errno %d)", last_errno);
}

/* A new image has no account: the console prints its login prompt and nothing before it, and a
 * login is refused. */
ZTEST(base, test_05_the_console_prompts_first_and_refuses_a_login_without_accounts)
{
    zassert_true(device_is_ready(CONSOLE_UART));
    console_expect("login: ", true);
    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(WRONG_PASSWORD);
    console_expect("login failed", false);
    console_expect("login: ", false);
}

/* Criteria 29 and 34, serial part, before the first account exists: every registered command typed
 * at the login prompt is refused, and the volume, which holds the device identity, is unchanged.
 * The next case shows that setup is still open, so no account was made either. */
ZTEST(base, test_05b_no_command_runs_without_a_login_before_the_first_account)
{
    every_command_refused_without_login();
}

/* The first account is made over the serial command line, from typed input. */
ZTEST(base, test_06_setup_creates_the_first_account)
{
    console_type("!setup");
    console_expect("new user: ", false);
    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("repeat: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("account created", false);
    console_expect("login: ", false);
}

/* Setup is refused once an account exists. */
ZTEST(base, test_07_a_second_setup_is_refused)
{
    console_type("!setup");
    console_expect("new user: ", false);
    console_type("second");
    console_expect("password: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("repeat: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("setup not available", false);
    console_expect("login: ", false);
}

/* The first account logs in, runs a command and logs out. */
ZTEST(base, test_08_the_first_account_logs_in_and_runs_a_command)
{
    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("> ", false);
    console_type("help");
    console_expect("logout", false);
    console_expect("> ", false);
    console_type("logout");
    console_expect("login: ", false);
}

/* Criterion 6, base image part: the reset cause is read once in step 1 and the flags cleared after
 * the capture; the supervisor step, which arms the watchdog, ends before the step that mounts the
 * volume begins; and startup supervision ends in step 12 with no application. This scenario has no
 * watchdog; the scenario recovery (testcase.yaml) shows "watchdog armed" before the management step
 * with the simulated watchdog. */
ZTEST(base, test_09_the_start_order_of_supervision)
{
    const char *log = drain_log();
    static const char capture_line[] = "reset cause=0x001 supported=0x005 captured, flags cleared";
    const char *capture = strstr(log, capture_line);
    const char *boot = strstr(log, "boot class=power counter=0 threshold=3 safe mode=no "
                                   "no retained region");
    const char *watchdog = strstr(log, "watchdog not armed");
    const char *supervisor = strstr(log, "phase supervisor ok");
    /* The step "storage access" mounts the volume (startup step 3). */
    const char *mount = strstr(log, "phase storage access ok");
    const char *web = strstr(log, "https management started");
    const char *ended = strstr(log, "startup supervision ended in step 12 with no application");

    zassert_true(capture != NULL && boot != NULL && watchdog != NULL && supervisor != NULL &&
                     mount != NULL && web != NULL && ended != NULL,
                 "%s", log);
    zassert_true(capture < boot && boot < watchdog && watchdog < supervisor && supervisor < mount &&
                     mount < web && web < ended,
                 "%s", log);
    /* Read once: no second capture line after the first. */
    zassert_is_null(strstr(capture + sizeof capture_line - 1u, "captured, flags"), "%s", log);
}

/* Criterion 19, base image part: with the production watchdog configuration and no watchdog, the
 * controller is degraded once startup supervision has ended. */
ZTEST(base, test_10_a_watchdog_that_is_not_armed_degrades_the_controller)
{
    const char *log = NULL;

    for (int attempt = 0; attempt < 50; attempt++) {
        k_msleep(100);
        log = drain_log();
        if (strstr(log, "controller state=degraded") != NULL) {
            break;
        }
    }
    zassert_not_null(strstr(log, "controller state=degraded"), "%s", log);
    zassert_is_null(strstr(log, "controller state=operational"), "%s", log);
}

/* The status service shows the copy of the reset cause that step 1 captured (POR, although the
 * flags were cleared after the capture) and the framework's items, through the status command of
 * the serial command line, the certificate made at this boot included. */
ZTEST(base, test_11_the_status_command_shows_the_captured_cause_and_the_framework_items)
{
    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("> ", false);
    console_type("status");
    console_expect("{\"name\":\"reset.causes\",\"status\":\"ok\",\"type\":\"u32\",\"value\":1}",
                   false);
    console_expect("{\"name\":\"controller.state\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"degraded\"}",
                   false);
    console_expect("{\"name\":\"controller.application\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"absent\"}",
                   false);
    console_expect("{\"name\":\"controller.safe_mode\",\"status\":\"ok\",\"type\":\"bool\","
                   "\"value\":false}",
                   false);
    console_expect("{\"name\":\"controller.boot_counter\",\"status\":\"ok\",\"type\":\"u32\","
                   "\"value\":0}",
                   false);
    console_expect("{\"name\":\"controller.boot\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"power\"}",
                   false);
    console_expect("{\"name\":\"controller.watchdog\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"not-armed\"}",
                   false);
    console_expect("{\"name\":\"controller.last_fault\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"none\"}",
                   false);
    console_expect("{\"name\":\"controller.stack_min\",\"status\":\"ok\",\"type\":\"text\"", false);
    /* The blank disk holds no device identity, so Crux made the key and a self-signed certificate
     * in this boot, and the status service says so (specification section 5.5, interim state). */
    console_expect("{\"name\":\"controller.certificate\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"made at boot\"}",
                   false);
    console_expect("> ", false);
    console_type("logout");
    console_expect("login: ", false);
}

/* Criterion 26: the account made over the console logs in through web management over HTTPS, and
 * the session that the login hands over reads the status route, which answers 401 without it. */
ZTEST(base, test_12_the_first_account_logs_in_over_https)
{
    static char response[8192];
    char cookie[512];
    char headers[600];

    zassert_equal(https_request("GET", "/api/v1/status", "X-Crux-Request: 1\r\n", NULL, response,
                                sizeof response),
                  401, "%s", response);
    zassert_equal(https_login(FIRST_USER, FIRST_PASSWORD, cookie, sizeof cookie), 0,
                  "the HTTPS login was not accepted");
    (void)snprintf(headers, sizeof headers, "%sX-Crux-Request: 1\r\n", cookie);
    zassert_equal(https_request("GET", "/api/v1/status", headers, NULL, response, sizeof response),
                  200, "%s", response);
    zassert_not_null(strstr(response, "controller.state"), "%s", response);
}

/* In a logged-in session, run help and check that it lists exactly the given commands, each once.
 * Each line of help is "name - summary"; the echo of the typed line, "help" alone, comes first, and
 * everything up to the next prompt is the listing. */
static void help_lists_exactly(const char *const *expected, size_t count)
{
    static char listing[2048];
    bool seen[SERIAL_COMMAND_COUNT] = {false};
    size_t lines = 0;

    zassert_true(count <= SERIAL_COMMAND_COUNT);
    console_type("help");
    for (int attempt = 0; attempt < CONSOLE_ATTEMPTS; attempt++) {
        console_drain();
        if (strstr(console_text, "> ") != NULL) {
            break;
        }
        k_msleep(CONSOLE_POLL_MS);
    }
    const char *prompt = strstr(console_text, "> ");

    zassert_not_null(prompt, "help did not end with the prompt: %s", console_text);
    const size_t length = (size_t)(prompt - console_text);

    zassert_true(length < sizeof listing);
    memcpy(listing, console_text, length);
    listing[length] = '\0';
    memmove(console_text, prompt + 2, console_length - length - 2u + 1u);
    console_length -= length + 2u;

    for (char *line = strtok(listing, "\r\n"); line != NULL; line = strtok(NULL, "\r\n")) {
        if (strcmp(line, "help") == 0) {
            continue; /* the echo */
        }
        char *separator = strstr(line, " - ");

        zassert_not_null(separator, "a line of help with no summary: \"%s\"", line);
        *separator = '\0';
        bool known = false;

        for (size_t index = 0; index < count; index++) {
            if (strcmp(line, expected[index]) == 0) {
                zassert_false(seen[index], "help lists \"%s\" twice", line);
                seen[index] = true;
                known = true;
            }
        }
        zassert_true(known, "help lists \"%s\", which the scenario does not expect", line);
        lines++;
    }
    for (size_t index = 0; index < count; index++) {
        zassert_true(seen[index], "help does not list \"%s\"", expected[index]);
    }
    zassert_equal(lines, count);
}

static bool listed(const char *command, const char *const *list, size_t count)
{
    for (size_t index = 0; index < count; index++) {
        if (strcmp(command, list[index]) == 0) {
            return true;
        }
    }
    return false;
}

static void console_login(const char *user, const char *password)
{
    console_type(user);
    console_expect("password: ", false);
    console_type(password);
    console_expect("> ", false);
}

/* The list of commands is the registry's: the administrator, who holds every permission that a
 * framework command names, sees in help exactly the commands of the list, each once. */
ZTEST(base, test_13_help_lists_exactly_the_registered_commands)
{
    console_login(FIRST_USER, FIRST_PASSWORD);
    help_lists_exactly(serial_commands, SERIAL_COMMAND_COUNT);
    console_type("logout");
    console_expect("login: ", false);
}

/* Criteria 29 and 34, serial part, after the first account exists: every registered command typed
 * at the login prompt is refused, the volume, which holds the device identity and the account, is
 * unchanged, and the account still logs in. */
ZTEST(base, test_14_no_command_runs_without_a_login_after_the_first_account)
{
    every_command_refused_without_login();
    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("> ", false);
    console_type("logout");
    console_expect("login: ", false);
}

/* Criterion 34, permission part of the serial commands: an account of the read-only role sees in
 * help only the commands its role permits; every other registered command, typed in its session, is
 * refused as unknown, and the volume and the log show that none ran. The account is made through
 * Crux Access in the administrator's name, as the application and storage scenarios make theirs,
 * because no command or route of the image makes a second account. */
ZTEST(base, test_15_a_read_only_session_cannot_run_the_other_commands)
{
    const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;
    char reply[160];
    char echoed[160];

    zassert_equal(crux_access_login_password(FIRST_USER, FIRST_PASSWORD, strlen(FIRST_PASSWORD),
                                             &origin, &session, &retry_after_ms),
                  CRUX_ACCESS_OK, "the administrator's login (retry after %u ms)",
                  (unsigned)retry_after_ms);
    const crux_access_result_t created = crux_access_account_create(
        session, READER, READER_ROLE, READER_PASSWORD, strlen(READER_PASSWORD));

    crux_access_logout(&session);
    zassert_equal(created, CRUX_ACCESS_OK, "the read-only account");

    const size_t log_mark = strlen(drain_log());

    console_login(READER, READER_PASSWORD);
    help_lists_exactly(reader_commands, READER_COMMAND_COUNT);
    /* Taken in the reader's session, after the login, so that only the refused commands lie
     * between the two snapshots. */
    snapshot_volume(volume_before, sizeof volume_before);
    size_t refused = 0;

    for (size_t index = 0; index < SERIAL_COMMAND_COUNT; index++) {
        const char *command = serial_commands[index];

        if (listed(command, reader_commands, READER_COMMAND_COUNT)) {
            continue;
        }
        console_type(command);
        console_take_until("> ", reply, sizeof reply);
        /* The echo of the typed line, then the refusal. */
        (void)snprintf(echoed, sizeof echoed, "%sunknown command", command);
        zassert_true(strcmp(reply, "unknown command") == 0 || strcmp(reply, echoed) == 0,
                     "\"%s\" in a read-only session was answered with \"%s\"", command, reply);
        refused++;
    }
    zassert_equal(refused, SERIAL_COMMAND_COUNT - READER_COMMAND_COUNT);
    console_type("logout");
    console_expect("login: ", false);
    snapshot_volume(volume_after, sizeof volume_after);
    zassert_str_equal(volume_before, volume_after, "the volume changed:\n%s\nbecame\n%s",
                      volume_before, volume_after);
    const char *log = drain_log();

    zassert_is_null(strstr(&log[log_mark], "by an operator"), "%s", &log[log_mark]);
}

/* Criterion 34, permission part of the web routes: the one route of this image whose access class
 * names a permission, the configuration save (config.save), refuses a session of the read-only role
 * with 403 permission_denied. Origin and the XSRF token are those of the session, so the refusal is
 * the permission's and not the CSRF check's. */
ZTEST(base, test_16_a_read_only_session_cannot_save_the_configuration)
{
    static char response[4096];
    char cookie[512];
    char headers[900];
    char token[96];

    zassert_equal(https_login(READER, READER_PASSWORD, cookie, sizeof cookie), 0,
                  "the reader's HTTPS login was not accepted");
    const char *start = strstr(cookie, "XSRF-TOKEN=");

    zassert_not_null(start, "no XSRF-TOKEN cookie in %s", cookie);
    start += strlen("XSRF-TOKEN=");
    const size_t length = strcspn(start, ";\r\n");

    zassert_true(length > 0u && length < sizeof token);
    memcpy(token, start, length);
    token[length] = '\0';
    (void)snprintf(headers, sizeof headers,
                   "%sOrigin: https://" HTTPS_HOST "\r\nX-XSRF-TOKEN: %s\r\n"
                   "X-Crux-Request: 1\r\n",
                   cookie, token);
    /* The route takes no body (its limit is 0), and the web core answers 413 to any declared body
     * before it looks at the session (Crux web_core.c at the pin), so the request has none. */
    zassert_equal(
        https_request("POST", "/api/v1/config/save", headers, NULL, response, sizeof response), 403,
        "%s", response);
    zassert_not_null(strstr(response, "permission_denied"), "%s", response);
}
