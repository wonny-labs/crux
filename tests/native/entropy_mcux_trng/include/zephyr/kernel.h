/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Host stand-in for the k_mutex part of <zephyr/kernel.h>. model.c implements the calls on a
 * modelled single-core, priority-preemptive scheduler: a contended lock blocks the caller, and the
 * unlock hands the mutex to the waiter, as Zephyr's k_mutex_unlock() does.
 */
#pragma once

#include <stdint.h>

typedef struct {
    int64_t ticks;
} k_timeout_t;

#define K_FOREVER ((k_timeout_t){.ticks = -1})

struct k_mutex {
    int owner;
    uint32_t lock_count;
    int waiter;
};

#define K_MUTEX_DEFINE(name) struct k_mutex name = {.owner = 0, .lock_count = 0, .waiter = 0}

int k_mutex_lock(struct k_mutex *mutex, k_timeout_t timeout);
int k_mutex_unlock(struct k_mutex *mutex);
