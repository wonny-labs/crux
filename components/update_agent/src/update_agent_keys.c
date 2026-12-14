/* SPDX-License-Identifier: Apache-2.0 */
#include "update_agent_keys.h"

static bool well_formed(const update_trusted_key_t *key)
{
    return key->key != NULL && key->length == UPDATE_TRUSTED_KEY_SIZE;
}

bool update_trusted_keys_verify(const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS],
                                update_key_verify_t verify, void *context)
{
    if (keys == NULL || verify == NULL || !keys[0].present) {
        return false;
    }
    /* Check the whole set before the first check: a malformed key refuses every image. */
    for (size_t i = 0; i < UPDATE_TRUSTED_KEYS; i++) {
        if (keys[i].present && !well_formed(&keys[i])) {
            return false;
        }
    }
    /* Check every present key, so that an unusable key is found now and not at a rotation. */
    bool matched = false;
    for (size_t i = 0; i < UPDATE_TRUSTED_KEYS; i++) {
        if (!keys[i].present) {
            continue;
        }
        update_key_result_t result = verify(keys[i].key, keys[i].length, context);
        if (result == UPDATE_KEY_UNUSABLE) {
            return false;
        }
        matched = matched || result == UPDATE_KEY_MATCH;
    }
    return matched;
}
