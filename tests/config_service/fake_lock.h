/* SPDX-License-Identifier: Apache-2.0 */
/* A fake of <crux/sync.h> for a test in which one thread runs at a time: the mutex plays the saves
 * of other threads, which hold the service's lock. A semaphore is never given in time, and no
 * thread can be created. It replaces Crux Sync and Crux Thread in the program that links it. */
#ifndef CRUX_CONFIG_SERVICE_FAKE_LOCK_H
#define CRUX_CONFIG_SERVICE_FAKE_LOCK_H

#include <stdbool.h>
#include <stdint.h>

/* The next saves of other threads, one after the other: a poll finds each busy, and a caller that
 * waits gets the lock when one has ended. */
void fake_lock_set_saves(int saves);
int fake_lock_saves_left(void);

/* The save that holds the lock does not end: every wait times out. */
void fake_lock_set_stuck(void);

/* How long each wait for one of those saves takes; the caller's whole timeout when it is stuck. */
void fake_lock_set_wait_ms(uint32_t milliseconds);

/* How often a caller waited, and for how long in all. */
int fake_lock_waits(void);
uint64_t fake_lock_waited_ms(void);

/* True once the thread of the test locked a mutex that it already held. */
bool fake_lock_misused(void);

#endif
