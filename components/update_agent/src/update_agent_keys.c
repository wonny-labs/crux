/* SPDX-License-Identifier: Apache-2.0 */
#include "update_agent_keys.h"

static bool usable(const update_trusted_key_t *key)
{
    return key->key != NULL && key->length == UPDATE_TRUSTED_KEY_SIZE;
}

bool update_trusted_keys_verify(const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS],
                                update_key_verify_t verify, void *context)
{
    if (keys == NULL || verify == NULL || !keys[0].present) {
        return false;
    }
    /* Check the whole set before the first verify call: a broken key refuses every image. */
    for (size_t i = 0; i < UPDATE_TRUSTED_KEYS; i++) {
        if (keys[i].present && !usable(&keys[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < UPDATE_TRUSTED_KEYS; i++) {
        if (keys[i].present && verify(keys[i].key, keys[i].length, context)) {
            return true;
        }
    }
    return false;
}
