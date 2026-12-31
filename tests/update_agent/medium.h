/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The Host test composition of the update agent: fakes of the slot, record, verify, progress and
 * security counter ports, one simulated medium shared with the image state contract's Host double,
 * a power-cut injector, and an image builder.
 *
 * The medium holds the bytes of both slots. The slot trailers are the image state double's slot
 * views, so the agent's writes and the contract's request and confirm writes act on one medium:
 * a header written by the agent makes the double's slot STAGED, and an erase by the double's hand
 * model of the bootloader erases the bytes. The double is a test double, not a copy of the
 * bootloader. Results over it say nothing about the real bootloader or a board.
 *
 * A power cut is armed at the n-th medium operation (counted from medium_init() or the last
 * reboot): a slot erase or write, a record store or clear, a write of the image state contract, or
 * a store of the security counter. The operation lands, is torn or is lost, and every later
 * operation fails and changes nothing until medium_reboot().
 *
 * The security counter store fake keeps its two copies across reboots, as a non-volatile store
 * does. A lost store leaves the copy's previous value; a torn store leaves the copy failing its
 * integrity check (the port's contract for one copy).
 */
#ifndef CRUX_UPDATE_AGENT_TEST_MEDIUM_H
#define CRUX_UPDATE_AGENT_TEST_MEDIUM_H

#include <crux/update_agent.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * The slot geometry. A suite may build its own copy of the medium with other values (compile
 * definitions), as the power-cut replay does; the defaults are those of the other suites.
 */
#ifndef MEDIUM_SECTOR_SIZE
#define MEDIUM_SECTOR_SIZE 512u
#endif
#ifndef MEDIUM_SECTOR_COUNT
#define MEDIUM_SECTOR_COUNT 32u
#endif
#define MEDIUM_SLOT_SIZE (MEDIUM_SECTOR_SIZE * MEDIUM_SECTOR_COUNT)
#ifndef MEDIUM_TRAILER_SIZE
#define MEDIUM_TRAILER_SIZE MEDIUM_SECTOR_SIZE
#endif
#ifndef MEDIUM_HEADER_SIZE
#define MEDIUM_HEADER_SIZE 256u
#endif
#define MEDIUM_LOAD_ADDRESS 0x80000000u
#define MEDIUM_IMAGE_MAX MEDIUM_SLOT_SIZE

typedef enum {
    MEDIUM_CUT_LANDS = 0, /**< The operation completes, then the power goes. */
    MEDIUM_CUT_TORN = 1,  /**< Part of the operation lands. */
    MEDIUM_CUT_LOST = 2   /**< Nothing of the operation lands. */
} medium_cut_t;

typedef enum {
    MEDIUM_OP_SLOT_ERASE = 1,
    MEDIUM_OP_SLOT_WRITE = 2,
    MEDIUM_OP_RECORD_STORE = 3,
    MEDIUM_OP_RECORD_CLEAR = 4,
    MEDIUM_OP_CONTRACT_WRITE = 5,
    MEDIUM_OP_COUNTER_STORE = 6
} medium_op_kind_t;

typedef struct {
    medium_op_kind_t kind;
    crux_image_slot_t slot;
    uint32_t offset; /**< Slot write: the offset. Slot erase: the sector. */
    uint32_t length;
} medium_op_t;

/** The default configuration of the tests. */
extern const crux_update_config_t medium_config;

/**
 * Fresh medium: slot 0 holds a confirmed, running 1.0.0 image (bytes and trailer), slot 1 is
 * blank, no record, no cut armed, write block 1, the agent and the contract's cached starts
 * forgotten.
 */
void medium_init(void);

/** Sets the slot write block for the next operations (a power of two up to 1024). */
void medium_set_write_block(uint32_t write_block);

/** Arms a cut at the n-th operation from now (1 is the next one). 0 disarms. */
void medium_cut_at(size_t n, medium_cut_t mode);
bool medium_power_lost(void);

/** Operations since medium_init() or the last reboot, with the first 512 logged. */
size_t medium_op_count(void);
medium_op_t medium_op(size_t index);
/** 1-based index of the first logged operation that matches, or 0. Offset UINT32_MAX: any. */
size_t medium_op_find(medium_op_kind_t kind, uint32_t offset);

/** One reset: the power returns, the double's bootloader model runs, RAM state is forgotten. */
void medium_reboot(void);

/** Puts a whole image into a slot's bytes, and sets its trailer: confirmed or blank. */
void medium_slot_load(crux_image_slot_t slot, const uint8_t *image, size_t size, bool confirmed);
const uint8_t *medium_slot_bytes(crux_image_slot_t slot);
bool medium_slot_blank(crux_image_slot_t slot);
crux_image_slot_state_t medium_slot_state(crux_image_slot_t slot);
/** Erases one sector of a slot directly (a bootloader erase that a test models by hand). */
void medium_slot_erase_sector(crux_image_slot_t slot, uint32_t sector);
/** Slot writes to a slot since medium_init(), across reboots. */
size_t medium_slot_write_count(crux_image_slot_t slot);

/** The record fake. */
bool medium_record_get(crux_image_attempt_t *attempt);
void medium_record_set(const crux_image_attempt_t *attempt);
void medium_record_set_unreadable(bool unreadable);
void medium_record_fail_next_store(bool fails);
void medium_record_fail_next_clear(bool fails);

/** The slot fake fails the next erase or write with an I/O error (not a power cut). */
void medium_fail_next_slot_erase(bool fails);
void medium_fail_slot_erase_after(size_t erases);

/**
 * The geometry that the slot port reports, for tests of a wrong slot size. Zero for all three
 * restores the medium's own. The medium's bytes keep their size: only the report changes.
 */
void medium_set_reported_geometry(uint32_t size, uint32_t sector_size, uint32_t trailer_size);
/** The slot port's reads fail while @p fails is true. */
void medium_fail_slot_reads(bool fails);
/** The slot port's geometry call fails while @p fails is true. */
void medium_fail_slot_geometry(bool fails);

/**
 * The security counter store fake: two independent copies. medium_init() leaves both OK with 1,
 * the counter of the running image that medium_init() loads, so that suites that do not test the
 * counter see no store. A torn store leaves its copy CORRUPT; a lost store leaves it unchanged.
 */
#define MEDIUM_COUNTER_COPIES 2u

typedef enum {
    MEDIUM_COUNTER_OK = 0,
    MEDIUM_COUNTER_EMPTY = 1,
    MEDIUM_COUNTER_CORRUPT = 2,
    MEDIUM_COUNTER_IO = 3,
    MEDIUM_COUNTER_MIXED = 4 /**< medium_counter_get() only: the copies differ. */
} medium_counter_state_t;

/** Sets both copies. */
void medium_counter_set(medium_counter_state_t state, uint32_t value);
/** The state of both copies, and the value when it is OK; MIXED when the copies differ. */
medium_counter_state_t medium_counter_get(uint32_t *value);
void medium_counter_copy_set(uint32_t copy, medium_counter_state_t state, uint32_t value);
medium_counter_state_t medium_counter_copy_get(uint32_t copy, uint32_t *value);
/** The next store fails with an I/O error and changes nothing (not a power cut). */
void medium_counter_fail_next_store(bool fails);
/**
 * The @p n-th load of a copy from now (1 is the next) reports @p state, and @p value when that is
 * OK, instead of what the copy holds. Once; the copies are unchanged. 0 disarms it.
 */
void medium_counter_fault_load(size_t n, medium_counter_state_t state, uint32_t value);
/** Store calls and load calls (one per copy) since medium_init(), across reboots. */
size_t medium_counter_store_calls(void);
size_t medium_counter_load_calls(void);
/** Corrupt-store reports (crux_update_port_counter_corrupt) since medium_init(), and the last. */
size_t medium_counter_corrupt_calls(void);
bool medium_counter_corrupt_recovered(void);
uint32_t medium_counter_corrupt_value(void);
/** Unreadable-store reports (crux_update_port_counter_unreadable) since medium_init(). */
size_t medium_counter_unreadable_calls(void);
/** The running-image read fails while @p fails is true. */
void medium_running_read_fails(bool fails);
/** Running-image reads since medium_init(). */
size_t medium_running_read_calls(void);

/**
 * The boot protection fake: the value that the port reports, one of
 * crux_update_port_boot_protection_t or any other. medium_init() makes it ON; a reboot keeps it.
 */
void medium_boot_protection_set(int state);
/** Reads, and reports of a missing protection, since medium_init(), across reboots. */
size_t medium_boot_protection_reads(void);
size_t medium_boot_protection_reports(void);
/** The readable flag of the last report. */
bool medium_boot_protection_readable(void);

/** Progress: calls seen, and a hook called from every progress call. */
size_t medium_progress_count(void);
/** The most slot and running-image calls between two progress calls since medium_init(). */
size_t medium_quiet_most(void);
void medium_set_progress_hook(void (*hook)(crux_update_state_t phase, uint32_t done,
                                           uint32_t total));

/** Where the image builder puts the security counter entry (type 0x50). */
typedef enum {
    MEDIUM_COUNTER_ENTRY_PROTECTED = 0, /**< One 4-byte entry in the protected area. */
    MEDIUM_COUNTER_ENTRY_NONE = 1,
    MEDIUM_COUNTER_ENTRY_UNPROTECTED = 2, /**< In the unprotected area only, which nothing signs. */
    MEDIUM_COUNTER_ENTRY_DUPLICATE = 3,   /**< Two entries in the protected area. */
    MEDIUM_COUNTER_ENTRY_SHORT = 4        /**< A 2-byte entry in the protected area. */
} medium_counter_entry_t;

/** The key-hash entry (type 0x01) of the unprotected area, as imgtool writes it or not. */
typedef enum {
    MEDIUM_KEY_HASH_ENTRY_PRESENT = 0, /**< One 32-byte entry before the signature entry. */
    MEDIUM_KEY_HASH_ENTRY_NONE = 1,
    MEDIUM_KEY_HASH_ENTRY_DUPLICATE = 2,
    MEDIUM_KEY_HASH_ENTRY_SHORT = 3, /**< The first 31 bytes. */
    MEDIUM_KEY_HASH_ENTRY_LAST = 4   /**< After the signature entry. */
} medium_key_hash_entry_t;

/** Image builder. Returns the size. The digest and the signature are those of the fake verify. */
typedef struct {
    crux_image_version_t version;
    uint32_t body_size;
    uint32_t flags;
    uint32_t load_address;
    uint16_t header_size;
    bool protected_area; /**< false: no protected area at all. */
    bool sha256;
    bool signature;
    uint32_t security_counter;              /**< 1 by default. */
    medium_counter_entry_t counter_entry;   /**< PROTECTED by default. */
    uint16_t protected_extra;               /**< Value bytes of one more protected entry, or 0. */
    medium_key_hash_entry_t key_hash_entry; /**< PRESENT by default. */
} medium_image_spec_t;

medium_image_spec_t medium_image_default(uint8_t major, uint8_t minor, uint16_t revision);
size_t medium_image_build(const medium_image_spec_t *spec, uint8_t *out, size_t capacity);
/** Offsets in a built image, for tests that corrupt it. */
size_t medium_image_tlv_value_offset(const uint8_t *image, size_t size, uint16_t type);
/**
 * Writes the SHA-256 entry again over the image as it is now, as a tamperer can, and leaves the
 * signature as it was. The image must have a SHA-256 entry.
 */
void medium_image_reseal_digest(uint8_t *image, size_t size);
/**
 * Replaces the signature with one over the same digest by a key that the fake verify does not
 * trust. The fake verify models one trusted key; this is a second fake key, not ECDSA.
 */
void medium_image_sign_with_untrusted_key(uint8_t *image, size_t size);

/**
 * A source over a buffer that can change between the agent's two reads: after a read has reached
 * the end of the image once, later reads see byte @p mutate_offset inverted.
 */
typedef struct {
    const uint8_t *data;
    size_t size;
    bool mutate;
    size_t mutate_offset;
    bool reached_end;
    bool fail_reads;
    size_t reads;
} medium_source_t;

crux_update_source_t medium_source(medium_source_t *state, const uint8_t *data, size_t size);

#endif /* CRUX_UPDATE_AGENT_TEST_MEDIUM_H */
