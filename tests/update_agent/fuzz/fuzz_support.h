/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Shared parts of the update agent's fuzz targets: the entry point that libFuzzer calls, a property
 * check that aborts, the hexadecimal seed format and a minimal DER encoder of an ECDSA P-256
 * signature. Test code only.
 */
#ifndef CRUX_UPDATE_AGENT_FUZZ_SUPPORT_H
#define CRUX_UPDATE_AGENT_FUZZ_SUPPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/*
 * The entry point of a fuzz target, as the LLVM libFuzzer documentation names it. libFuzzer calls
 * it in a build with -fsanitize=fuzzer; replay.c calls it in every other build.
 */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* What the replay is running, printed when a property fails. NULL under libFuzzer. */
extern const char *fuzz_context;

/* Prints the failed property and the context, then aborts, so that libFuzzer saves the input. */
_Noreturn void fuzz_fail(const char *expression, const char *file, int line);

#define FUZZ_REQUIRE(condition)                                                                    \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fuzz_fail(#condition, __FILE__, __LINE__);                                             \
        }                                                                                          \
    } while (0)

/*
 * Seeds are text: the bytes as pairs of hexadecimal digits, white space ignored, because the
 * repository keeps no binary file (the framework's fuzz seeds use the same format).
 */
bool fuzz_hex_read(FILE *file, uint8_t *buffer, size_t capacity, size_t *size);
void fuzz_hex_write(FILE *file, const uint8_t *data, size_t size);

#define FUZZ_DER_SIGNATURE_MAX 72u

/*
 * The DER Ecdsa-Sig-Value of raw r and s (32 bytes each, big-endian), minimally encoded: the one
 * encoding that strict DER allows. Returns its length, at most FUZZ_DER_SIGNATURE_MAX.
 */
size_t fuzz_der_encode(const uint8_t raw[64], uint8_t out[FUZZ_DER_SIGNATURE_MAX]);

/*
 * Converts @p der with the update agent's parser (update_agent_der.h) and checks: an accepted
 * input has non-zero r and s, and is exactly the minimal encoding of them.
 */
void fuzz_check_signature(const uint8_t *der, size_t length);

#endif /* CRUX_UPDATE_AGENT_FUZZ_SUPPORT_H */
