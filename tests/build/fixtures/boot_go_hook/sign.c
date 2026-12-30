/* SPDX-License-Identifier: Apache-2.0 */
/* The signatures of the images (sign.h), over MCUboot's own copy of TinyCrypt. */
#include "sign.h"

#include "bootutil/crypto/sha.h"
#include "bootutil/image.h"
#include "bootutil/sign_key.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mbedtls/bignum.h>
#include <tinycrypt/constants.h>
#include <tinycrypt/ecc.h>
#include <tinycrypt/ecc_dsa.h>

#define POINT_SIZE 65u

/* RFC 5480: a SubjectPublicKeyInfo of a key on P-256, up to the point */
#define SPKI_START_SIZE 26u
static const char spki_start[] = "\x30\x59\x30\x13\x06\x07\x2A\x86\x48\xCE\x3D\x02\x01"
                                 "\x06\x08\x2A\x86\x48\xCE\x3D\x03\x01\x07\x03\x42\x00";

struct key {
    uint8_t secret[32];
    uint8_t spki[SPKI_START_SIZE + POINT_SIZE];
};
static struct key keys[2];

static const unsigned int spki_size = sizeof(keys[0].spki);
const struct bootutil_key bootutil_keys[] = {{.key = keys[THE_PRODUCT].spki, .len = &spki_size}};
const int bootutil_key_cnt = 1;

static void need(int result)
{
    if (result != TC_CRYPTO_SUCCESS) {
        printf("the test cannot sign\n");
        exit(4);
    }
}

/* TinyCrypt asks for random numbers here. The test needs different ones, not secret ones. */
int default_CSPRNG(uint8_t *to, unsigned int size)
{
    static uint8_t next = 1;

    for (unsigned int i = 0; i < size; i++) {
        to[i] = next++;
    }
    return 1;
}

/* MCUboot's ASN.1 parser names it in a function that nothing here calls. */
int mbedtls_mpi_read_binary(mbedtls_mpi *to, const unsigned char *data, size_t size)
{
    (void)to;
    (void)data;
    (void)size;
    abort();
}

void make_keys(void)
{
    for (size_t i = 0; i < 2u; i++) {
        uint8_t *point = &keys[i].spki[SPKI_START_SIZE];

        memset(keys[i].secret, (int)(0x11u * (i + 1u)), sizeof(keys[i].secret));
        memcpy(keys[i].spki, spki_start, SPKI_START_SIZE);
        point[0] = 0x04;
        need(uECC_compute_public_key(keys[i].secret, &point[1], uECC_secp256r1()));
    }
}

/* A positive INTEGER in DER, with as few bytes as possible. */
static size_t add_integer(uint8_t *to, const uint8_t value[32])
{
    size_t zeros = 0;
    size_t size;
    size_t pad;

    while ((zeros < 31u) && (value[zeros] == 0)) {
        zeros++;
    }
    size = 32u - zeros;
    pad = (value[zeros] >= 0x80u) ? 1u : 0u;
    to[0] = 0x02;
    to[1] = (uint8_t)(size + pad);
    to[2] = 0;
    memcpy(&to[2u + pad], &value[zeros], size);
    return 2u + pad + size;
}

static size_t add_tlv(uint8_t *to, uint16_t type, const uint8_t *data, size_t size)
{
    const struct image_tlv entry = {.it_type = type, .it_len = (uint16_t)size};

    memcpy(to, &entry, sizeof(entry));
    memcpy(&to[sizeof(entry)], data, size);
    return sizeof(entry) + size;
}

size_t add_signature(uint8_t *to, const uint8_t hash[32], enum signer signer)
{
    const struct key *signs = &keys[(signer == THE_PRODUCT) ? 0 : 1];
    const struct key *named = &keys[(signer == A_STRANGER) ? 1 : 0];
    uint8_t raw[64];
    uint8_t der[72];
    uint8_t key_hash[32];
    size_t size = 2;
    bootutil_sha_context context;

    bootutil_sha_init(&context);
    bootutil_sha_update(&context, named->spki, sizeof(named->spki));
    bootutil_sha_finish(&context, key_hash);
    bootutil_sha_drop(&context);

    need(uECC_sign(signs->secret, hash, 32, raw, uECC_secp256r1()));
    need(uECC_verify(&signs->spki[SPKI_START_SIZE + 1u], hash, 32, raw, uECC_secp256r1()));
    size += add_integer(&der[size], &raw[0]);
    size += add_integer(&der[size], &raw[32]);
    der[0] = 0x30;
    der[1] = (uint8_t)(size - 2u);

    const size_t key_size = add_tlv(to, IMAGE_TLV_KEYHASH, key_hash, sizeof(key_hash));
    return key_size + add_tlv(&to[key_size], IMAGE_TLV_ECDSA_SIG, der, size);
}
