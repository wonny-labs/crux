/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: the test counts the holds of the one mutex that
 * the adapter defines. */
#ifndef STAND_IN_KERNEL_H
#define STAND_IN_KERNEL_H

#include <stdlib.h>
#include <zephyr/sys/util.h>

struct k_mutex {
    int holds;
};
#define K_MUTEX_DEFINE(name) struct k_mutex name
#define K_FOREVER 0

int k_mutex_lock(struct k_mutex *mutex, int timeout);
int k_mutex_unlock(struct k_mutex *mutex);
#define k_panic() abort()

#endif
