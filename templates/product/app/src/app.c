/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The product's application: the descriptor that main.c passes to the framework, and its four
 * entries. The framework calls them on its application thread (<crux/app.h> states the rules of
 * each entry).
 *
 * The entries do nothing yet except log. Replace each body with the product's own work:
 *   init        register the watchdog channels, status items and parameter tables that the product
 *               needs (crux_app_channel_register() and <crux/app_management.h>);
 *               nothing is registered later;
 *   start       create the product's threads with Zephyr, each feeding its own channel;
 *   stop        end every thread that start created, then return;
 *   safe_state  put the outputs into the product's safe state; it never blocks, takes no lock,
 *               allocates nothing and logs nothing.
 */

#include <stddef.h>

#include <crux/app.h>
#include <crux/logging.h>

#include "app.h"

/* The log tag of the product's records. The repository's logging/log_sources.c declares it, so the
 * lines print as "app.product: init". Declare each further tag there too. */
#define PRODUCT_LOG_TAG "product"

static void product_log(const char *text)
{
    (void)crux_log_write(CRUX_LOG_INFO, PRODUCT_LOG_TAG, text);
}

static int product_init(crux_app_context_t *context)
{
    (void)context;
    product_log("init");
    return 0;
}

static int product_start(crux_app_context_t *context)
{
    (void)context;
    product_log("start");
    return 0;
}

static int product_stop(crux_app_context_t *context, crux_app_stop_reason_t reason)
{
    (void)context;
    (void)reason;
    product_log("stop");
    return 0;
}

static void product_safe_state(crux_app_context_t *context)
{
    (void)context;
}

const crux_app_t product_app = {
    .init = product_init,
    .start = product_start,
    .stop = product_stop,
    .safe_state = product_safe_state,
    .user_data = NULL,
};
