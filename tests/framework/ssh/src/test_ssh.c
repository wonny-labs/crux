/* SPDX-License-Identifier: Apache-2.0 */

/* The framework on native_sim on the Wolf profile with SSH (CONFIG_CRUX_FRAMEWORK_SSH), built as a
 * product builds it. The image starts the framework, makes the first account over the serial
 * command line as a person would, by typing into the console's emulated UART (as
 * tests/framework/serial_only does), and then serves SSH until the driver ends it. It copies what
 * Crux Logging wrote to standard output, so that run_ssh.py on the host reads the start steps and
 * the host key fingerprint, and prints READY once the account exists.
 *
 * What this scenario cannot show: anything on a board, an account or a host key that outlives a
 * restart (the disk is a RAM disk), an armed watchdog, stack use or timing. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <crux/app.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/printk.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))
#define CONSOLE_UART DEVICE_DT_GET(DT_NODELABEL(serial_test))
#define POLL_MS 10
#define ATTEMPTS 3000

/* The same account as run_ssh.py. Test only. */
#define FIRST_USER "operator"
#define FIRST_PASSWORD "ssh scenario test password"

/* Copy what Crux Logging wrote since the last call to standard output. */
static void copy_log(void)
{
    uint8_t chunk[256];
    uint32_t got;

    log_flush();
    while ((got = uart_emul_get_tx_data(LOG_UART, chunk, sizeof chunk - 1u)) > 0u) {
        chunk[got] = '\0';
        printk("%s", (const char *)chunk);
    }
}

static char console_text[8192];
static size_t console_length;

/* Wait until the console has written text, then drop everything up to and including it. */
static bool console_expect(const char *text)
{
    const size_t length = strlen(text);

    for (int attempt = 0; attempt < ATTEMPTS; attempt++) {
        uint8_t chunk[64];
        uint32_t got;

        while ((got = uart_emul_get_tx_data(CONSOLE_UART, chunk, sizeof chunk)) > 0u) {
            if (console_length + got >= sizeof console_text) {
                return false;
            }
            memcpy(&console_text[console_length], chunk, got);
            console_length += got;
            console_text[console_length] = '\0';
        }
        const char *found = strstr(console_text, text);

        if (found != NULL) {
            const size_t end = (size_t)(found - console_text) + length;

            memmove(console_text, &console_text[end], console_length - end + 1u);
            console_length -= end;
            return true;
        }
        copy_log();
        k_msleep(POLL_MS);
    }
    printk("CONSOLE no \"%s\"; it wrote \"%s\"\n", text, console_text);
    return false;
}

/* Type a line as a terminal does: the bytes and a carriage return. */
static void console_type(const char *text)
{
    char line[96];
    const size_t length = strlen(text);

    memcpy(line, text, length);
    line[length] = '\r';
    (void)uart_emul_put_rx_data(CONSOLE_UART, (const uint8_t *)line, length + 1u);
}

static bool make_first_account(void)
{
    if (!console_expect("login: ")) {
        return false;
    }
    console_type("!setup");
    if (!console_expect("new user: ")) {
        return false;
    }
    console_type(FIRST_USER);
    if (!console_expect("password: ")) {
        return false;
    }
    console_type(FIRST_PASSWORD);
    if (!console_expect("repeat: ")) {
        return false;
    }
    console_type(FIRST_PASSWORD);
    return console_expect("account created");
}

int main(void)
{
    const crux_framework_status_t status = crux_framework_start(NULL);

    copy_log();
    if (status != CRUX_FRAMEWORK_OK) {
        printk("START failed %d\n", (int)status);
        return 1;
    }
    if (!make_first_account()) {
        copy_log();
        printk("SETUP failed\n");
        return 1;
    }
    copy_log();
    printk("READY user=%s\n", FIRST_USER);
    for (;;) {
        copy_log();
        k_msleep(100);
    }
    return 0;
}
