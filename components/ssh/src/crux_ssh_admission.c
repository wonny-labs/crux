/* SPDX-License-Identifier: Apache-2.0 */
/* Which connection makes room for a new client. See crux_ssh_admission.h. */
#include "crux_ssh_admission.h"

#include <string.h>

#define IPV6_LENGTH 16u
#define IPV6_PREFIX_LENGTH 8u

/*
 * One party can use a whole IPv6 /64, so that is one source, as the access adapter has it. The /64
 * of zeros is the exception: it holds every IPv4-mapped address, and each is a source of its own.
 */
static size_t source_length(const crux_ssh_peer_t *peer)
{
    static const uint8_t zeros[IPV6_PREFIX_LENGTH] = {0};

    return peer->address_length == IPV6_LENGTH && memcmp(peer->address, zeros, sizeof(zeros)) != 0
               ? IPV6_PREFIX_LENGTH
               : peer->address_length;
}

static bool same_source(const crux_ssh_peer_t *first, const crux_ssh_peer_t *second)
{
    return first->address_length == second->address_length &&
           memcmp(first->address, second->address, source_length(first)) == 0;
}

/* How many connections of this source have not logged in, with the new client among them. */
static size_t count_source(const crux_ssh_admission_slot_t *slots, size_t count,
                           const crux_ssh_peer_t *newcomer, const crux_ssh_peer_t *source)
{
    size_t held = same_source(newcomer, source) ? 1u : 0u;

    for (size_t i = 0; i < count; ++i) {
        if (slots[i].logging_in && same_source(&slots[i].peer, source)) {
            ++held;
        }
    }
    return held;
}

/* Whether a slot makes room before the best one so far, which belongs to a source of equal count.
 */
static bool goes_first(const crux_ssh_admission_slot_t *slot, const crux_ssh_admission_slot_t *best)
{
    if (slot->checking_password != best->checking_password) {
        return best->checking_password;
    }
    return slot->accepted_ms < best->accepted_ms;
}

size_t crux_ssh_admission_choose(const crux_ssh_admission_slot_t *slots, size_t count,
                                 const crux_ssh_peer_t *newcomer, int64_t now_ms, int64_t hold_ms)
{
    const size_t own = count_source(slots, count, newcomer, newcomer);
    size_t chosen = count;
    size_t most = own;

    /* A source that counts less than the new client's own keeps its slots, so most starts there. */
    for (size_t i = 0; i < count; ++i) {
        size_t held;

        if (!slots[i].logging_in) {
            continue;
        }
        held = count_source(slots, count, newcomer, &slots[i].peer);
        if (held > most ||
            (held == most && (chosen == count || goes_first(&slots[i], &slots[chosen])))) {
            most = held;
            chosen = i;
        }
    }
    if (chosen != count && most == own && now_ms - slots[chosen].accepted_ms < hold_ms) {
        return count;
    }
    return chosen;
}
