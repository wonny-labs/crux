/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FAKE_CRUX_SYSTEM_H
#define FAKE_CRUX_SYSTEM_H

/*
 * The host build of framework/src/recovery.c needs only the reset cause flags of Crux's public
 * header <crux/system.h>, for the checks that boot_record.h has the same values. The host tests
 * build without the Crux tree, so this file gives the six flags that recovery.c checks, with the
 * values of components/system/include/crux/system.h at the Crux commit that west.yml pins. The
 * Zephyr builds use the real header, so the checks there compare with Crux itself.
 */

enum {
    CRUX_RESET_CAUSE_POR = 1u << 0,
    CRUX_RESET_CAUSE_PIN = 1u << 1,
    CRUX_RESET_CAUSE_SOFTWARE = 1u << 2,
    CRUX_RESET_CAUSE_WATCHDOG = 1u << 3,
    CRUX_RESET_CAUSE_DEBUG = 1u << 4,
    CRUX_RESET_CAUSE_CPU_LOCKUP = 1u << 5,
};

#endif
