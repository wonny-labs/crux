/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The boot protection report with the core built with CRUX_UPDATE_AGENT_BOOT_PROTECTION: a start
 * reads the state once and reports every state other than ON once, and its result and state do not
 * depend on it. Built over the default core as well, where no boot protection port is called.
 */
#include "common.h"
#include "update_agent_port.h"

#if defined(CRUX_UPDATE_AGENT_BOOT_PROTECTION)
#define BUILT_IN 1u
#else
#define BUILT_IN 0u
#endif

/* A start with this state. It ends as without the option: OK and IDLE, with no write. */
static void start_with(int state)
{
    medium_init();
    medium_boot_protection_set(state);
    start_ok();
    CHECK_INT(CRUX_UPDATE_STATE_IDLE, state_now());
    CHECK_INT(0, medium_op_count());
    CHECK_INT(BUILT_IN, medium_boot_protection_reads());
}

int main(void)
{
    CASE("boot_protection_on: read once, no report");
    start_with(CRUX_UPDATE_PORT_BOOT_PROTECTION_ON);
    CHECK_INT(0, medium_boot_protection_reports());

    CASE("boot_protection_off: one report, readable, and the start goes on");
    start_with(CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF);
    CHECK_INT(BUILT_IN, medium_boot_protection_reports());
    CHECK_INT(BUILT_IN, medium_boot_protection_readable());

    CASE("boot_protection_unreadable: one report, not readable");
    start_with(CRUX_UPDATE_PORT_BOOT_PROTECTION_UNREADABLE);
    CHECK_INT(BUILT_IN, medium_boot_protection_reports());
    CHECK(!medium_boot_protection_readable());

    CASE("boot_protection_unknown_value: as unreadable, never as protected");
    start_with(CRUX_UPDATE_PORT_BOOT_PROTECTION_ON + 1);
    CHECK_INT(BUILT_IN, medium_boot_protection_reports());
    CHECK(!medium_boot_protection_readable());

    CASE("boot_protection_once_per_boot: a second start adds nothing");
    start_with(CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF);
    start_ok();
    CHECK_INT(BUILT_IN, medium_boot_protection_reads());
    CHECK_INT(BUILT_IN, medium_boot_protection_reports());

    CASE("boot_protection_once_per_boot: the next boot reads and reports again");
    reboot_and_start();
    CHECK_INT(2u * BUILT_IN, medium_boot_protection_reads());
    CHECK_INT(2u * BUILT_IN, medium_boot_protection_reports());

    CASE("boot_protection_refused_call: a start with a bad argument reads nothing");
    medium_init();
    medium_boot_protection_set(CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF);
    CHECK_INT(CRUX_UPDATE_ERR_INVALID_ARGUMENT, crux_update_start(NULL));
    CHECK_INT(0, medium_boot_protection_reads());
    start_ok();
    CHECK_INT(BUILT_IN, medium_boot_protection_reports());

    CASE("boot_protection_without_image_state: reported when the agent itself cannot start");
    medium_init();
    medium_boot_protection_set(CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF);
    image_state_host_shared_set_absent(true);
    CHECK_INT(CRUX_UPDATE_ERR_NOT_READY, crux_update_start(&medium_config));
    CHECK_INT(CRUX_UPDATE_STATE_UNAVAILABLE, state_now());
    CHECK_INT(BUILT_IN, medium_boot_protection_reports());

    return harness_finish("update_agent_boot_protection");
}
