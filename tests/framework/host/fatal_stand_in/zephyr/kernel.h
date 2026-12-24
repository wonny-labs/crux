/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_fatal_handler.c only. */
#ifndef STAND_IN_KERNEL_H
#define STAND_IN_KERNEL_H

#include <stdint.h>

#define ARG_UNUSED(x) (void)(x)

/* 1 for a macro that is defined as 1, otherwise 0, as Zephyr's IS_ENABLED(). */
#define IS_ENABLED(option) STAND_IN_IS_ENABLED_1(option)
#define STAND_IN_IS_ENABLED_1(value) STAND_IN_IS_ENABLED_2(STAND_IN_ONE_##value)
#define STAND_IN_ONE_1 unused,
#define STAND_IN_IS_ENABLED_2(one_or_junk) STAND_IN_SECOND(one_or_junk 1, 0, 0)
#define STAND_IN_SECOND(ignored, value, ...) value

typedef struct k_thread *k_tid_t;

k_tid_t k_current_get(void);
const char *k_thread_name_get(k_tid_t thread);
uint32_t k_uptime_get_32(void);

#endif
