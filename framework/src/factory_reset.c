/* SPDX-License-Identifier: Apache-2.0 */

#include "factory_reset.h"

#include <stdatomic.h>
#include <string.h>

enum {
    SLOT_FREE = 0,
    SLOT_FILLING, /* The asking thread writes the session. */
    SLOT_POSTED,
    SLOT_ASKING,   /* The reboot thread asks Crux Reboot. */
    SLOT_LEFT,     /* The asking thread gave up meanwhile. */
    SLOT_ANSWERED, /* The answer is written, and the mark is set if it is an acceptance. */
};

/* One request at a time. The state says which thread may touch the rest. */
static struct {
    atomic_int state;
    crux_access_session_t session;
    crux_reboot_result_t result;
    char reason[CRUX_REBOOT_REASON_SIZE];
} slot;

/* The reboot thread only. */
static bool marked;

static bool move(int from, int to)
{
    return atomic_compare_exchange_strong(&slot.state, &from, to);
}

bool crux_framework_factory_reset_ask(const factory_reset_port_t *port,
                                      crux_access_session_t session, crux_reboot_result_t *result,
                                      char reason[CRUX_REBOOT_REASON_SIZE])
{
    if (!move(SLOT_FREE, SLOT_FILLING)) {
        return false;
    }
    slot.session = session;
    atomic_store(&slot.state, SLOT_POSTED);
    while (atomic_load(&slot.state) != SLOT_ANSWERED) {
        if (!port->wait(FACTORY_RESET_ANSWER_MS) &&
            (move(SLOT_POSTED, SLOT_FREE) || move(SLOT_ASKING, SLOT_LEFT))) {
            return false;
        }
    }
    *result = slot.result;
    memcpy(reason, slot.reason, sizeof slot.reason);
    atomic_store(&slot.state, SLOT_FREE);
    return true;
}

void crux_framework_factory_reset_serve(const factory_reset_port_t *port)
{
    if (!move(SLOT_POSTED, SLOT_ASKING)) {
        return;
    }
    memset(slot.reason, 0, sizeof slot.reason);
    slot.result = port->request(slot.session, slot.reason);

    const bool accepted = slot.result == CRUX_REBOOT_OK;

    if (move(SLOT_ASKING, SLOT_ANSWERED)) {
        /* This thread also carries out the restart, so the mark is there before the planned reset
         * looks at it. */
        marked = marked || accepted;
        port->answered();
    } else {
        /* The operator was told that nothing is erased, so the restart is an ordinary one. */
        atomic_store(&slot.state, SLOT_FREE);
    }
}

bool crux_framework_factory_reset_take(void)
{
    const bool taken = marked;

    marked = false;
    return taken;
}
