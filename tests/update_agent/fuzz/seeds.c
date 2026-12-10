/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Builds the seed corpus of the update agent's fuzz targets from the Host test data: the images of
 * medium_image_build() and the DER signatures of the cases in test_encoding.c. The corpus therefore
 * holds no key and can be built again: the fake signature is a function of the fake digest.
 *
 *   update_agent_fuzz_seeds write IMAGE_DIR SIGNATURE_DIR   writes the seed files
 *   update_agent_fuzz_seeds check IMAGE_DIR SIGNATURE_DIR   fails when a committed seed differs
 *
 * UpdateAgent.fuzz_seeds runs the check, so a change to the image builder that leaves the corpus
 * behind fails until the corpus is written again. Other files in the folders, such as an input that
 * libFuzzer found, are left alone.
 */
#include "fuzz_support.h"
#include "medium.h"

#include <stdio.h>
#include <string.h>

#define SEED_BODY_SIZE 64u /* small seeds; the fuzzer and the mutations vary the size */
#define PATH_SIZE 1024u

typedef enum {
    SEED_VALID = 0,
    SEED_EMPTY_BODY,
    SEED_NO_PROTECTED_AREA,
    SEED_PROTECTED_EXTRA,
    SEED_COUNTER_DUPLICATE,
    SEED_COUNTER_SHORT,
    SEED_COUNTER_UNPROTECTED,
    SEED_NO_SHA256,
    SEED_NO_SIGNATURE,
    SEED_UNTRUSTED_KEY,
    SEED_NOT_NEWER,
    SEED_IMAGE_COUNT
} image_seed_t;

static const char *const image_names[SEED_IMAGE_COUNT] = {"valid",
                                                          "empty_body",
                                                          "no_protected_area",
                                                          "protected_extra",
                                                          "counter_duplicate",
                                                          "counter_short",
                                                          "counter_unprotected",
                                                          "no_sha256",
                                                          "no_signature",
                                                          "untrusted_key",
                                                          "not_newer"};

static uint8_t built[MEDIUM_IMAGE_MAX];
static uint8_t committed[MEDIUM_IMAGE_MAX];

static size_t image_seed(image_seed_t which, uint8_t *out, size_t capacity)
{
    medium_image_spec_t spec = medium_image_default(1, 1, 0);
    spec.body_size = SEED_BODY_SIZE;
    switch (which) {
    case SEED_EMPTY_BODY:
        spec.body_size = 0;
        break;
    case SEED_NO_PROTECTED_AREA:
        spec.protected_area = false;
        break;
    case SEED_PROTECTED_EXTRA:
        spec.protected_extra = 8;
        break;
    case SEED_COUNTER_DUPLICATE:
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_DUPLICATE;
        break;
    case SEED_COUNTER_SHORT:
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_SHORT;
        break;
    case SEED_COUNTER_UNPROTECTED:
        spec.counter_entry = MEDIUM_COUNTER_ENTRY_UNPROTECTED;
        break;
    case SEED_NO_SHA256:
        spec.sha256 = false;
        break;
    case SEED_NO_SIGNATURE:
        spec.signature = false;
        break;
    case SEED_NOT_NEWER:
        spec.version.minor = 0; /* 1.0.0, the version that medium_init() runs */
        break;
    default:
        break;
    }
    const size_t size = medium_image_build(&spec, out, capacity);
    if (which == SEED_UNTRUSTED_KEY) {
        medium_image_sign_with_untrusted_key(out, size);
    }
    return size;
}

typedef enum {
    SEED_HIGH_BITS = 0, /* both integers need a leading zero byte: the longest encoding */
    SEED_SHORT_INTEGERS,
    SEED_PLAIN,
    SEED_SIGNATURE_COUNT
} signature_seed_t;

static const char *const signature_names[SEED_SIGNATURE_COUNT] = {"high_bits", "short_integers",
                                                                  "plain"};

/* The r and s of the cases der_accepts() and der_rejects() of test_encoding.c build. */
static size_t signature_seed(signature_seed_t which, uint8_t out[FUZZ_DER_SIGNATURE_MAX])
{
    uint8_t raw[64];
    switch (which) {
    case SEED_HIGH_BITS:
        memset(raw, 0x80, 32);
        memset(&raw[32], 0xFE, 32);
        break;
    case SEED_SHORT_INTEGERS:
        memset(raw, 0, sizeof(raw));
        raw[31] = 0x05;
        raw[32 + 2] = 0x7F;
        raw[63] = 0x01;
        break;
    default:
        memset(raw, 0x11, 32);
        memset(&raw[32], 0x22, 32);
        break;
    }
    return fuzz_der_encode(raw, out);
}

static bool write_seed(const char *path, const uint8_t *data, size_t size)
{
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        printf("seeds: cannot write %s\n", path);
        return false;
    }
    fuzz_hex_write(file, data, size);
    return fclose(file) == 0;
}

static bool check_seed(const char *path, const uint8_t *data, size_t size)
{
    size_t committed_size = 0;
    FILE *file = fopen(path, "r");
    bool same = false;
    if (file != NULL) {
        same = fuzz_hex_read(file, committed, sizeof(committed), &committed_size) &&
               committed_size == size && memcmp(committed, data, size) == 0;
        (void)fclose(file);
    }
    if (!same) {
        printf("seeds: %s is missing or differs from its builder; run "
               "update_agent_fuzz_seeds write (tests/update_agent/fuzz/seeds.c)\n",
               path);
    }
    return same;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a folder, then a file name in it
static bool emit(bool write, const char *dir, const char *name, const uint8_t *data, size_t size)
{
    char path[PATH_SIZE];
    const int length = snprintf(path, sizeof(path), "%s/%s.hex", dir, name);
    if (length < 0 || (size_t)length >= sizeof(path)) {
        printf("seeds: path too long in %s\n", dir);
        return false;
    }
    return write ? write_seed(path, data, size) : check_seed(path, data, size);
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[1], "write") != 0 && strcmp(argv[1], "check") != 0)) {
        printf("usage: %s write|check IMAGE_DIR SIGNATURE_DIR\n", argc > 0 ? argv[0] : "seeds");
        return 2;
    }
    const bool write = strcmp(argv[1], "write") == 0;
    int failures = 0;
    for (int i = 0; i < (int)SEED_IMAGE_COUNT; i++) {
        const size_t size = image_seed((image_seed_t)i, built, sizeof(built));
        failures += emit(write, argv[2], image_names[i], built, size) ? 0 : 1;
    }
    for (int i = 0; i < (int)SEED_SIGNATURE_COUNT; i++) {
        const size_t size = signature_seed((signature_seed_t)i, built);
        failures += emit(write, argv[3], signature_names[i], built, size) ? 0 : 1;
    }
    printf("%d seeds %s, %d failed\n", (int)(SEED_IMAGE_COUNT + SEED_SIGNATURE_COUNT),
           write ? "written" : "checked", failures);
    return failures == 0 ? 0 : 1;
}
