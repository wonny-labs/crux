/* SPDX-License-Identifier: Apache-2.0 */
#include "fake_lock.h"

#include <crux/sync.h>
#include <crux/thread.h>

#include <stdint.h>
#include <string.h>

static int foreign_saves;
static bool stuck;
static bool held;
static bool misused;
static int waits;
static uint32_t wait_ms;
static uint64_t waited_ms;

void fake_lock_set_saves(int saves)
{
    foreign_saves = saves;
}

int fake_lock_saves_left(void)
{
    return foreign_saves;
}

void fake_lock_set_stuck(void)
{
    stuck = true;
}

int fake_lock_waits(void)
{
    return waits;
}

void fake_lock_set_wait_ms(uint32_t milliseconds)
{
    wait_ms = milliseconds;
}

uint64_t fake_lock_waited_ms(void)
{
    return waited_ms;
}

bool fake_lock_misused(void)
{
    return misused;
}

crux_status_t crux_mutex_create(crux_mutex_t *out)
{
    memset(out, 0, sizeof *out);
    return CRUX_OK;
}

crux_status_t crux_mutex_lock(crux_mutex_t mutex, uint32_t timeout_ms)
{
    (void)mutex;
    misused = misused || held;
    if (stuck || foreign_saves > 0) {
        if (timeout_ms == 0u) {
            return CRUX_ERR_BUSY;
        }
        waits++;
        if (stuck || wait_ms > timeout_ms) {
            waited_ms += timeout_ms;
            return CRUX_ERR_TIMEOUT;
        }
        waited_ms += wait_ms;
        foreign_saves--;
    }
    held = true;
    return CRUX_OK;
}

crux_status_t crux_mutex_unlock(crux_mutex_t mutex)
{
    (void)mutex;
    held = false;
    return CRUX_OK;
}

crux_status_t crux_mutex_destroy(crux_mutex_t *mutex)
{
    memset(mutex, 0, sizeof *mutex);
    return CRUX_OK;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the public API fixes this signature
crux_status_t crux_semaphore_create(uint32_t initial, uint32_t maximum, crux_semaphore_t *out)
{
    (void)initial;
    (void)maximum;
    memset(out, 0, sizeof *out);
    return CRUX_OK;
}

crux_status_t crux_semaphore_take(crux_semaphore_t semaphore, uint32_t timeout_ms)
{
    (void)semaphore;
    return timeout_ms == 0u ? CRUX_ERR_BUSY : CRUX_ERR_TIMEOUT;
}

crux_status_t crux_semaphore_give(crux_semaphore_t semaphore)
{
    (void)semaphore;
    return CRUX_OK;
}

crux_status_t crux_thread_create(const crux_thread_options_t *options, crux_thread_entry_t entry,
                                 void *argument, crux_thread_t *out)
{
    (void)options;
    (void)entry;
    (void)argument;
    (void)out;
    return CRUX_ERR_NOT_SUPPORTED;
}
