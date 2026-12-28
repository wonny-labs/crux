/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_fatal_handler.c only. */
#ifndef STAND_IN_REBOOT_H
#define STAND_IN_REBOOT_H

#define SYS_REBOOT_WARM 0
#define SYS_REBOOT_COLD 1

_Noreturn void sys_reboot(int type);

#endif
