/* SPDX-License-Identifier: Apache-2.0 */

/* A thread that prints the MBEDTLS-MEASURE and SSH-MEASURE lines for driver.py when a peak changed.
 * Test only. The image itself is tests/framework/ssh/src/test_ssh.c. */

#include "crux_native_management_ssh.h"

#include <zephyr/kernel.h>

#define REPORT_PERIOD_MS 500

static void report(void *a, void *b, void *c)
{
    ARG_UNUSED(a);
    ARG_UNUSED(b);
    ARG_UNUSED(c);
    for (;;) {
        crux_native_management_ssh_report();
        k_msleep(REPORT_PERIOD_MS);
    }
}

K_THREAD_DEFINE(report_thread, 8192, report, NULL, NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0,
                0);
