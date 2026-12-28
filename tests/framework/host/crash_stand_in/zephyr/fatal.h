/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_crash_dump.c only: the parts of a
 * Cortex-M exception frame that the framework reads. */
#ifndef STAND_IN_FATAL_H
#define STAND_IN_FATAL_H

#include <stdint.h>

struct arch_esf {
    struct {
        uint32_t cfsr;
        uint32_t hfsr;
        uint32_t dfsr;
        uint32_t mmfar;
        uint32_t bfar;
    } extra_info;
};

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf);
_Noreturn void k_fatal_halt(unsigned int reason);

#endif
