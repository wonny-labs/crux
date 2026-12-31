/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What SSH's cryptography does when the entropy device fails after a good start, in an image built
 * with CRUX_SSH_TEST_ENTROPY_DEVICE. The device fails and PSA's generator must reseed at its next
 * use, so a source that falls back would let the signature and the new key through. TEST ONLY.
 */
#include "test_entropy.h"
#include "test_support.h"

#include <psa/crypto.h>
#include <psa/crypto_extra.h>
#include <zephyr/sys/printk.h>

static bool sign_with(const test_key_t *key)
{
    static const uint8_t data[] = "exchange hash";
    uint8_t signature[128];
    size_t length = 0;

    return test_key_sign(key, "ecdsa-sha2-nistp256", data, sizeof(data), true, signature,
                         sizeof(signature), &length);
}

static bool reseed_at_next_use(void)
{
    return psa_random_deplete() == PSA_SUCCESS;
}

void test_entropy_fails_now(void)
{
    test_key_t key;
    test_key_t other;
    const bool made = test_key_generate(CRUX_SSH_KEY_ECDSA_P256, &key);
    bool reseed = reseed_at_next_use();
    bool done = sign_with(&key);

    printk("ENTROPY device=good key=%d reseed=%d sign=%d\n", (int)made, (int)reseed, (int)done);
    /* A failing device alone stops nothing, because the generator still has a seed. */
    crux_test_entropy_set_failing(true);
    done = sign_with(&key);
    printk("ENTROPY device=failing reseed=0 sign=%d\n", (int)done);
    reseed = reseed_at_next_use();
    done = sign_with(&key);
    printk("ENTROPY device=failing reseed=%d sign=%d\n", (int)reseed, (int)done);
    done = test_key_generate(CRUX_SSH_KEY_ECDSA_P256, &other);
    printk("ENTROPY device=failing reseed=%d key=%d\n", (int)reseed, (int)done);
}
