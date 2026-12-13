/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The trusted key rule of the verify provider (src/update_agent_keys.h): an image verifies when the
 * active key or the standby key accepts its signature, and every image is refused when the key set
 * is not usable (fail closed). Every present key is checked, so a key that cannot be used is found
 * at the first signature check, not at a later rotation. The check for one key here is a fake: it
 * accepts the key that "signed" the image and reports one chosen key as unusable. The PSA Crypto
 * check over real keys is in the native_sim suite.
 */
#include "harness.h"

#include "update_agent_keys.h"

#include <stddef.h>
#include <stdint.h>

static uint8_t active[UPDATE_TRUSTED_KEY_SIZE];
static uint8_t standby[UPDATE_TRUSTED_KEY_SIZE];
static uint8_t third[UPDATE_TRUSTED_KEY_SIZE];

typedef struct {
    const uint8_t *signer;   /* the key whose private half signed the image */
    const uint8_t *unusable; /* a key that the check cannot use, such as an invalid point */
    size_t calls;
    const uint8_t *keys_seen[UPDATE_TRUSTED_KEYS];
} fake_t;

static update_key_result_t fake_verify(const uint8_t *key, size_t length, void *context)
{
    fake_t *fake = context;
    if (fake->calls < UPDATE_TRUSTED_KEYS) {
        fake->keys_seen[fake->calls] = key;
    }
    fake->calls++;
    if (key == fake->unusable) {
        return UPDATE_KEY_UNUSABLE;
    }
    return key == fake->signer && length == UPDATE_TRUSTED_KEY_SIZE ? UPDATE_KEY_MATCH
                                                                    : UPDATE_KEY_NO_MATCH;
}

static fake_t signed_by(const uint8_t *signer)
{
    return (fake_t){signer, NULL, 0, {NULL, NULL}};
}

static update_trusted_key_t present(const uint8_t *key)
{
    return (update_trusted_key_t){true, key, UPDATE_TRUSTED_KEY_SIZE};
}

static update_trusted_key_t sized(const uint8_t *key, size_t length)
{
    return (update_trusted_key_t){true, key, length};
}

static const update_trusted_key_t absent = {false, NULL, 0};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the keys in their index order
static bool run(update_trusted_key_t active_key, update_trusted_key_t standby_key, fake_t *fake)
{
    const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS] = {active_key, standby_key};
    return update_trusted_keys_verify(keys, fake_verify, fake);
}

static void either_key_verifies(void)
{
    CASE("keys: an image signed by the active key verifies; both keys are checked");
    fake_t fake = signed_by(active);
    CHECK(run(present(active), present(standby), &fake));
    CHECK_INT(2, fake.calls);
    CHECK(fake.keys_seen[0] == active);
    CHECK(fake.keys_seen[1] == standby);

    CASE("keys: an image signed by the standby key verifies");
    fake = signed_by(standby);
    CHECK(run(present(active), present(standby), &fake));
    CHECK_INT(2, fake.calls);

    CASE("keys: without a standby key, an image signed by the active key verifies");
    fake = signed_by(active);
    CHECK(run(present(active), absent, &fake));
    CHECK_INT(1, fake.calls);
    CHECK(fake.keys_seen[0] == active);
}

static void other_keys_refused(void)
{
    CASE("keys: an image signed by a third key is refused after both keys are checked");
    fake_t fake = signed_by(third);
    CHECK(!run(present(active), present(standby), &fake));
    CHECK_INT(2, fake.calls);

    CASE("keys: without a standby key, an image signed by the standby key is refused");
    fake = signed_by(standby);
    CHECK(!run(present(active), absent, &fake));
    CHECK_INT(1, fake.calls);
    CHECK(fake.keys_seen[0] == active);
}

static void malformed_key_set_refuses_everything(void)
{
    CASE("keys: no active key refuses every image, with no check, even with a standby key");
    fake_t fake = signed_by(standby);
    CHECK(!run(absent, present(standby), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: an active key without bytes refuses every image, with no check");
    fake = signed_by(active);
    CHECK(!run(sized(NULL, UPDATE_TRUSTED_KEY_SIZE), present(standby), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: an active key of the wrong size refuses every image, with no check");
    fake = signed_by(active);
    CHECK(!run(sized(active, UPDATE_TRUSTED_KEY_SIZE - 1u), present(standby), &fake));
    CHECK(!run(sized(active, UPDATE_TRUSTED_KEY_SIZE + 1u), present(standby), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: a standby key without bytes refuses every image, the active key's included");
    fake = signed_by(active);
    CHECK(!run(present(active), sized(NULL, UPDATE_TRUSTED_KEY_SIZE), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: a standby key of the wrong size refuses every image, the active key's included");
    fake = signed_by(active);
    CHECK(!run(present(active), sized(standby, 0), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: no check function or no key set refuses every image");
    const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS] = {present(active), present(standby)};
    CHECK(!update_trusted_keys_verify(keys, NULL, &fake));
    CHECK(!update_trusted_keys_verify(NULL, fake_verify, &fake));
    CHECK_INT(0, fake.calls);
}

static void unusable_key_refuses_everything(void)
{
    CASE("keys: a standby key that cannot be used refuses an image signed by the active key");
    fake_t fake = signed_by(active);
    fake.unusable = standby;
    CHECK(!run(present(active), present(standby), &fake));
    CHECK_INT(2, fake.calls);

    CASE("keys: an active key that cannot be used refuses an image signed by the standby key");
    fake = signed_by(standby);
    fake.unusable = active;
    CHECK(!run(present(active), present(standby), &fake));

    CASE("keys: an active key that cannot be used refuses every image without a standby key");
    fake = signed_by(active);
    fake.unusable = active;
    CHECK(!run(present(active), absent, &fake));
}

int main(void)
{
    either_key_verifies();
    other_keys_refused();
    malformed_key_set_refuses_everything();
    unusable_key_refuses_everything();
    return harness_finish("UpdateAgent.keys");
}
