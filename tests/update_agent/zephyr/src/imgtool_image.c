/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The all_options configuration's image that MCUboot's imgtool signed at build time
 * (imgtool_image.py, run from CMakeLists.txt), and the public key of its throwaway signing key.
 * Both are generated into the build folder; neither is kept in the repository, and the private key
 * never leaves the temporary folder in which imgtool made it.
 */
#include "suite.h"

#include <zephyr/toolchain.h>

static const uint8_t signed_image[] = {
#include "imgtool_image.inc"
};

static const uint8_t public_key[] = {
#include "imgtool_public_key.inc"
};

BUILD_ASSERT(sizeof(public_key) == 65u, "an uncompressed P-256 point");

void imgtool_image(const uint8_t **image, size_t *size)
{
    *image = signed_image;
    *size = sizeof(signed_image);
}

void imgtool_public_key(const uint8_t **key, size_t *length)
{
    *key = public_key;
    *length = sizeof(public_key);
}
