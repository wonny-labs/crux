/* SPDX-License-Identifier: Apache-2.0 */
/* Test only: ECDSA P-256 signatures for the images. The keys exist only while the test runs. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum signer {
    THE_PRODUCT,
    A_STRANGER,
    /* Signs with its own key and names the key of the product. */
    A_STRANGER_AS_THE_PRODUCT,
};

/* The most that add_signature() writes. */
#define SIGNATURE_SIZE_MAX 112u

/* Makes the keys, and gives MCUboot the public key of the product. */
void make_keys(void);

/* Writes the hash of the key and the signature of @p hash in MCUboot's format. Returns the size. */
size_t add_signature(uint8_t *to, const uint8_t hash[32], enum signer signer);
