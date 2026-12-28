/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Included ahead of the core's source by a test build only: every atomic load of the core then
 * calls atomic_load_hook() after it has read its value. A suite uses the call to run another
 * thread at a point that the scheduler reaches only by chance.
 */
#ifndef CRUX_UPDATE_AGENT_TEST_ATOMIC_LOAD_HOOK_H
#define CRUX_UPDATE_AGENT_TEST_ATOMIC_LOAD_HOOK_H

#include <stdatomic.h>
#include <stdbool.h>

/* The suite defines it. It runs in the thread that made the load. */
void atomic_load_hook(void);

static inline bool hooked_load_bool(atomic_bool *object, memory_order order)
{
    bool value = atomic_load_explicit(object, order);
    atomic_load_hook();
    return value;
}

static inline int hooked_load_int(atomic_int *object, memory_order order)
{
    int value = atomic_load_explicit(object, order);
    atomic_load_hook();
    return value;
}

static inline unsigned hooked_load_uint(atomic_uint *object, memory_order order)
{
    unsigned value = atomic_load_explicit(object, order);
    atomic_load_hook();
    return value;
}

#undef atomic_load_explicit
#define atomic_load_explicit(object, order)                                                        \
    _Generic((object),                                                                             \
        atomic_bool *: hooked_load_bool,                                                           \
        atomic_int *: hooked_load_int,                                                             \
        atomic_uint *: hooked_load_uint)((object), (order))
#undef atomic_load
#define atomic_load(object) atomic_load_explicit((object), memory_order_seq_cst)

#endif /* CRUX_UPDATE_AGENT_TEST_ATOMIC_LOAD_HOOK_H */
