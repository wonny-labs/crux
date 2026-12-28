/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_fatal_handler.c only. */
#ifndef STAND_IN_FATAL_H
#define STAND_IN_FATAL_H

struct arch_esf;

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf);
_Noreturn void k_fatal_halt(unsigned int reason);

#endif
