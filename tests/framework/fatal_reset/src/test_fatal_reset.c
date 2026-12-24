/* SPDX-License-Identifier: Apache-2.0 */

/* The scenario of the reset after a fatal error. One run, five boots, no watchdog: only the fatal
 * error handler can start the next boot, because a halt ends the simulated process.
 *
 *   1. A fault while the drivers start, before Zephyr's default priority of the retention device
 *      (86): the framework's default (41) makes the retained region ready in time.
 *   2. A fault in an init function of the application.
 *   3. A fault in interrupt context, before main().
 *   4. Startup step 1 runs for the first time: it counts three faults, so the boot is in safe mode.
 *      Then a fault in interrupt context, where crux_system_reset() would refuse.
 *   5. The record of boot 4 is reported, and the counter stays at the threshold.
 *
 * native_sim has no fault exception and no caches, so a real fault in a handler, in a thread
 * without stack left and the kept RAM are board facts. */

#include <crux/framework.h>
#include <zephyr/init.h>
#include <zephyr/irq_offload.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "scenario.h"

static int boot;

static void fault_in_interrupt(const void *unused)
{
    ARG_UNUSED(unused);
    k_panic();
}

static int while_drivers_start(void)
{
    boot = scenario_boot_number();
    if (boot == 1) {
        printk("\nfatal reset scenario boot 1: fault while the drivers start\n");
        k_panic();
    }
    return 0;
}

static int application_init(void)
{
    if (boot == 2) {
        printk("\nfatal reset scenario boot 2: fault in an init function of the application\n");
        k_panic();
    }
    if (boot == 3) {
        printk("\nfatal reset scenario boot 3: fault in an interrupt before main\n");
        irq_offload(fault_in_interrupt, NULL);
    }
    return 0;
}

/* 60 is Zephyr's default for Ethernet drivers: after 41 and before 86. */
SYS_INIT(while_drivers_start, POST_KERNEL, 60);
SYS_INIT(application_init, APPLICATION, 90);

int main(void)
{
    scenario_forward_log();
    scenario_say(boot == 4 ? "fatal reset scenario boot 4" : "fatal reset scenario boot 5");
    if (crux_framework_start(NULL) != CRUX_FRAMEWORK_OK) {
        scenario_say("fatal reset scenario FAILED: the start function");
    }
    if (boot == 4) {
        scenario_say("fatal reset scenario: fault in an interrupt after startup");
        irq_offload(fault_in_interrupt, NULL);
    }
    scenario_say("fatal reset scenario done");
    for (;;) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
