/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The verify port over PSA Crypto: SHA-256 in two independent operations, and the ECDSA P-256
 * signature check with the active and standby public keys that the composition supplies
 * (update_agent_zephyr.h), under the trusted key rule of update_agent_keys.h. The signature entry
 * holds DER, as MCUboot's image tool writes it and as bootutil parses it; PSA takes raw r and s, so
 * it is converted first (update_agent_der.h). Each present key is imported for every check and
 * destroyed after it. The key hash of an image is that of the DER SubjectPublicKeyInfo, which is
 * what the image tool and bootutil hash.
 */
#include "update_agent_der.h"
#include "update_agent_keys.h"
#include "update_agent_port.h"
#include "update_agent_zephyr.h"

#include <psa/crypto.h>
#include <string.h>

_Static_assert(CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE == UPDATE_TRUSTED_KEY_SIZE,
               "the composition's key size is the trusted key size");

static psa_hash_operation_t operation[2];

static bool context_valid(crux_update_hash_context_t context)
{
    return context == CRUX_UPDATE_HASH_IMAGE || context == CRUX_UPDATE_HASH_COPY;
}

bool crux_update_port_hash_begin(crux_update_hash_context_t context)
{
    if (!context_valid(context) || psa_crypto_init() != PSA_SUCCESS) {
        return false;
    }
    (void)psa_hash_abort(&operation[context]);
    operation[context] = psa_hash_operation_init();
    return psa_hash_setup(&operation[context], PSA_ALG_SHA_256) == PSA_SUCCESS;
}

bool crux_update_port_hash_update(crux_update_hash_context_t context, const void *data,
                                  size_t length)
{
    return context_valid(context) &&
           psa_hash_update(&operation[context], data, length) == PSA_SUCCESS;
}

bool crux_update_port_hash_finish(crux_update_hash_context_t context,
                                  uint8_t digest[CRUX_UPDATE_DIGEST_SIZE])
{
    size_t length = 0;
    return context_valid(context) &&
           psa_hash_finish(&operation[context], digest, CRUX_UPDATE_DIGEST_SIZE, &length) ==
               PSA_SUCCESS &&
           length == CRUX_UPDATE_DIGEST_SIZE;
}

typedef struct {
    const uint8_t *digest;
    const uint8_t *raw;
    const uint8_t *key_hash; /* the image's, or NULL */
} signature_check_t;

/* The DER SubjectPublicKeyInfo of a P-256 key up to its point (RFC 5480): id-ecPublicKey with
 * prime256v1, then a bit string of 65 bytes. The point follows, as PSA exports it. */
static const uint8_t spki_header[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48,
                                      0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48,
                                      0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

static bool key_has_hash(const uint8_t *key, size_t key_length, const uint8_t *key_hash)
{
    psa_hash_operation_t hash = psa_hash_operation_init();
    uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
    size_t length = 0;
    const bool done = psa_hash_setup(&hash, PSA_ALG_SHA_256) == PSA_SUCCESS &&
                      psa_hash_update(&hash, spki_header, sizeof(spki_header)) == PSA_SUCCESS &&
                      psa_hash_update(&hash, key, key_length) == PSA_SUCCESS &&
                      psa_hash_finish(&hash, digest, sizeof(digest), &length) == PSA_SUCCESS;
    (void)psa_hash_abort(&hash);
    return done && length == sizeof(digest) && memcmp(digest, key_hash, sizeof(digest)) == 0;
}

/*
 * The check with one key: update_key_verify_t of update_agent_keys.h. A key that PSA does not
 * import, such as bytes that are not a point on the curve, is unusable and refuses every image.
 */
static update_key_result_t verify_with_key(const uint8_t *key, size_t key_length, void *context)
{
    const signature_check_t *check = context;
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, 256);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    psa_key_id_t id = PSA_KEY_ID_NULL;
    if (psa_import_key(&attributes, key, key_length, &id) != PSA_SUCCESS) {
        return UPDATE_KEY_UNUSABLE;
    }
    psa_status_t status =
        psa_verify_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), check->digest, CRUX_UPDATE_DIGEST_SIZE,
                        check->raw, UPDATE_ECDSA_P256_RAW_SIZE);
    (void)psa_destroy_key(id);
    if (status != PSA_SUCCESS ||
        (check->key_hash != NULL && !key_has_hash(key, key_length, check->key_hash))) {
        return UPDATE_KEY_NO_MATCH;
    }
    return UPDATE_KEY_MATCH;
}

bool crux_update_port_signature_verify(const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE],
                                       const uint8_t *signature, size_t signature_length,
                                       const uint8_t *key_hash)
{
    uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE];
    if (!update_ecdsa_der_to_raw(signature, signature_length, raw) ||
        psa_crypto_init() != PSA_SUCCESS) {
        return false;
    }

    update_trusted_key_t keys[UPDATE_TRUSTED_KEYS] = {{false, NULL, 0}, {false, NULL, 0}};
    keys[0].present = crux_update_zephyr_public_key(&keys[0].key, &keys[0].length);
    keys[1].present = crux_update_zephyr_standby_public_key(&keys[1].key, &keys[1].length);
    signature_check_t check = {digest, raw, key_hash};
    return update_trusted_keys_verify(keys, verify_with_key, &check);
}
