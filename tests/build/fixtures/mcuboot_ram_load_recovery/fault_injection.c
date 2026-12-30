/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MCUboot's own control-flow counter, with a panic that the test can see. MCUboot's panic is an
 * endless loop in assembly for the target.
 */
#include "bootutil/fault_injection_hardening.h"

#undef FIH_ENABLE_GLOBAL_FAIL
#include "fault_injection_hardening.c"

#include <stdio.h>
#include <stdlib.h>

void fih_panic_loop(void)
{
    printf("MCUboot stopped in its fault injection panic\n");
    exit(3);
}
