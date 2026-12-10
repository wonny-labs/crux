/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Runs a fuzz target without libFuzzer, once over each seed file named on the command line, so
 * that the target builds with any compiler (AppleClang and GCC have no libFuzzer) and its corpus is
 * a regression test of the Host suite. The LLVM libFuzzer documentation describes both: a fuzz
 * target does not depend on libFuzzer, and a corpus serves as a regression test.
 *
 * With --mutate, each seed also runs with fixed mutations: every single-bit flip, every truncation,
 * one appended byte, and boundary values written as 16-bit and 32-bit little-endian fields at every
 * offset aligned to their width, as the image header's fields are. To keep the run short, a later
 * seed is not mutated where it holds the same bytes at the same offset as the first seed (the image
 * seeds share their header padding and body), nor truncated to an input that the first seed's
 * truncations already gave. The mutations are deterministic, so a failure repeats; the failed
 * property and the mutation are printed before the abort.
 */
#include "fuzz_support.h"

#include <stdio.h>
#include <string.h>

#define INPUT_MAX 65536u
#define CONTEXT_SIZE 512u

static uint8_t seed[INPUT_MAX + 1u];
static uint8_t input[INPUT_MAX + 1u]; /* one more byte for the appended-byte mutation */
static uint8_t first[INPUT_MAX];      /* the first seed, mutated in full */
static size_t first_size;
static char context[CONTEXT_SIZE];
static unsigned long runs;

static const uint16_t values16[] = {0x0000u, 0x0001u, 0x0004u, 0x007Fu,
                                    0x0080u, 0x7FFFu, 0x8000u, 0xFFFFu};
static const uint32_t values32[] = {0x00000000u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a seed name, then the mutation's name
static void run(const char *name, const char *mutation, size_t at, size_t size)
{
    (void)snprintf(context, sizeof(context), "%s, %s %zu", name, mutation, at);
    fuzz_context = context;
    runs++;
    (void)LLVMFuzzerTestOneInput(input, size);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a value, then its width in bytes
static void put_le(uint8_t *bytes, uint32_t value, size_t width)
{
    for (size_t i = 0; i < width; i++) {
        bytes[i] = (uint8_t)(value >> (8u * i));
    }
}

/* True when the first seed has the same @p width bytes at @p at, which were mutated there. */
static bool shared(size_t at, size_t width)
{
    return first_size != 0 && at + width <= first_size && memcmp(&seed[at], &first[at], width) == 0;
}

static void mutate(const char *name, size_t size)
{
    for (size_t at = 0; at < size; at++) {
        if (shared(at, 1u)) {
            continue;
        }
        for (unsigned bit = 0; bit < 8u; bit++) {
            memcpy(input, seed, size);
            input[at] ^= (uint8_t)(1u << bit);
            run(name, "bit flip at bit", at * 8u + bit, size);
        }
    }
    for (size_t length = 0; length < size; length++) {
        if (length <= first_size && first_size != 0 && memcmp(seed, first, length) == 0) {
            continue; /* the same input as a truncation of the first seed */
        }
        memcpy(input, seed, length);
        run(name, "truncated to", length, length);
    }
    memcpy(input, seed, size);
    input[size] = 0;
    run(name, "one byte appended, size", size + 1u, size + 1u);
    for (size_t v = 0; v < sizeof(values16) / sizeof(values16[0]); v++) {
        for (size_t at = 0; at + 2u <= size; at += 2u) {
            if (shared(at, 2u)) {
                continue;
            }
            memcpy(input, seed, size);
            put_le(&input[at], values16[v], 2u);
            run(name, "16-bit boundary value at", at, size);
        }
    }
    for (size_t v = 0; v < sizeof(values32) / sizeof(values32[0]); v++) {
        for (size_t at = 0; at + 4u <= size; at += 4u) {
            if (shared(at, 4u)) {
                continue;
            }
            memcpy(input, seed, size);
            put_le(&input[at], values32[v], 4u);
            run(name, "32-bit boundary value at", at, size);
        }
    }
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

static bool replay_file(const char *path, bool with_mutations)
{
    size_t size = 0;
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        printf("replay: cannot open %s\n", path);
        return false;
    }
    const bool read = fuzz_hex_read(file, seed, INPUT_MAX, &size);
    (void)fclose(file);
    if (!read) {
        printf("replay: %s is not hexadecimal text of at most %u bytes\n", path, INPUT_MAX);
        return false;
    }
    const char *name = base_name(path);
    memcpy(input, seed, size);
    run(name, "seed, size", size, size);
    if (with_mutations) {
        mutate(name, size);
    }
    if (first_size == 0) {
        memcpy(first, seed, size);
        first_size = size;
    }
    return true;
}

int main(int argc, char **argv)
{
    int first_seed = 1;
    bool with_mutations = false;
    if (argc > 1 && strcmp(argv[1], "--mutate") == 0) {
        with_mutations = true;
        first_seed = 2;
    }
    if (first_seed >= argc) {
        printf("usage: %s [--mutate] SEED.hex...\n", argc > 0 ? argv[0] : "replay");
        return 2;
    }
    int failures = 0;
    for (int i = first_seed; i < argc; i++) {
        if (!replay_file(argv[i], with_mutations)) {
            failures++;
        }
    }
    printf("%d seeds, %lu runs, %d not read\n", argc - first_seed, runs, failures);
    return failures == 0 ? 0 : 1;
}
