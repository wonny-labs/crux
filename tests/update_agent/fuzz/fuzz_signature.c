/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Fuzz target of the signature entry's DER conversion (update_agent_der.h). The verify provider
 * over PSA Crypto passes it the value of the image's ECDSA entry, which comes from the untrusted
 * image, so the conversion must accept any bytes of any length. The whole input is the entry's
 * value. Properties, each aborting on failure: no read outside the input (the sanitizers of a
 * libFuzzer build), and an accepted input has non-zero r and s and is the one minimal DER
 * encoding of them.
 */
#include "fuzz_support.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fuzz_check_signature(data, size);
    return 0;
}
