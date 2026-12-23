/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim with web management off (CONFIG_CRUX_FRAMEWORK_ACCESS without
 * CONFIG_CRUX_FRAMEWORK_MANAGEMENT), built as a product builds it. The image has Crux Access, the
 * credential store, the security events, the configuration and status services and the Crux serial
 * console, and no TLS certificate, web server or listener. The test types into the console's
 * emulated UART as a person types at a terminal: the first-account setup, a login and the status
 * command.
 *
 * One image runs the cases in order, because the start function runs once per program.
 *
 * What this scenario cannot show: anything on a board, the board's UART for the console, an account
 * that outlives a restart (the disk is a RAM disk), an armed watchdog, stack use or timing. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))
#define CONSOLE_UART DEVICE_DT_GET(DT_NODELABEL(serial_test))
/* The console polls in steps of this length, up to the number of attempts. */
#define CONSOLE_POLL_MS 10
#define CONSOLE_ATTEMPTS 1000

#define FIRST_USER "operator"
/* Made of words that no prompt, reply or status text of the console contains, so that the echo
 * check below can look for each word. */
#define FIRST_PASSWORD "quokka vexillum zymurgy"
#define WRONG_PASSWORD "jackdaw wyvern xylophone"

static char log_text[32768];
static size_t log_length;

/* Everything that Crux Logging wrote since the last call, appended to what was read before. */
static const char *drain_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text + log_length,
                                        sizeof log_text - 1u - log_length);
    log_text[log_length] = '\0';
    zassert_true(log_length < sizeof log_text - 1u, "the log buffer is full");
    return log_text;
}

/* What the console has written and no expectation has consumed yet. */
static char console_text[8192];
static size_t console_length;

/* Fail when the console text holds any word of the password. */
static void check_not_echoed(const char *password)
{
    const char *word = password;

    while (*word != '\0') {
        const size_t length = strcspn(word, " ");
        char part[32];

        zassert_true(length > 0u && length < sizeof part, "a password word of %u bytes",
                     (unsigned)length);
        memcpy(part, word, length);
        part[length] = '\0';
        zassert_is_null(strstr(console_text, part), "a password was echoed: %s", part);
        word += length;
        word += strspn(word, " ");
    }
}

static void console_drain(void)
{
    uint8_t chunk[64];
    uint32_t got;

    while ((got = uart_emul_get_tx_data(CONSOLE_UART, chunk, sizeof chunk)) > 0u) {
        zassert_true(console_length + got < sizeof console_text, "the console wrote too much");
        memcpy(&console_text[console_length], chunk, got);
        console_length += got;
        console_text[console_length] = '\0';
        /* A password is read without echo: no word of one comes back. */
        check_not_echoed(FIRST_PASSWORD);
        check_not_echoed(WRONG_PASSWORD);
    }
}

/* Wait for the console to write text, copy what came before it into out (when out is not NULL) and
 * drop both. With first, nothing may come before it. */
static void console_take_until(const char *text, char *out, size_t capacity, bool first)
{
    const size_t length = strlen(text);

    for (int attempt = 0; attempt < CONSOLE_ATTEMPTS; attempt++) {
        console_drain();
        const char *found = strstr(console_text, text);

        if (first && console_length >= length) {
            zassert_equal(strncmp(console_text, text, length), 0, "first output: %s", console_text);
        }
        if (found != NULL) {
            const size_t before = (size_t)(found - console_text);

            if (out != NULL) {
                const size_t copied = before < capacity - 1u ? before : capacity - 1u;

                memcpy(out, console_text, copied);
                out[copied] = '\0';
            }
            memmove(console_text, &console_text[before + length],
                    console_length - before - length + 1u);
            console_length -= before + length;
            return;
        }
        k_msleep(CONSOLE_POLL_MS);
    }
    zassert_unreachable("the console did not write \"%s\"; it wrote \"%s\"", text, console_text);
}

static void console_expect(const char *text, bool first)
{
    console_take_until(text, NULL, 0u, first);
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

ZTEST_SUITE(serial_only, NULL, NULL, NULL, NULL, NULL);

/* The start runs every step that the build has: the device services step in place of web
 * management, and no listener. */
ZTEST(serial_only, test_01_start_runs_every_phase_without_web_management)
{
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    const char *log = drain_log();
    const char *clock = strstr(log, "phase clock ok");
    const char *storage = strstr(log, "phase storage access ok");
    const char *services = strstr(log, "phase device services ok");
    const char *cli = strstr(log, "phase command line ok");
    const char *application = strstr(log, "phase application ok");

    zassert_true(clock != NULL && storage != NULL && services != NULL && cli != NULL &&
                     application != NULL,
                 "%s", log);
    zassert_true(clock < storage && storage < services && services < cli && cli < application, "%s",
                 log);
    zassert_not_null(strstr(log, "startup done phases=6 failed=0"), "%s", log);
    zassert_not_null(strstr(log, "serial command line started on crux-serial0"), "%s", log);
    zassert_is_null(strstr(log, "phase web management"), "%s", log);
    zassert_is_null(strstr(log, "https management started"), "%s", log);
    zassert_is_null(strstr(log, "tls certificate"), "%s", log);
}

/* A new image has no account: the console prints its login prompt and nothing before it, and a
 * login is refused. */
ZTEST(serial_only, test_02_the_console_prompts_first_and_refuses_a_login_without_accounts)
{
    zassert_true(device_is_ready(CONSOLE_UART));
    console_expect("login: ", true);
    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(WRONG_PASSWORD);
    console_expect("login failed", false);
    console_expect("login: ", false);
}

/* The first account is made over the serial command line, from typed input. */
ZTEST(serial_only, test_03_setup_creates_the_first_account)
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
ZTEST(serial_only, test_04_a_second_setup_is_refused)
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

/* The first account logs in and reads the status service through the status command. The status
 * service runs without web management, and it has no certificate item, because the image has no TLS
 * certificate. */
ZTEST(serial_only, test_05_the_first_account_logs_in_and_reads_the_status)
{
    static char listing[8192];

    console_type(FIRST_USER);
    console_expect("password: ", false);
    console_type(FIRST_PASSWORD);
    console_expect("> ", false);
    console_type("status");
    /* No watchdog behind the alias, as in the base scenario, so the device is degraded. */
    console_expect("{\"name\":\"device.state\",\"status\":\"ok\",\"type\":\"text\","
                   "\"value\":\"degraded\"}",
                   false);
    console_expect("{\"name\":\"device.safe_mode\",\"status\":\"ok\",\"type\":\"bool\","
                   "\"value\":false}",
                   false);
    /* The rest of the listing, up to the prompt: the certificate item, which comes last in an image
     * with web management, is absent. */
    console_take_until("> ", listing, sizeof listing, false);
    zassert_not_null(strstr(listing, "device.health.command-line"), "%s", listing);
    zassert_is_null(strstr(listing, "device.certificate"), "%s", listing);
    console_type("logout");
    console_expect("login: ", false);
}
