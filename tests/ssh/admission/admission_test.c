/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Which connection makes room for a new client: each rule by example, every state of up to four
 * slots held to the rules written as properties, and clients that reconnect without a pause.
 */
#include "crux_ssh_admission.h"
#include "ssh_check.h"

#include <string.h>

#define SLOTS 4u
#define HOLD_MS 15000
#define NOW_MS 100000

#define IPV4(last) {.address = {192, 0, 2, (last)}, .address_length = 4u}
#define SILENT(source, age)                                                                        \
    {.peer = IPV4(source), .accepted_ms = NOW_MS - (age), .logging_in = true}
#define CHECKING(source, age)                                                                      \
    {.peer = IPV4(source),                                                                         \
     .accepted_ms = NOW_MS - (age),                                                                \
     .logging_in = true,                                                                           \
     .checking_password = true}
#define LOGGED_IN(source, age) {.peer = IPV4(source), .accepted_ms = NOW_MS - (age)}

static size_t choose(const crux_ssh_admission_slot_t slots[SLOTS], uint8_t newcomer)
{
    const crux_ssh_peer_t peer = IPV4(newcomer);

    return crux_ssh_admission_choose(slots, SLOTS, &peer, NOW_MS, HOLD_MS);
}

/* ---- Each rule. ---- */

static void test_one_source_on_every_slot_makes_room_at_once(void)
{
    const crux_ssh_admission_slot_t slots[SLOTS] = {SILENT(1, 3), SILENT(1, 9), SILENT(1, 5),
                                                    SILENT(1, 0)};

    SSH_CHECK(choose(slots, 2) == 1u);
}

static void test_the_source_with_the_most_makes_room(void)
{
    const crux_ssh_admission_slot_t slots[SLOTS] = {SILENT(3, 20000), SILENT(1, 5), SILENT(2, 9000),
                                                    SILENT(1, 9)};

    SSH_CHECK(choose(slots, 4) == 3u);
}

/* A source that holds most of the slots cannot end the login of another by connecting again. */
static void test_a_busy_source_replaces_only_its_own(void)
{
    const crux_ssh_admission_slot_t old[SLOTS] = {SILENT(2, 29000), SILENT(1, HOLD_MS),
                                                  SILENT(1, 100), SILENT(1, 200)};
    const crux_ssh_admission_slot_t young[SLOTS] = {SILENT(2, 29000), SILENT(1, HOLD_MS - 1),
                                                    SILENT(1, 100), SILENT(1, 200)};

    SSH_CHECK(choose(old, 1) == 1u);
    SSH_CHECK(choose(young, 1) == SLOTS);
}

static void test_equal_sources_wait_for_the_hold_time(void)
{
    const crux_ssh_admission_slot_t young[SLOTS] = {SILENT(1, HOLD_MS - 1), SILENT(2, 3),
                                                    SILENT(3, 2), SILENT(4, 1)};
    const crux_ssh_admission_slot_t old[SLOTS] = {SILENT(1, 4), SILENT(2, HOLD_MS), SILENT(3, 2),
                                                  SILENT(4, 1)};

    SSH_CHECK(choose(young, 5) == SLOTS);
    SSH_CHECK(choose(old, 5) == 1u);
}

/* A user behind the same address as the clients that hold the slots. */
static void test_one_address_for_all_waits_for_the_hold_time(void)
{
    const crux_ssh_admission_slot_t young[SLOTS] = {SILENT(1, HOLD_MS - 1), SILENT(1, 3),
                                                    SILENT(1, 2), SILENT(1, 1)};
    const crux_ssh_admission_slot_t old[SLOTS] = {SILENT(1, HOLD_MS), SILENT(1, 3), SILENT(1, 2),
                                                  SILENT(1, 1)};

    SSH_CHECK(choose(young, 1) == SLOTS);
    SSH_CHECK(choose(old, 1) == 0u);
}

/* The hold time protects a source with one login in progress. With two, a client from a source that
 * has fewer ends the older one at once, here with clients at three other addresses. */
static void test_two_logins_at_one_address_have_no_hold_time(void)
{
    const crux_ssh_admission_slot_t one[SLOTS] = {SILENT(9, 2000), SILENT(1, 3000), SILENT(2, 4000),
                                                  SILENT(1, 10)};
    const crux_ssh_admission_slot_t two[SLOTS] = {SILENT(9, 2000), SILENT(9, 1000), SILENT(1, 3000),
                                                  SILENT(2, 4000)};

    SSH_CHECK(choose(one, 3) == 1u);
    SSH_CHECK(choose(two, 3) == 0u);
}

/* Clients at the user's own address that connect again after the user make the user the oldest
 * there. One client from any other address then ends that login at once. */
static void test_a_user_who_shares_an_address_has_no_hold_time(void)
{
    const crux_ssh_admission_slot_t slots[SLOTS] = {SILENT(9, 2000), SILENT(9, 30), SILENT(9, 20),
                                                    SILENT(9, 10)};
    const crux_ssh_admission_slot_t checking[SLOTS] = {CHECKING(9, 2000), SILENT(9, 30),
                                                       SILENT(9, 20), SILENT(9, 10)};

    SSH_CHECK(choose(slots, 1) == 0u);
    SSH_CHECK(choose(slots, 9) == SLOTS);
    SSH_CHECK(choose(checking, 1) == 1u);
}

static void test_a_logged_in_connection_is_never_chosen(void)
{
    const crux_ssh_admission_slot_t all[SLOTS] = {LOGGED_IN(1, 90000), LOGGED_IN(1, 90000),
                                                  LOGGED_IN(1, 90000), LOGGED_IN(1, 90000)};
    const crux_ssh_admission_slot_t one_left[SLOTS] = {LOGGED_IN(1, 90000), LOGGED_IN(1, 90000),
                                                       SILENT(2, 1), LOGGED_IN(1, 90000)};

    SSH_CHECK(choose(all, 2) == SLOTS);
    /* Nor does it count for its source, so the last slot is held against an equal. */
    SSH_CHECK(choose(one_left, 1) == SLOTS);
}

static void test_a_password_check_is_chosen_last(void)
{
    const crux_ssh_admission_slot_t slots[SLOTS] = {CHECKING(1, 9000), SILENT(1, 10),
                                                    SILENT(2, 20000), SILENT(1, 20)};
    const crux_ssh_admission_slot_t only[SLOTS] = {CHECKING(1, 10), LOGGED_IN(3, 1),
                                                   SILENT(2, 20000), CHECKING(1, 20)};

    SSH_CHECK(choose(slots, 4) == 3u);
    SSH_CHECK(choose(only, 4) == 3u);
}

static void test_no_slots_refuse(void)
{
    const crux_ssh_peer_t peer = IPV4(1);

    SSH_CHECK(crux_ssh_admission_choose(NULL, 0u, &peer, NOW_MS, HOLD_MS) == 0u);
}

/* ---- What a source is. ---- */

static void set_ipv6(crux_ssh_peer_t *peer, const uint8_t address[16])
{
    memcpy(peer->address, address, 16u);
    peer->address_length = 16u;
}

/* Whether two young connections of the first address make room for the second at once: only if the
 * second is another source. */
static bool other_source(const uint8_t first[16], const uint8_t second[16])
{
    crux_ssh_admission_slot_t slots[2] = {SILENT(1, 2), SILENT(1, 1)};
    crux_ssh_peer_t newcomer;

    set_ipv6(&slots[0].peer, first);
    set_ipv6(&slots[1].peer, first);
    set_ipv6(&newcomer, second);
    return crux_ssh_admission_choose(slots, 2u, &newcomer, NOW_MS, HOLD_MS) == 0u;
}

static void test_an_ipv6_source_is_its_prefix(void)
{
    static const uint8_t first[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 1, 1, 2, 3, 4, 5, 6, 7, 8};
    static const uint8_t neighbour[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 1,
                                          8,    7,    6,    5,    4, 3, 2, 1};
    static const uint8_t other[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 2, 1, 2, 3, 4, 5, 6, 7, 8};
    static const uint8_t mapped_a[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 192, 0, 2, 1};
    static const uint8_t mapped_b[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 192, 0, 2, 2};

    SSH_CHECK(!other_source(first, neighbour));
    SSH_CHECK(other_source(first, other));
    /* Every IPv4-mapped address has the same first 64 bits, and each is a source of its own. */
    SSH_CHECK(!other_source(mapped_a, mapped_a));
    SSH_CHECK(other_source(mapped_a, mapped_b));
}

/* ---- Every state of up to four slots, held to the rules as properties. ---- */

#define SOURCES 3u
#define AGES 3u
/* A logged-in slot, or a source, an age and whether a password is being checked. */
#define SLOT_STATES (1u + SOURCES * AGES * 2u)

static const int64_t ages[AGES] = {1, HOLD_MS - 1, HOLD_MS};

static void decode_slot(unsigned state, crux_ssh_admission_slot_t *slot)
{
    static const crux_ssh_admission_slot_t logged_in = LOGGED_IN(1, 90000);

    *slot = logged_in;
    if (state != 0u) {
        --state;
        slot->peer.address[3] = (uint8_t)(1u + state % SOURCES);
        slot->accepted_ms = NOW_MS - ages[state / SOURCES % AGES];
        slot->checking_password = state / (SOURCES * AGES) != 0u;
        slot->logging_in = true;
    }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a test helper; a count, then sources
static unsigned held_by(const crux_ssh_admission_slot_t *slots, size_t count, uint8_t source,
                        uint8_t newcomer)
{
    unsigned held = source == newcomer ? 1u : 0u;

    for (size_t i = 0; i < count; ++i) {
        held += slots[i].logging_in && slots[i].peer.address[3] == source ? 1u : 0u;
    }
    return held;
}

/* Whether this slot must go before the chosen one, among sources that hold the most. */
static bool goes_before(const crux_ssh_admission_slot_t *slot,
                        const crux_ssh_admission_slot_t *chosen)
{
    if (slot->checking_password != chosen->checking_password) {
        return chosen->checking_password;
    }
    return slot->accepted_ms < chosen->accepted_ms;
}

static bool keeps_the_rules(const crux_ssh_admission_slot_t *slots, size_t count, uint8_t newcomer)
{
    const crux_ssh_peer_t peer = IPV4(newcomer);
    const size_t chosen = crux_ssh_admission_choose(slots, count, &peer, NOW_MS, HOLD_MS);
    const unsigned own = held_by(slots, count, newcomer, newcomer);
    unsigned most = own;
    size_t first = count;

    for (size_t i = 0; i < count; ++i) {
        const unsigned held = held_by(slots, count, slots[i].peer.address[3], newcomer);

        most = slots[i].logging_in && held > most ? held : most;
    }
    for (size_t i = 0; i < count; ++i) {
        if (slots[i].logging_in &&
            held_by(slots, count, slots[i].peer.address[3], newcomer) == most &&
            (first == count || goes_before(&slots[i], &slots[first]))) {
            first = i;
        }
    }
    if (first == count || (most == own && NOW_MS - slots[first].accepted_ms < HOLD_MS)) {
        return chosen == count;
    }
    /* Equal connections may go in either order. */
    return chosen < count && slots[chosen].logging_in &&
           held_by(slots, count, slots[chosen].peer.address[3], newcomer) == most &&
           !goes_before(&slots[first], &slots[chosen]);
}

static void test_every_state(void)
{
    unsigned long broken = 0;

    for (size_t count = 1u; count <= SLOTS; ++count) {
        unsigned long states = 1;

        for (size_t i = 0; i < count; ++i) {
            states *= SLOT_STATES;
        }
        for (unsigned long state = 0; state < states; ++state) {
            crux_ssh_admission_slot_t slots[SLOTS];
            unsigned long rest = state;

            for (size_t i = 0; i < count; ++i) {
                decode_slot((unsigned)(rest % SLOT_STATES), &slots[i]);
                rest /= SLOT_STATES;
            }
            for (uint8_t newcomer = 1; newcomer <= SOURCES + 1u; ++newcomer) {
                broken += keeps_the_rules(slots, count, newcomer) ? 0u : 1u;
            }
        }
    }
    if (broken != 0u) {
        printf("%lu states break the rules\n", broken);
    }
    SSH_CHECK(broken == 0u);
}

/* ---- Clients that reconnect without a pause. ---- */

#define USER 200u
#define LOGIN_MS 14000
#define RUN_MS 60000

typedef struct {
    crux_ssh_admission_slot_t slots[SLOTS];
    size_t sessions; /* The first slots belong to sessions, for the whole run. */
    bool user_ended;
} model_t;

static void model_start(model_t *model, size_t sessions)
{
    static const crux_ssh_admission_slot_t unused = LOGGED_IN(1, 0);

    model->sessions = sessions;
    model->user_ended = false;
    for (size_t i = 0; i < SLOTS; ++i) {
        model->slots[i] = unused;
    }
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a test helper; a source, then a time
static bool model_connect(model_t *model, uint8_t source, int64_t now)
{
    const crux_ssh_peer_t peer = IPV4(source);
    size_t place = SLOTS;

    for (size_t i = model->sessions; i < SLOTS && place == SLOTS; ++i) {
        place = model->slots[i].logging_in ? SLOTS : i;
    }
    if (place == SLOTS) {
        place = crux_ssh_admission_choose(model->slots, SLOTS, &peer, now, HOLD_MS);
    }
    if (place == SLOTS) {
        return false;
    }
    if (model->slots[place].logging_in && model->slots[place].peer.address[3] == USER) {
        model->user_ended = true;
    }
    model->slots[place].peer = peer;
    model->slots[place].accepted_ms = now;
    model->slots[place].logging_in = true;
    return true;
}

/* Fewer other sources than slots without a session: a user with one login in progress gets in on
 * the first try at any moment, and keeps the slot through a login of nearly half the limit. */
static void test_fewer_sources_than_slots_never_disturb_a_user(void)
{
    for (size_t sessions = 0; sessions + 1u < SLOTS; ++sessions) {
        const uint8_t sources = (uint8_t)(SLOTS - sessions - 1u);

        for (int64_t arrives = 1; arrives < 40000; arrives += 1777) {
            model_t model;
            bool admitted = false;

            model_start(&model, sessions);
            for (int64_t now = 0; now < arrives + LOGIN_MS; now += 10) {
                for (uint8_t source = 1; source <= sources; ++source) {
                    (void)model_connect(&model, source, now);
                    (void)model_connect(&model, source, now);
                }
                if (!admitted && now >= arrives) {
                    admitted = model_connect(&model, USER, now);
                    SSH_CHECK(admitted);
                    if (!admitted) {
                        return;
                    }
                }
            }
            SSH_CHECK(!model.user_ended);
        }
    }
}

/* As many sources as slots: a user is still admitted, and then has the hold time to log in. */
static void test_as_many_sources_as_slots_delay_a_user(void)
{
    model_t model;
    int64_t admitted_at = -1;

    model_start(&model, 0u);
    for (int64_t now = 0; now < RUN_MS && !model.user_ended; now += 10) {
        /* The user is first in this order. A client that is always just ahead can win every slot,
         * and the design document says so. */
        if (admitted_at < 0 && now >= 10 && model_connect(&model, USER, now)) {
            admitted_at = now;
        }
        for (uint8_t source = 1; source <= SLOTS; ++source) {
            (void)model_connect(&model, source, now);
        }
        if (model.user_ended) {
            SSH_CHECK(now - admitted_at >= HOLD_MS);
        }
    }
    SSH_CHECK(admitted_at > 0 && admitted_at <= HOLD_MS + 10);
}

int main(void)
{
    test_one_source_on_every_slot_makes_room_at_once();
    test_the_source_with_the_most_makes_room();
    test_a_busy_source_replaces_only_its_own();
    test_equal_sources_wait_for_the_hold_time();
    test_one_address_for_all_waits_for_the_hold_time();
    test_two_logins_at_one_address_have_no_hold_time();
    test_a_user_who_shares_an_address_has_no_hold_time();
    test_a_logged_in_connection_is_never_chosen();
    test_a_password_check_is_chosen_last();
    test_no_slots_refuse();
    test_an_ipv6_source_is_its_prefix();
    test_every_state();
    test_fewer_sources_than_slots_never_disturb_a_user();
    test_as_many_sources_as_slots_delay_a_user();
    if (ssh_check_failures != 0u) {
        printf("%u failures\n", ssh_check_failures);
        return 1;
    }
    printf("SSH admission: all pass.\n");
    return 0;
}
