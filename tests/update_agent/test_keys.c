/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The trusted key rule of the verify provider (src/update_agent_keys.h): an image verifies when the
 * active key or the standby key accepts its signature, and every image is refused when the key set
 * is not usable (fail closed). The verify function here is a fake: it accepts a key when it is the
 * key that "signed" the image. The PSA Crypto check over real keys is in the native_sim suite.
 */
#include "harness.h"

#include "update_agent_keys.h"

#include <stddef.h>
#include <stdint.h>

static uint8_t active[UPDATE_TRUSTED_KEY_SIZE];
static uint8_t standby[UPDATE_TRUSTED_KEY_SIZE];
static uint8_t third[UPDATE_TRUSTED_KEY_SIZE];

typedef struct {
    const uint8_t *signer; /* the key whose private half signed the image */
    size_t calls;
    const uint8_t *last_key;
    size_t last_length;
} fake_t;

static bool fake_verify(const uint8_t *key, size_t length, void *context)
{
    fake_t *fake = context;
    fake->calls++;
    fake->last_key = key;
    fake->last_length = length;
    return key == fake->signer && length == UPDATE_TRUSTED_KEY_SIZE;
}

static update_trusted_key_t present(const uint8_t *key)
{
    return (update_trusted_key_t){true, key, UPDATE_TRUSTED_KEY_SIZE};
}

static const update_trusted_key_t absent = {false, NULL, 0};

static bool run(update_trusted_key_t active_key, update_trusted_key_t standby_key, fake_t *fake)
{
    const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS] = {active_key, standby_key};
    return update_trusted_keys_verify(keys, fake_verify, fake);
}

static void either_key_verifies(void)
{
    CASE("keys: an image signed by the active key verifies with the active key alone");
    fake_t fake = {active, 0, NULL, 0};
    CHECK(run(present(active), present(standby), &fake));
    CHECK_INT(1, fake.calls);
    CHECK(fake.last_key == active);
    CHECK_INT(UPDATE_TRUSTED_KEY_SIZE, fake.last_length);

    CASE("keys: an image signed by the standby key verifies with the standby key");
    fake = (fake_t){standby, 0, NULL, 0};
    CHECK(run(present(active), present(standby), &fake));
    CHECK_INT(2, fake.calls);
    CHECK(fake.last_key == standby);

    CASE("keys: without a standby key, an image signed by the active key verifies");
    fake = (fake_t){active, 0, NULL, 0};
    CHECK(run(present(active), absent, &fake));
    CHECK_INT(1, fake.calls);
}

static void other_keys_refused(void)
{
    CASE("keys: an image signed by a third key is refused after both keys are tried");
    fake_t fake = {third, 0, NULL, 0};
    CHECK(!run(present(active), present(standby), &fake));
    CHECK_INT(2, fake.calls);

    CASE("keys: without a standby key, an image signed by the standby key is refused");
    fake = (fake_t){standby, 0, NULL, 0};
    CHECK(!run(present(active), absent, &fake));
    CHECK_INT(1, fake.calls);
    CHECK(fake.last_key == active);
}

static void unusable_key_set_refuses_everything(void)
{
    CASE("keys: no active key refuses every image, with no verify call, even with a standby key");
    fake_t fake = {standby, 0, NULL, 0};
    CHECK(!run(absent, present(standby), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: an active key without bytes refuses every image, with no verify call");
    fake = (fake_t){active, 0, NULL, 0};
    CHECK(!run((update_trusted_key_t){true, NULL, UPDATE_TRUSTED_KEY_SIZE}, present(standby),
               &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: an active key of the wrong size refuses every image, with no verify call");
    fake = (fake_t){active, 0, NULL, 0};
    CHECK(!run((update_trusted_key_t){true, active, UPDATE_TRUSTED_KEY_SIZE - 1u},
               present(standby), &fake));
    CHECK(!run((update_trusted_key_t){true, active, UPDATE_TRUSTED_KEY_SIZE + 1u},
               present(standby), &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: a standby key without bytes refuses every image, the active key's included");
    fake = (fake_t){active, 0, NULL, 0};
    CHECK(!run(present(active), (update_trusted_key_t){true, NULL, UPDATE_TRUSTED_KEY_SIZE},
               &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: a standby key of the wrong size refuses every image, the active key's included");
    fake = (fake_t){active, 0, NULL, 0};
    CHECK(!run(present(active), (update_trusted_key_t){true, standby, 0}, &fake));
    CHECK_INT(0, fake.calls);

    CASE("keys: no verify function refuses every image");
    const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS] = {present(active), present(standby)};
    CHECK(!update_trusted_keys_verify(keys, NULL, &fake));
    CHECK(!update_trusted_keys_verify(NULL, fake_verify, &fake));
    CHECK_INT(0, fake.calls);
}

int main(void)
{
    either_key_verifies();
    other_keys_refused();
    unusable_key_set_refuses_everything();
    return harness_finish("UpdateAgent.keys");
}
