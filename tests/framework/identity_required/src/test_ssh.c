/* SPDX-License-Identifier: Apache-2.0 */

/* SSH beside web management on a blank volume (CRUX_IDENTITY_SCENARIO, ADR-0034). With
 * CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY the boot leaves both off and writes no key to the
 * credential store. Without the option, the control, both start, so the first case does not pass
 * only because one of them never starts in this image. */

#include <stdbool.h>
#include <string.h>

#include <crux/app.h>
#include <crux/credential_store.h>
#include <zephyr/device.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))
#define IDENTITY_REQUIRED IS_ENABLED(CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY)

static char log_text[32768];

static const char *read_log(void)
{
    log_flush();
    const uint32_t length =
        uart_emul_get_tx_data(LOG_UART, (uint8_t *)log_text, sizeof log_text - 1u);

    log_text[length] = '\0';
    return log_text;
}

static bool listens(uint16_t port)
{
    struct net_sockaddr_in address = {.sin_family = NET_AF_INET, .sin_port = net_htons(port)};
    const int fd = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);

    zassert_true(fd >= 0, "no socket for the check");
    zassert_equal(zsock_inet_pton(NET_AF_INET, "127.0.0.1", &address.sin_addr), 1);
    const bool connected =
        zsock_connect(fd, (struct net_sockaddr *)&address, sizeof address) == 0;

    (void)zsock_close(fd);
    return connected;
}

ZTEST_SUITE(identity_ssh, NULL, NULL, NULL, NULL, NULL);

ZTEST(identity_ssh, test_a_missing_identity_leaves_the_web_and_ssh_off)
{
    crux_credential_store_info_t info;

    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    const char *log = read_log();

    zassert_equal(strstr(log, "device identity missing: safe mode for this boot") != NULL,
                  IDENTITY_REQUIRED, "%s", log);
    zassert_equal(strstr(log, "https management started") == NULL, IDENTITY_REQUIRED, "%s", log);
    zassert_equal(strstr(log, "ssh started on port") == NULL, IDENTITY_REQUIRED, "%s", log);
    zassert_equal(strstr(log, "phase ssh failed") != NULL, IDENTITY_REQUIRED, "%s", log);
    zassert_equal(!listens(CONFIG_CRUX_WEB_PORT), IDENTITY_REQUIRED);
    zassert_equal(!listens(CONFIG_CRUX_SSH_PORT), IDENTITY_REQUIRED);
    zassert_equal(crux_credential_store_get_info(&info), CRUX_OK);
    zassert_equal(info.state == CRUX_CREDENTIAL_STATE_EMPTY, IDENTITY_REQUIRED, "state=%d",
                  (int)info.state);
}
