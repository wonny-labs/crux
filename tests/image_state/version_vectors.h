/*
 * The version vectors of conformance case V1 (test_pure.c), shared with case V2 of the update
 * agent's native_sim suite (tests/update_agent/zephyr), so that both cases run the same vectors.
 * `expected` is crux_image_version_compare(a, b).
 */
#ifndef CRUX_IMAGE_STATE_VERSION_VECTORS_H
#define CRUX_IMAGE_STATE_VERSION_VECTORS_H

#include <crux/image_state.h>

#include <stddef.h>

typedef struct {
    const char *name;
    crux_image_version_t a;
    crux_image_version_t b;
    int expected;
} version_vector_t;

static const version_vector_t version_vectors[] = {
    {"equal", {1, 2, 3, 0}, {1, 2, 3, 0}, 0},
    {"major older", {1, 9, 9, 0}, {2, 0, 0, 0}, -1},
    {"major newer", {2, 0, 0, 0}, {1, 9, 9, 0}, 1},
    {"major beats minor", {2, 0, 0, 0}, {1, 255, 65535, 0}, 1},
    {"minor older", {1, 1, 9, 0}, {1, 2, 0, 0}, -1},
    {"minor newer", {1, 2, 0, 0}, {1, 1, 9, 0}, 1},
    {"minor beats revision", {1, 2, 0, 0}, {1, 1, 65535, 0}, 1},
    {"revision older", {1, 2, 3, 0}, {1, 2, 4, 0}, -1},
    {"revision newer", {1, 2, 4, 0}, {1, 2, 3, 0}, 1},
    {"revision above 8 bits", {1, 2, 256, 0}, {1, 2, 255, 0}, 1},
    {"build ignored, higher build is not newer", {1, 2, 3, 99}, {1, 2, 3, 0}, 0},
    {"build ignored, lower build is not older", {1, 2, 3, 0}, {1, 2, 3, 99}, 0},
    {"build never overrides a lower revision", {1, 2, 3, 1000}, {1, 2, 4, 0}, -1},
    {"zero", {0, 0, 0, 0}, {0, 0, 0, 0}, 0},
    {"maximum", {255, 255, 65535, 0xFFFFFFFFu}, {255, 255, 65535, 0}, 0},
};

#define VERSION_VECTOR_COUNT (sizeof(version_vectors) / sizeof(version_vectors[0]))

#endif /* CRUX_IMAGE_STATE_VERSION_VECTORS_H */
