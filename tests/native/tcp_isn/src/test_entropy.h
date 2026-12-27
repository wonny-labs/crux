/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_ISN_TEST_ENTROPY_H
#define CRUX_ISN_TEST_ENTROPY_H

#include <zephyr/kernel.h>

/* Zero: reads work. Else: every read fails with this (negative) value. */
extern volatile int crux_test_entropy_result;
unsigned int crux_test_entropy_reads(void);
/* The thread that made the last read, NULL before the first. */
const struct k_thread *crux_test_entropy_last_reader(void);

#endif
