/* SPDX-License-Identifier: Apache-2.0 */
/* A fake of the mutex calls of <crux/sync.h> for a test with one thread: it plays the saves of
 * other threads, which hold the service's lock. It replaces Crux Sync in the program that links it.
 */
#ifndef CRUX_CONFIG_SERVICE_FAKE_LOCK_H
#define CRUX_CONFIG_SERVICE_FAKE_LOCK_H

#include <stdbool.h>

/* The next saves of other threads, one after the other: a poll finds each busy, and a caller that
 * waits gets the lock when one has ended. */
void fake_lock_set_saves(int saves);
int fake_lock_saves_left(void);

/* The save that holds the lock does not end: every wait times out. */
void fake_lock_set_stuck(void);

/* How often a caller waited. */
int fake_lock_waits(void);

/* True once the thread of the test locked a mutex that it already held. */
bool fake_lock_misused(void);

#endif
