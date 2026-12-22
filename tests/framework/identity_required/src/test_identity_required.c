/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim with CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY, built as a
 * product builds it. The RAM disk is blank, so the volume holds no device identity: the TLS
 * certificate start runs with Crux's require_existing_identity and refuses, nothing is written to
 * the credential store, web management stays off and the boot enters safe mode (specification
 * section 5.5, gap C9). The serial command line still serves, as the operator's path.
 *
 * One image runs the cases in order, because the start function runs once per program.
 *
 * What this scenario cannot show: a prepared volume that holds the identity (the disk is blank at
 * every start), the recovery by device preparation, anything on a board, an armed watchdog, stack
 * use or timing. That Crux leaves both slots of the store unchanged on the refusal is shown by
 * Crux's own host test (tests/tls_certificate/store.c); here the store still reads empty. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <crux/credential_store.h>
#include <crux/tls_certificate_start.h>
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

/* What the framework passed to Crux's TLS certificate start, and what Crux answered. */
static unsigned tls_starts;
static bool tls_required_existing;
static crux_tls_certificate_result_t tls_result = CRUX_TLS_CERTIFICATE_OK;

// NOLINTBEGIN(bugprone-reserved-identifier): the names that GNU ld's --wrap gives.
crux_tls_certificate_result_t
__real_crux_tls_certificate_start(const crux_tls_certificate_options_t *options,
                                  crux_tls_certificate_start_t *how);
crux_tls_certificate_result_t
__wrap_crux_tls_certificate_start(const crux_tls_certificate_options_t *options,
                                  crux_tls_certificate_start_t *how);

crux_tls_certificate_result_t
__wrap_crux_tls_certificate_start(const crux_tls_certificate_options_t *options,
                                  crux_tls_certificate_start_t *how)
{
    tls_starts++;
    tls_required_existing = options != NULL && options->require_existing_identity;
    tls_result = __real_crux_tls_certificate_start(options, how);
    return tls_result;
}
// NOLINTEND(bugprone-reserved-identifier)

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
        /* A password is read without echo: no word of it comes back. */
        check_not_echoed(FIRST_PASSWORD);
    }
}

/* Wait for the console to write text, copy what came before it into out (when out is not NULL) and
 * drop both. */
static void console_take_until(const char *text, char *out, size_t capacity)
{
    const size_t length = strlen(text);

    for (int attempt = 0; attempt < CONSOLE_ATTEMPTS; attempt++) {
        console_drain();
        const char *found = strstr(console_text, text);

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

static void console_expect(const char *text)
{
    console_take_until(text, NULL, 0u);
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

ZTEST_SUITE(identity_required, NULL, NULL, NULL, NULL, NULL);

/* The start asks Crux to require an existing identity; Crux refuses the blank volume, the framework
 * enters safe mode for this boot, and web management stays off. */
ZTEST(identity_required, test_01_a_missing_identity_is_refused_and_the_boot_enters_safe_mode)
{
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    const char *log = drain_log();

    zassert_equal(tls_starts, 1u);
    zassert_true(tls_required_existing, "the start did not require an existing identity");
    zassert_equal(tls_result, CRUX_TLS_CERTIFICATE_ERR_NO_IDENTITY, "result=%d", (int)tls_result);
    zassert_not_null(strstr(log, "device identity missing: safe mode for this boot"), "%s", log);
    zassert_not_null(strstr(log, "phase web management failed"), "%s", log);
    zassert_not_null(strstr(log, "phase command line ok"), "%s", log);
    zassert_not_null(strstr(log, "startup done phases="), "%s", log);
    zassert_is_null(strstr(log, "https management started"), "%s", log);
    zassert_is_null(strstr(log, "certificate sha256="), "%s", log);
}

/* Nothing was written: the credential store still reads empty, and no certificate is active. */
ZTEST(identity_required, test_02_the_refusal_writes_nothing_to_the_credential_store)
{
    crux_credential_store_info_t info;
    char fingerprint[CRUX_TLS_CERTIFICATE_FINGERPRINT_TEXT_SIZE];

    zassert_equal(crux_credential_store_get_info(&info), CRUX_OK);
    zassert_equal(info.state, CRUX_CREDENTIAL_STATE_EMPTY, "state=%d", (int)info.state);
    zassert_equal(crux_tls_certificate_fingerprint(fingerprint),
                  CRUX_TLS_CERTIFICATE_ERR_NOT_READY);
}

/* The serial command line serves in safe mode: the first account is made, and the status shows safe
 * mode and the missing identity. */
ZTEST(identity_required, test_03_the_status_shows_safe_mode_and_the_missing_identity)
{
    static char listing[8192];

    zassert_true(device_is_ready(CONSOLE_UART));
    console_expect("login: ");
    console_type("!setup");
    console_expect("new user: ");
    console_type(FIRST_USER);
    console_expect("password: ");
    console_type(FIRST_PASSWORD);
    console_expect("repeat: ");
    console_type(FIRST_PASSWORD);
    console_expect("account created");
    console_expect("login: ");
    console_type(FIRST_USER);
    console_expect("password: ");
    console_type(FIRST_PASSWORD);
    console_expect("> ");
    console_type("status");
    console_expect("{\"name\":\"device.safe_mode\",\"status\":\"ok\",\"type\":\"bool\","
                   "\"value\":true}");
    console_take_until("> ", listing, sizeof listing);
    const char *certificate = strstr(listing, "device.certificate");

    zassert_not_null(certificate, "%s", listing);
    zassert_not_null(strstr(certificate, "identity missing"), "%s", listing);
    console_type("logout");
    console_expect("login: ");
}
