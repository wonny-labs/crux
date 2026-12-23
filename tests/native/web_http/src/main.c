/* SPDX-License-Identifier: Apache-2.0 */
/* Starts the adapter on plain HTTP over the native socket offload. test_driver.py is the client. */
#include "web_probe.h"

#include <zephyr/kernel.h>

/* A start with an address that is none must fail and leave the server stopped: Zephyr's server
 * would listen on every address instead. The start below then succeeds, so nothing remained
 * started. */
static bool wrong_addresses_refused(void)
{
    static const char *const wrong[] = {"", "127.0.0.300", "localhost",
                                        "127.0.0.1000000000000000000000000000000000000000000000"};

    for (size_t index = 0; index < ARRAY_SIZE(wrong); ++index) {
        const crux_web_config_t config = {.bind_address = wrong[index]};

        if (crux_web_start(&config) != CRUX_WEB_ERR_INVALID_ARGUMENT) {
            return false;
        }
    }
    return true;
}

int main(void)
{
    static const crux_web_config_t config = {
        .authenticate = web_probe_authenticate,
        .request_deadline_ms = CONFIG_CRUX_WEB_REQUEST_DEADLINE_MS,
        .handler_limit_ms = 100u,
    };

    web_probe_fill_large_body();
    if (!wrong_addresses_refused()) {
        printk("CRUX_WEB_WRONG_ADDRESS_ACCEPTED\n");
        return 1;
    }
    if (crux_web_start(&config) != CRUX_WEB_OK) {
        printk("CRUX_WEB_START_FAILED\n");
        return 1;
    }
    printk("CRUX_WEB_READY %d\n", CONFIG_CRUX_WEB_PORT);
    web_probe_serve_second_start(&config);
    return 0;
}
