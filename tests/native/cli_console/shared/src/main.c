/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The serial console and Crux Logging on one emulated UART (CONFIG_CRUX_CLI_CONSOLE_UART_SHARED,
 * Experimental), and the progress hook of the Crux service threads. Text written before the console
 * starts goes out directly; at a prompt a log line clears the input line and the line is redrawn;
 * at a password prompt the typed bytes are never redrawn; a burst reports its drops; the console
 * and the security event drain report progress at least once a second; every failed login has the
 * same answer, and security event lines show only while a session is open; a panic writes the text
 * that waits in the console's queue first, and later log text goes straight out. Test only: the
 * entropy is test-only. Public headers only.
 */
#include <crux/access.h>
#include <crux/cli.h>
#include <crux/cli_zephyr.h>
#include <crux/credential_store.h>
#include <crux/file_zephyr.h>
#include <crux/logging.h>
#include <crux/security_event.h>
#include <crux/service_priority_zephyr.h>
#include <crux/time.h>

#include <ff.h>
#include <string.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/ztest.h>

enum { ROOT_SLOT_A = 1, ROOT_SLOT_B = 2 };
#define MOUNT_POINT "/SD:"
#define DISK_NAME "SD:"
#define PATH_SLOT_A MOUNT_POINT "/secure-a"
#define PATH_SLOT_B MOUNT_POINT "/secure-b"
#define SETUP_ROLE "administrator"
/* Typed at a password prompt in two parts. Neither part may reach the transmit side. */
#define SECRET_START "shared-secret"
#define SECRET_END "-is-not-shown"
#define CLEAR "\r\x1b[K"
/* Two names of the same form: one gets an account, the other never does. */
#define ACCOUNT "operator"
#define ACCOUNT_PASSWORD "correct-horse-battery"
#define NO_ACCOUNT "operatox"

static const char *const admin_permissions[] = {CRUX_ACCESS_PERMISSION_MANAGE};
static const crux_access_role_t roles[] = {
    {SETUP_ROLE, admin_permissions, ARRAY_SIZE(admin_permissions)},
};
static const crux_access_policy_t policy = {roles, ARRAY_SIZE(roles), 15u * 60u, 8u * 3600u, NULL};

static FATFS fat;
static struct fs_mount_t mount = {
    .type = FS_FATFS,
    .mnt_point = MOUNT_POINT,
    .fs_data = &fat,
    .flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static const struct device *const console_uart = DEVICE_DT_GET(DT_NODELABEL(serial_test));

static atomic_t reports[CRUX_SERVICE_THREAD_COUNT];

static void count_progress(crux_service_thread_t thread, void *context)
{
    ARG_UNUSED(context);
    atomic_inc(&reports[thread]);
}

static bool directory_ready(const char *path)
{
    int result = fs_mkdir(path);
    return result == 0 || result == -EEXIST;
}

static bool medium_ready(void)
{
    if (fs_mount(&mount) != 0) {
        if (fs_mkfs(FS_FATFS, (uintptr_t)DISK_NAME, NULL, 0) != 0 || fs_mount(&mount) != 0) {
            return false;
        }
    }
    return directory_ready(PATH_SLOT_A) && directory_ready(PATH_SLOT_B) &&
           crux_file_zephyr_bind_root(ROOT_SLOT_A, PATH_SLOT_A) == CRUX_FILE_OK &&
           crux_file_zephyr_bind_root(ROOT_SLOT_B, PATH_SLOT_B) == CRUX_FILE_OK;
}

/* What the UART has carried, not yet consumed by an expectation. Log text makes it long. */
static char capture[65536];
static size_t captured;

static void drain(void)
{
    uint8_t chunk[256];
    uint32_t got;
    while ((got = uart_emul_get_tx_data(console_uart, chunk, sizeof(chunk))) > 0u) {
        if (captured + got >= sizeof(capture)) {
            /* Keep the newest half: an expectation looks only forward. */
            size_t keep = sizeof(capture) / 2u;
            memmove(capture, &capture[captured - keep], keep);
            captured = keep;
        }
        memcpy(&capture[captured], chunk, got);
        captured += got;
        capture[captured] = '\0';
        zassert_is_null(strstr(capture, SECRET_START), "a typed secret was written");
        zassert_is_null(strstr(capture, SECRET_END), "a typed secret was written");
    }
}

/* Waits until the capture holds the text, and returns where. */
static char *wait_for(const char *text)
{
    for (int attempt = 0; attempt < 1000; ++attempt) {
        drain();
        char *found = strstr(capture, text);
        if (found != NULL) {
            return found;
        }
        k_msleep(10);
    }
    zassert_unreachable("the UART did not carry \"%s\"; it carried \"%s\"", text, capture);
    return capture;
}

static void expect(const char *text)
{
    size_t consumed = (size_t)(wait_for(text) - capture) + strlen(text);
    memmove(capture, &capture[consumed], captured - consumed + 1u);
    captured -= consumed;
}

/* Types bytes as a terminal does, with no line end added. */
static void type(const char *text)
{
    size_t length = strlen(text);
    zassert_equal(uart_emul_put_rx_data(console_uart, (const uint8_t *)text, length), length);
}

/* Lets the console read and echo what was typed, while the capture keeps up. */
static void settle(void)
{
    for (int step = 0; step < 30; ++step) {
        drain();
        k_msleep(10);
    }
}

/* Waits until the console has handled the line of every event so far: each has reached Logging, and
 * a line logged after them is out. */
static void pass_events(void)
{
    static unsigned passes;
    char mark[32];
    crux_security_event_stats_t stats;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        zassert_equal(crux_security_event_get_stats(&stats), CRUX_OK);
        if (stats.delivered == stats.emitted) {
            break;
        }
        drain();
        k_msleep(10);
    }
    zassert_equal(stats.delivered, stats.emitted, "an event did not reach Logging");
    passes += 1u;
    (void)snprintk(mark, sizeof(mark), "events passed %u", passes);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "shared", mark), CRUX_OK);
    (void)wait_for(mark);
    settle();
}

/* Answers the two login prompts, waits for the reply, and keeps what followed the password. */
static void log_in(const char *user, const char *password, const char *reply)
{
    pass_events();
    captured = 0;
    capture[0] = '\0';
    type(user);
    type("\r");
    expect("password: ");
    type(password);
    type("\r");
    (void)wait_for(reply);
    pass_events();
}

/* The capture without its digits, so that two moments compare equal. */
static void copy_without_digits(char *copy, size_t capacity)
{
    size_t length = 0;
    for (size_t index = 0; index < captured && length + 1u < capacity; ++index) {
        if (capture[index] < '0' || capture[index] > '9') {
            copy[length] = capture[index];
            length += 1u;
        }
    }
    copy[length] = '\0';
}

static void *start_services_and_console(void)
{
    zassert_true(device_is_ready(console_uart));
    /* Before any service starts, so that the first pass of each thread reports. */
    zassert_equal(crux_service_progress_register(count_progress, NULL), CRUX_OK);
    zassert_equal(crux_security_event_init(NULL, 0), CRUX_OK);
    zassert_equal(crux_realtime_init(), CRUX_OK);
    zassert_true(medium_ready());
    crux_credential_result_t store = crux_credential_start(ROOT_SLOT_A, ROOT_SLOT_B);
    zassert_true(store == CRUX_CREDENTIAL_OK || store == CRUX_CREDENTIAL_ERR_UNUSABLE);
    zassert_equal(crux_access_init(&policy), CRUX_ACCESS_OK);
    zassert_equal(crux_security_event_start(), CRUX_OK);
    zassert_equal(crux_cli_init(NULL, NULL, 0u), CRUX_CLI_OK);
    /* Logged before the console's thread exists: it goes straight to the UART, or to the queue if
     * the log thread runs after the console attached. Either way it reaches the UART. */
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "shared", "before the console"), CRUX_OK);
    static const crux_cli_serial_config_t console = {.setup_role = SETUP_ROLE};
    zassert_equal(crux_cli_serial_start(&console), CRUX_CLI_OK);
    return NULL;
}

ZTEST_SUITE(cli_console_shared, NULL, start_services_and_console, NULL, NULL, NULL);

ZTEST(cli_console_shared, test_01_boot_text_and_the_prompt_share_the_uart)
{
    pass_events();
    zassert_is_null(strstr(capture, "evt="), "\"%s\"", capture);
    expect("shared: before the console");
    expect("login: ");
}

ZTEST(cli_console_shared, test_02_a_log_line_at_a_prompt_redraws_the_typed_text)
{
    type("adm");
    settle();
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "shared", "while typing"), CRUX_OK);
    expect(CLEAR);
    expect("app.other: shared: while typing\r\n");
    expect("login: adm");
    type("\r");
    expect("password: ");
    type(SECRET_START);
    settle();
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "shared", "at the password"), CRUX_OK);
    expect("shared: at the password\r\n");
    /* The prompt is redrawn without the bytes typed so far. */
    expect("password: ");
    type(SECRET_END "\r");
    expect("login failed");
    expect("login: ");
}

ZTEST(cli_console_shared, test_03_a_burst_reports_what_it_dropped)
{
    char text[201];
    memset(text, 'b', sizeof(text) - 1u);
    text[sizeof(text) - 1u] = '\0';
    for (int index = 0; index < 200; ++index) {
        zassert_equal(crux_log_write(CRUX_LOG_INFO, "burst", text), CRUX_OK);
    }
    expect("log messages dropped ---\r\n");
    expect("login: ");
}

ZTEST(cli_console_shared, test_04_the_console_and_the_drain_report_progress)
{
    atomic_val_t console = atomic_get(&reports[CRUX_SERVICE_THREAD_CLI_CONSOLE]);
    atomic_val_t drain_thread = atomic_get(&reports[CRUX_SERVICE_THREAD_SECURITY_EVENT_DRAIN]);
    zassert_true(console > 0 && drain_thread > 0, "console %ld, drain %ld", (long)console,
                 (long)drain_thread);
    /* Idle for three seconds: each thread waits at most a second per pass. */
    for (int step = 0; step < 30; ++step) {
        drain();
        k_msleep(100);
    }
    zassert_true(atomic_get(&reports[CRUX_SERVICE_THREAD_CLI_CONSOLE]) - console >= 2);
    zassert_true(atomic_get(&reports[CRUX_SERVICE_THREAD_SECURITY_EVENT_DRAIN]) - drain_thread >=
                 2);
    /* Threads this image never starts never report. */
    zassert_equal(atomic_get(&reports[CRUX_SERVICE_THREAD_REBOOT_WORKER]), 0);
    zassert_equal(atomic_get(&reports[CRUX_SERVICE_THREAD_WEB_SESSION_WORKER]), 0);
}

ZTEST(cli_console_shared, test_05_every_failed_login_has_the_same_answer)
{
    static char wrong_password[1024];
    static char no_account[1024];
    type("!setup\r");
    expect("new user: ");
    type(ACCOUNT "\r");
    expect("password: ");
    type(ACCOUNT_PASSWORD "\r");
    expect("repeat: ");
    type(ACCOUNT_PASSWORD "\r");
    expect("account created");
    expect("login: ");
    log_in(ACCOUNT, "not-the-password", "login failed");
    copy_without_digits(wrong_password, sizeof(wrong_password));
    log_in(NO_ACCOUNT, "not-the-password", "login failed");
    copy_without_digits(no_account, sizeof(no_account));
    zassert_true(strcmp(wrong_password, no_account) == 0,
                 "the two replies differ: \"%s\" and \"%s\"", wrong_password, no_account);
}

ZTEST(cli_console_shared, test_06_security_events_show_only_in_a_session)
{
    log_in(ACCOUNT, ACCOUNT_PASSWORD, "> ");
    expect("crux.security: evt=access.login_ok ");
    expect("user=" ACCOUNT " ");
    expect("shared: events passed ");
    expect("> ");
    type("logout\r");
    (void)wait_for("login: ");
    pass_events();
    zassert_is_null(strstr(capture, "evt="), "\"%s\"", capture);
}

ZTEST(cli_console_shared, test_07_a_panic_writes_the_queued_text_first)
{
    /* The console and the log thread are idle at the prompt. */
    settle();
    /* With the scheduler locked neither the console nor the log thread runs. This thread hands the
     * message to the backends itself, as the log thread would, so it waits in the console's queue,
     * which nothing drains until the panic. The test's own checks come after the unlock. */
    k_sched_lock();
    crux_status_t queued = crux_log_write(CRUX_LOG_INFO, "shared", "queued before the panic");
    (void)crux_log_write(CRUX_LOG_WARN, "crux.security", "evt=before.the.panic");
    while (log_process()) {
    }
    uint32_t unprocessed = log_buffered_cnt();
    drain();
    bool written_early = strstr(capture, "queued before the panic") != NULL;
    log_panic();
    (void)crux_log_write(CRUX_LOG_WARN, "crux.security", "evt=after.the.panic");
    crux_status_t direct = crux_log_write(CRUX_LOG_ERROR, "shared", "after the panic");
    k_sched_unlock();
    settle();
    zassert_is_null(strstr(capture, "evt="), "\"%s\"", capture);
    zassert_equal(queued, CRUX_OK);
    zassert_equal(direct, CRUX_OK);
    zassert_equal(unprocessed, 0u, "the backend did not take the message before the panic");
    zassert_false(written_early, "the message went straight out instead of to the queue");
    /* In this order: the queued line, written by the panic, and then the later line. Had the panic
     * left the queue, the console would print the queued line after the later one. */
    expect("shared: queued before the panic\r\n");
    expect("shared: after the panic\r\n");
}
