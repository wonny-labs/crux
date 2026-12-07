/*
 * The verify port over PSA Crypto: SHA-256 in two independent operations, and the ECDSA P-256
 * signature check with the public key that the composition supplies (update_agent_zephyr.h). The
 * signature entry holds DER, as MCUboot's image tool writes it and as bootutil parses it; PSA takes
 * raw r and s, so it is converted first (update_agent_der.h). The key is imported for one check and
 * destroyed after it.
 */
#include "update_agent_der.h"
#include "update_agent_port.h"
#include "update_agent_zephyr.h"

#include <psa/crypto.h>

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

bool crux_update_port_signature_verify(const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE],
                                       const uint8_t *signature, size_t signature_length)
{
    uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE];
    const uint8_t *key = NULL;
    size_t key_length = 0;
    if (!update_ecdsa_der_to_raw(signature, signature_length, raw) ||
        !crux_update_zephyr_public_key(&key, &key_length) || key == NULL ||
        key_length != CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE || psa_crypto_init() != PSA_SUCCESS) {
        return false;
    }

    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, 256);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    psa_key_id_t id = PSA_KEY_ID_NULL;
    if (psa_import_key(&attributes, key, key_length, &id) != PSA_SUCCESS) {
        return false;
    }
    psa_status_t status = psa_verify_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), digest,
                                          CRUX_UPDATE_DIGEST_SIZE, raw, sizeof(raw));
    (void)psa_destroy_key(id);
    return status == PSA_SUCCESS;
}
