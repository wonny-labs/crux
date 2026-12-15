/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A fake medium for the record-slot stores of the update agent (the security counter store and the
 * attempt record store, both over update_counter_medium_t). It can fail a read, a write or an
 * erase, and can cut the power at any write or erase: the operation then lands whole, lands torn,
 * garbles its range, garbles its whole page, or is lost, and every later operation fails until the
 * next simulated boot. The fake models what the stores rely on and nothing more: it is not an eMMC
 * device, and a pass shows nothing about how a real part tears a write.
 */
#ifndef CRUX_UPDATE_AGENT_TEST_FAKE_SLOT_MEDIUM_H
#define CRUX_UPDATE_AGENT_TEST_FAKE_SLOT_MEDIUM_H

#include "update_agent_counter_store.h"

#include <stdbool.h>
#include <stdint.h>

#define MEDIUM_MAX (8u * 4096u)

typedef enum {
    CUT_LAND = 0,   /* the operation completes, but its caller sees a failure */
    CUT_TEAR = 1,   /* the first part of the range is written, the rest keeps its bytes */
    CUT_GARBLE = 2, /* the range reads as neither old nor new bytes */
    CUT_PAGE = 3,   /* the whole page of the operation reads as garbage (a native-unit tear) */
    CUT_LOST = 4,   /* nothing is written */
    CUT_MODES = 5
} cut_mode_t;

extern const char *const cut_names[CUT_MODES];

typedef struct {
    uint8_t bytes[MEDIUM_MAX];
    uint32_t size;
    uint32_t page;
    uint32_t write_block;
    uint32_t native_unit;
    uint8_t erase_value; /* what an erase writes */
    unsigned ops;        /* writes and erases since the last boot */
    int cut_at;          /* the operation index that the cut hits, or -1 */
    cut_mode_t mode;
    uint32_t tear_bytes;   /* the bytes a CUT_TEAR writes, or UINT32_MAX for half the range */
    uint32_t op_length[8]; /* the length of each of the first operations since the last boot */
    bool off;
    int read_fail_page; /* reads that touch this page fail, or -1 */
    bool write_fail;
    bool erase_fail;
    bool write_wrong; /* a write reports success but stores other bytes */
    unsigned writes;
    unsigned erases;
    uint32_t garble_seed;
} fake_slot_medium_t;

extern fake_slot_medium_t fake;

/* A fresh area of @p pages pages, every byte @p fill; an erase writes @p erase_value. */
void fake_setup(uint32_t pages, uint32_t page, uint32_t write_block, uint8_t fill,
                uint8_t erase_value);

/* A new boot: the power is back, nothing is armed, and the medium keeps its bytes. */
void fake_boot(void);

/* The medium description of the fake, as a provider would fill it. */
update_counter_medium_t medium(void);

#endif /* CRUX_UPDATE_AGENT_TEST_FAKE_SLOT_MEDIUM_H */
