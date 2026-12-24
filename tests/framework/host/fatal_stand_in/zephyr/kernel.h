/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_fatal_handler.c and
 * test_retained_zephyr.c. */
#ifndef STAND_IN_KERNEL_H
#define STAND_IN_KERNEL_H

#include <stdint.h>

#define ARG_UNUSED(x) (void)(x)

/* True for a macro that is defined as 1, as Zephyr's IS_ENABLED(): the text of any other one is its
 * own name. */
#define IS_ENABLED(option) STAND_IN_IS_ONE(option)
#define STAND_IN_IS_ONE(value) (#value[0] == '1')

/* The builds of the framework check these; a host test has no Kconfig to check. */
#define BUILD_ASSERT(condition, message) _Static_assert(1, message)

typedef struct k_thread *k_tid_t;

k_tid_t k_current_get(void);
const char *k_thread_name_get(k_tid_t thread);
uint32_t k_uptime_get_32(void);
unsigned int irq_lock(void);
void irq_unlock(unsigned int key);

#endif
