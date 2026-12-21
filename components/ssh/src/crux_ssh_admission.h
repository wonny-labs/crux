/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Which connection makes room for a new client when every slot is taken. Crux code only: a project
 * never includes this header, and it is not a stable interface. See
 * docs/ssh-wolf-provider.md#room-for-a-new-client for the reasons and the limits that remain.
 *
 * It names no SSH library type and no Zephyr type, so the Host build tests the whole rule. It only
 * chooses: the provider owns the threads and the sockets, and ends the connection.
 */
#ifndef CRUX_SSH_ADMISSION_H
#define CRUX_SSH_ADMISSION_H

#include "crux_ssh_provider.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** What the provider knows of one slot. The other members mean nothing unless logging_in is true.
 */
typedef struct {
    crux_ssh_peer_t peer;
    int64_t accepted_ms;    /**< When the connection was accepted, on the clock of now_ms. */
    bool logging_in;        /**< A connection holds the slot, and it has not logged in. */
    bool checking_password; /**< A callback is checking its password at this moment. */
} crux_ssh_admission_slot_t;

/**
 * Chooses the connection to end for a new client, when no slot is free.
 *
 * A source is an IPv4 address or an IPv6 /64, as for the login delay. Each connection that is
 * logging in counts for its source, and the new client counts for its own. The choice is the oldest
 * connection of the source with the highest count, and one whose password is being checked only if
 * no other is left there. It is made at once if that source counts more than the new client's own,
 * and otherwise only if the connection is at least hold_ms old.
 *
 * So a connection from a source that holds fewer than another is never chosen, and one that has
 * logged in is never chosen.
 *
 * @param slots The slots in use, with count entries.
 * @param newcomer Where the new client connects from.
 * @param now_ms The time now.
 * @param hold_ms How long a connection keeps its slot against a source of equal count.
 * @return The index of the connection to end, or count if the new client has to be refused.
 */
size_t crux_ssh_admission_choose(const crux_ssh_admission_slot_t *slots, size_t count,
                                 const crux_ssh_peer_t *newcomer, int64_t now_ms, int64_t hold_ms);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_SSH_ADMISSION_H */
