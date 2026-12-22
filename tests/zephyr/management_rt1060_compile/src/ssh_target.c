/* SPDX-License-Identifier: Apache-2.0 */
/*
 * SSH start for the RT1060-EVKB bench image. It repeats
 * tests/native/management_composition/composition/ crux_native_management_ssh.c without its
 * native_sim parts (the test arguments, the heap report and the stack probe), through the public
 * composition interface only. The host key is in test form (D5): the store generates it from the
 * bench's entropy. The start wipes its copy once the provider holds its own. That is allowed only
 * under the bench declaration, and the listener is bound to the bench address only (D10,
 * CONFIG_CRUX_SSH_BIND_ADDRESS). See docs/rt1060-management-image-feasibility.md.
 */
#include "ssh_target.h"

#include "bench_guard.h"

#ifndef CONFIG_CRUX_BENCH_TEST_HOST_KEY
#error                                                                                             \
    "The test host key form is declared only with CONFIG_CRUX_BENCH_TEST_HOST_KEY of the bench image"
#endif

#include <crux/ssh_zephyr.h>

#include <zephyr/sys/printk.h>

bool crux_mgmt_rt1060_ssh_start(void)
{
    char fingerprint[CRUX_SSH_FINGERPRINT_SIZE];
    crux_status_t status = crux_ssh_start();

    if (status != CRUX_OK) {
        /* The status tells a refused Access or host key from a listener that did not start. */
        printk("SSH start failed: status %d\n", (int)status);
        printk("SSH-HOST-KEY unavailable\n");
        return false;
    }
    status = crux_ssh_host_key_fingerprint(fingerprint, sizeof(fingerprint));
    if (status != CRUX_OK) {
        printk("SSH fingerprint failed: status %d\n", (int)status);
        printk("SSH-HOST-KEY unavailable\n");
        (void)crux_ssh_stop();
        return false;
    }
    /* The fingerprint is public. The key itself is never printed. */
    printk("SSH-HOST-KEY %s\n", fingerprint);
    return true;
}
