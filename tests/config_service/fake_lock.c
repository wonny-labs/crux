/* SPDX-License-Identifier: Apache-2.0 */
#include "fake_lock.h"

#include <crux/sync.h>

#include <stdint.h>
#include <string.h>

static int foreign_saves;
static bool stuck;
static bool held;
static bool misused;
static int waits;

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
        if (stuck) {
            return CRUX_ERR_TIMEOUT;
        }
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
