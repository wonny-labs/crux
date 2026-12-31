/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent's core: the transition table of row U1 (TR1 to TR19), the checks of TR6 (gates
 * G1 to G7 and the version policy of U3), and the staging path of U4. See crux/update_agent.h.
 *
 * Security counter (gate G8), built only with CRUX_UPDATE_AGENT_COUNTER. At the start of TR6 the
 * core loads the stored minimum and verifies the running image (SHA-256 and signature) to read its
 * counter; the comparison value is the higher of the two. G8 runs after G7, on the copy of the
 * protected metadata area that the hash pass made, so the compared value is the signed one. The
 * stored minimum is raised only to the counter of the confirmed, verified running image: best
 * effort after crux_image_confirm(), retried at the next staging before the first record store,
 * by crux_update_counter_provision(), and by the counter recovery
 * (crux_update_counter_recovery_finish()), which writes only at or above a minimum from outside the
 * unit. No path writes a copy below a valid copy. A store with no valid copy: the default build
 * rebuilds it from the running image's counter after a confirm and at staging, and provisioning
 * writes an empty one; with CRUX_UPDATE_AGENT_COUNTER_PROVISIONED only the recovery, and
 * provisioning in a manufacturing build, write an empty store, and nothing writes a damaged one.
 * See docs/update-agent-contract.md.
 *
 * Locking. One try-lock serialises start, begin, confirm, acknowledge and the check of the previous
 * image: a caller that finds it taken gets CRUX_UPDATE_ERR_BUSY at once, a bounded wait of zero, so
 * that a higher-priority thread never spins on a preempted holder. The state is written only under
 * that lock, so there is one writer at a time. The status snapshot is published with a sequence
 * counter (a seqlock) whose fields are atomics: the reader never blocks the writer, and it retries
 * a few times before it reports CRUX_UPDATE_ERR_BUSY. Cancel changes one atomic word from "running"
 * to "cancel requested" in a single compare-and-exchange, and the writer polls that word between
 * two sector operations. The check and the request are therefore one step: a cancel reaches the
 * attempt that runs at that instant or is refused, and it never reaches an attempt that begins
 * after the call returns.
 *
 * Restart. crux_update_reset_prepare() takes the same lock and keeps it, so that no call can start
 * before the reset. A flag records that the lock is held for a restart: only then does
 * crux_update_reset_abandon() give it back, so a caller whose prepare was refused cannot release
 * the lock of a running attempt.
 */
#include "update_agent_image.h"
#include "update_agent_port.h"

#if defined(CRUX_UPDATE_AGENT_SERVICE)
#include <crux/update_agent_service.h>
#endif

#include <stdatomic.h>
#include <string.h>

/*
 * The chunk buffer, and the largest write block the core accepts (geometry_ok): 512 bytes, one
 * eMMC sector. It is static, so it costs RAM and no stack. A step (bytes per source read and slot
 * write) is STEP_MIN, or the write block when that is larger.
 */
#define CHUNK_SIZE 512u
#define STEP_MIN 256u
#define TLV_AREA_MAX 1024u /* a metadata area, information header included (protected: G8 only) */
#define SNAPSHOT_TRIES 8u
#define HEADER_MAGIC_SIZE 4u

/* hash_pass and read_back read the header fields from the first step. */
_Static_assert(STEP_MIN >= UPDATE_IMAGE_HEADER_FIELDS_SIZE, "a step holds the header fields");
_Static_assert(CHUNK_SIZE % STEP_MIN == 0, "a step fits the chunk");

typedef struct {
    crux_image_slot_t slot;
    crux_update_port_slot_geometry_t geo;
    update_image_header_t header;
    uint32_t tlv_start; /* end of the range the SHA-256 entry covers */
    uint16_t tlv_total;
    uint32_t total; /* the whole image: header, body, both metadata areas */
    uint8_t image_digest[CRUX_UPDATE_DIGEST_SIZE];
    uint8_t copy_digest[CRUX_UPDATE_DIGEST_SIZE];
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    uint32_t protected_start;
    uint16_t protected_total; /* protect_tlv_size; 0 when the image has no protected area */
#endif
} attempt_t;

typedef struct {
    crux_update_state_t state;
    crux_update_result_t last_result;
    crux_image_outcome_t outcome;
    bool attempt_present;
    crux_image_attempt_t attempt;
    bool record_lost;
    bool slot_staged;
    uint32_t progress_done;
    uint32_t progress_total;
    bool start_ran;
    crux_update_result_t start_result;
    crux_update_config_t config;
    crux_image_boot_record_t boot;
    bool stored_minimum_behind; /* status: a raise was due at the last load */
    bool stored_minimum_reset;  /* status: the store fell back to the running counter this boot */
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    bool counter_corrupt_reported;    /* the corrupt-store event of this boot was raised */
    bool counter_unreadable_reported; /* the unreadable-store event of this boot was raised */
#endif
} agent_t;

static agent_t agent;
static attempt_t current;
static uint8_t chunk[CHUNK_SIZE];
static uint8_t tlv_area[TLV_AREA_MAX];

#if defined(CRUX_UPDATE_AGENT_COUNTER)
/*
 * The provisioned-product option (CRUX_UPDATE_AGENT_COUNTER_PROVISIONED): a store with no valid
 * copy, empty or damaged, refuses every update even when the running image verifies, and the raise
 * after a confirm does not rebuild it. Provisioning writes an empty store only in a manufacturing
 * build (CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING); in any other build only the counter recovery
 * writes it, against a minimum from outside the unit.
 */
#if defined(CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
#define PROVISIONED true
#else
#define PROVISIONED false
#endif
#if defined(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING)
#if !defined(CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
#error "CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING needs CRUX_UPDATE_AGENT_COUNTER_PROVISIONED"
#endif
#if !defined(CRUX_UPDATE_AGENT_SERVICE)
#error "CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING needs CRUX_UPDATE_AGENT_SERVICE"
#endif
#define MANUFACTURING true
#else
#define MANUFACTURING false
#endif

/* A copy of the protected metadata area, information header included. Larger is refused. */
static uint8_t protected_area[TLV_AREA_MAX];

/*
 * What TR6 learned about the stored minimum and the running image, for G8 and the raise. load
 * combines the copies: IO when a copy cannot be read, else OK when a copy is valid (stored is the
 * higher valid copy), else CORRUPT when a copy fails its check, else EMPTY.
 */
typedef struct {
    crux_update_port_counter_result_t copy[CRUX_UPDATE_PORT_COUNTER_COPIES];
    uint32_t copy_value[CRUX_UPDATE_PORT_COUNTER_COPIES]; /* valid when its copy is OK */
    crux_update_port_counter_result_t load;
    uint32_t stored;  /* valid when load is OK */
    bool verified;    /* the running image verified and carries a security counter entry */
    uint32_t running; /* valid when verified */
    bool has_minimum; /* a comparison value exists */
    uint32_t minimum; /* the comparison value */
} counter_view_t;

static counter_view_t counter_view;
#endif

static atomic_flag lock = ATOMIC_FLAG_INIT;
/* The lock is held for a restart (crux_update_reset_prepare()) and not for a running call. */
static atomic_bool reset_held;

/*
 * Whether an attempt runs, and whether it was asked to stop. The lock holder sets RUNNING and NONE;
 * crux_update_cancel(), which takes no lock, only changes RUNNING to CANCEL_REQUESTED.
 */
enum { ATTEMPT_NONE, ATTEMPT_RUNNING, ATTEMPT_CANCEL_REQUESTED };
static atomic_int attempt_phase = ATTEMPT_NONE;

/* The snapshot: one writer (the lock holder), any number of readers. */
#define FLAG_ATTEMPT_PRESENT 1u
#define FLAG_REQUESTED 2u
#define FLAG_RECORD_LOST 4u
#define FLAG_SLOT_STAGED 8u
#define FLAG_STORED_MINIMUM_BEHIND 16u
#define FLAG_STORED_MINIMUM_RESET 32u

static atomic_uint snap_seq;
static atomic_int snap_state;
static atomic_int snap_result;
static atomic_int snap_outcome;
static atomic_uint snap_flags;
static atomic_uint snap_slot;
static atomic_uint snap_version; /* major | minor << 8 | revision << 16 */
static atomic_uint snap_build;
static atomic_uint snap_done;
static atomic_uint snap_total;

static void publish(void)
{
    unsigned seq = atomic_load_explicit(&snap_seq, memory_order_relaxed);
    atomic_store_explicit(&snap_seq, seq + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);

    unsigned flags = (agent.attempt_present ? FLAG_ATTEMPT_PRESENT : 0u) |
                     (agent.attempt.requested ? FLAG_REQUESTED : 0u) |
                     (agent.record_lost ? FLAG_RECORD_LOST : 0u) |
                     (agent.slot_staged ? FLAG_SLOT_STAGED : 0u) |
                     (agent.stored_minimum_behind ? FLAG_STORED_MINIMUM_BEHIND : 0u) |
                     (agent.stored_minimum_reset ? FLAG_STORED_MINIMUM_RESET : 0u);
    unsigned version = (unsigned)agent.attempt.version.major |
                       ((unsigned)agent.attempt.version.minor << 8) |
                       ((unsigned)agent.attempt.version.revision << 16);
    atomic_store_explicit(&snap_state, (int)agent.state, memory_order_relaxed);
    atomic_store_explicit(&snap_result, (int)agent.last_result, memory_order_relaxed);
    atomic_store_explicit(&snap_outcome, (int)agent.outcome, memory_order_relaxed);
    atomic_store_explicit(&snap_flags, flags, memory_order_relaxed);
    atomic_store_explicit(&snap_slot, agent.attempt.slot, memory_order_relaxed);
    atomic_store_explicit(&snap_version, version, memory_order_relaxed);
    atomic_store_explicit(&snap_build, agent.attempt.version.build, memory_order_relaxed);
    atomic_store_explicit(&snap_done, agent.progress_done, memory_order_relaxed);
    atomic_store_explicit(&snap_total, agent.progress_total, memory_order_relaxed);

    atomic_store_explicit(&snap_seq, seq + 2u, memory_order_release);
}

static bool lock_take(void)
{
    return !atomic_flag_test_and_set_explicit(&lock, memory_order_acquire);
}

static void lock_give(void)
{
    atomic_flag_clear_explicit(&lock, memory_order_release);
}

static void set_state(crux_update_state_t state)
{
    agent.state = state;
    publish();
}

static crux_update_result_t fail(crux_update_result_t reason)
{
    agent.last_result = reason;
    set_state(CRUX_UPDATE_STATE_FAILED);
    return reason;
}

static bool cancelled(void)
{
    return atomic_load_explicit(&attempt_phase, memory_order_acquire) == ATTEMPT_CANCEL_REQUESTED;
}

static void progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    agent.progress_done = done;
    agent.progress_total = total;
    publish();
    crux_update_port_progress(phase, done, total);
}

/*
 * A report with no byte count, for work that the status does not measure: the entry of a call that
 * the agent has accepted, and the check of an image that is not the candidate. The status keeps the
 * bytes of the last attempt. Only the lock holder reports, so a refused call never does.
 */
static void progress_alive(void)
{
    crux_update_port_progress(agent.state, 0, 0);
}

static uint64_t align_up(uint64_t value, uint32_t alignment)
{
    return (value + alignment - 1u) / alignment * alignment;
}

static uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

/*
 * geometry_ok holds: the write block divides CHUNK_SIZE, so it is a power of two, and a step is a
 * multiple of it of at most CHUNK_SIZE bytes.
 */
static uint32_t step_size(const attempt_t *a)
{
    return a->geo.write_block > STEP_MIN ? a->geo.write_block : STEP_MIN;
}

static bool versions_equal(const crux_image_version_t *a, const crux_image_version_t *b)
{
    return a->major == b->major && a->minor == b->minor && a->revision == b->revision &&
           a->build == b->build;
}

/* ---- the reset interlock ---- */

crux_update_result_t crux_update_reset_prepare(void)
{
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    atomic_store_explicit(&reset_held, true, memory_order_release);
    return CRUX_UPDATE_OK;
}

void crux_update_reset_abandon(void)
{
    /* One exchange, so that of two calls at the same time only one gives the lock back. */
    if (atomic_exchange_explicit(&reset_held, false, memory_order_acq_rel)) {
        lock_give();
    }
}

void crux_update_core_reset(void)
{
    crux_update_reset_abandon(); /* a reset also ends the hold of the restart that led to it */
    while (!lock_take()) {
    }
    memset(&agent, 0, sizeof(agent));
    agent.state = CRUX_UPDATE_STATE_NOT_STARTED;
    atomic_store(&attempt_phase, ATTEMPT_NONE);
    publish();
    lock_give();
}

/* ---- start: TR1 to TR5 ---- */

#if defined(CRUX_UPDATE_AGENT_BOOT_PROTECTION)
/*
 * Whether the boot partitions are protected against writes. Read once per boot, and only reported:
 * the start does not depend on it.
 */
static void check_boot_protection(void)
{
    const crux_update_port_boot_protection_t state = crux_update_port_boot_protection_read();
    if (state != CRUX_UPDATE_PORT_BOOT_PROTECTION_ON) {
        crux_update_port_boot_protection_missing(state == CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF);
    }
}
#endif

static void start_locked(const crux_update_config_t *config)
{
    agent.start_ran = true;
    agent.config = *config;
#if defined(CRUX_UPDATE_AGENT_BOOT_PROTECTION)
    check_boot_protection(); /* first, so that a failed start reports it too */
#endif
    if (crux_image_start() != CRUX_IMAGE_OK ||
        crux_image_boot_record_get(&agent.boot) != CRUX_IMAGE_OK) {
        agent.start_result = CRUX_UPDATE_ERR_NOT_READY; /* TR1: fail closed */
        agent.last_result = CRUX_UPDATE_ERR_NOT_READY;
        set_state(CRUX_UPDATE_STATE_UNAVAILABLE);
        return;
    }

    bool present = false;
    crux_image_attempt_t attempt = {0};
    if (!crux_update_port_record_load(&present, &attempt)) {
        agent.record_lost = true; /* TR5: treated as no record */
        present = false;
    }
    agent.attempt_present = present;
    if (present) {
        agent.attempt = attempt;
    }
    agent.outcome =
        present ? crux_image_outcome(&agent.boot, &agent.attempt) : CRUX_IMAGE_OUTCOME_NONE;

    crux_update_state_t state = CRUX_UPDATE_STATE_IDLE; /* TR4 */
    if (!agent.boot.running_confirmed) {
        state = CRUX_UPDATE_STATE_TESTING; /* TR2 */
    } else if (agent.outcome == CRUX_IMAGE_OUTCOME_CONFIRMED ||
               agent.outcome == CRUX_IMAGE_OUTCOME_REVERTED ||
               agent.outcome == CRUX_IMAGE_OUTCOME_NOT_BOOTED) {
        state = CRUX_UPDATE_STATE_OUTCOME; /* TR3 */
    }
    agent.start_result = CRUX_UPDATE_OK;
    set_state(state);
}

crux_update_result_t crux_update_start(const crux_update_config_t *config)
{
    if (config == NULL || config->header_size == 0) {
        return CRUX_UPDATE_ERR_INVALID_ARGUMENT;
    }
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    if (!agent.start_ran) {
        start_locked(config);
    }
    crux_update_result_t result = agent.start_result;
    lock_give();
    return result;
}

/* ---- TR6: the checks, before any write ---- */

static bool geometry_ok(const crux_update_port_slot_geometry_t *geo)
{
    return geo->sector_size != 0 && geo->size != 0 && geo->size % geo->sector_size == 0 &&
           geo->trailer_size < geo->size && geo->write_block != 0 &&
           geo->write_block <= CHUNK_SIZE && CHUNK_SIZE % geo->write_block == 0 &&
           geo->sector_size % geo->write_block == 0;
}

/* Whether a source is longer than the 32-bit lengths of the image format can say. */
static bool source_too_long(size_t size)
{
#if SIZE_MAX > UINT32_MAX
    return size > UINT32_MAX;
#else
    (void)size; /* size_t cannot hold more */
    return false;
#endif
}

/* G1, G2, G3 and G4 on the header and the two metadata information headers. */
static crux_update_result_t check_layout(const crux_update_source_t *source, attempt_t *a,
                                         uint8_t fields[UPDATE_IMAGE_HEADER_FIELDS_SIZE])
{
    if (source->size < UPDATE_IMAGE_HEADER_FIELDS_SIZE) {
        return CRUX_UPDATE_ERR_FORMAT;
    }
    if (source_too_long(source->size)) {
        return CRUX_UPDATE_ERR_LENGTH;
    }
    if (!source->read(source->context, 0, fields, UPDATE_IMAGE_HEADER_FIELDS_SIZE)) {
        return CRUX_UPDATE_ERR_SOURCE;
    }
    const update_image_header_t *h = &a->header;
    update_image_header_read(fields, &a->header);
    if (h->magic != UPDATE_IMAGE_MAGIC || h->header_size != agent.config.header_size ||
        h->header_size < UPDATE_IMAGE_HEADER_FIELDS_SIZE ||
        h->header_size % a->geo.write_block != 0) {
        return CRUX_UPDATE_ERR_FORMAT; /* G1 */
    }
    if ((h->flags & UPDATE_IMAGE_FLAG_RAM_LOAD) == 0 ||
        h->load_address != agent.config.load_address) {
        return CRUX_UPDATE_ERR_LOAD_ADDRESS; /* G2 */
    }

    uint8_t info[UPDATE_IMAGE_TLV_INFO_SIZE];
    uint16_t magic = 0;
    uint16_t total = 0;
    uint64_t protected_start = (uint64_t)h->header_size + h->image_size;
    uint64_t tlv_start = protected_start + h->protect_tlv_size;
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    if (h->protect_tlv_size > TLV_AREA_MAX) {
        return CRUX_UPDATE_ERR_FORMAT; /* the hash pass copies the area for G8 */
    }
#endif
    if (h->protect_tlv_size != 0) {
        if (protected_start + UPDATE_IMAGE_TLV_INFO_SIZE > source->size) {
            return CRUX_UPDATE_ERR_LENGTH; /* G3 */
        }
        if (!source->read(source->context, (size_t)protected_start, info, sizeof(info))) {
            return CRUX_UPDATE_ERR_SOURCE;
        }
        update_image_tlv_info_read(info, &magic, &total);
        if (magic != UPDATE_IMAGE_TLV_PROT_INFO_MAGIC || total != h->protect_tlv_size) {
            return CRUX_UPDATE_ERR_FORMAT;
        }
    }
    if (tlv_start + UPDATE_IMAGE_TLV_INFO_SIZE > source->size) {
        return CRUX_UPDATE_ERR_LENGTH; /* G3 */
    }
    if (!source->read(source->context, (size_t)tlv_start, info, sizeof(info))) {
        return CRUX_UPDATE_ERR_SOURCE;
    }
    update_image_tlv_info_read(info, &magic, &total);
    if (magic != UPDATE_IMAGE_TLV_INFO_MAGIC || total < UPDATE_IMAGE_TLV_INFO_SIZE ||
        total > TLV_AREA_MAX) {
        return CRUX_UPDATE_ERR_FORMAT;
    }
    if (tlv_start + total != source->size) {
        return CRUX_UPDATE_ERR_LENGTH; /* G3: no extra bytes, none missing */
    }
    a->tlv_start = (uint32_t)tlv_start;
    a->tlv_total = total;
    a->total = (uint32_t)source->size;
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    a->protected_start = (uint32_t)protected_start;
    a->protected_total = h->protect_tlv_size;
#endif

    if (align_up(a->total, a->geo.write_block) > a->geo.size - a->geo.trailer_size) {
        return CRUX_UPDATE_ERR_TOO_LARGE; /* G4 */
    }
    return CRUX_UPDATE_OK;
}

/* Copies into @p area the part of [start, start + size) that @p n bytes read at @p offset hold. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a window, then a chunk, in that order */
static void copy_window(uint8_t *area, uint32_t start, uint32_t size, const uint8_t *data,
                        uint32_t offset, uint32_t n)
{
    const uint32_t from = offset > start ? offset : start;
    const uint32_t to = min_u32(start + size, offset + n);
    if (from < to) {
        memcpy(&area[from - start], &data[from - offset], to - from);
    }
}

#if defined(CRUX_UPDATE_AGENT_COUNTER)
/* The copy's information header: the protected magic and the declared total, or no area. */
static bool protected_copy_ok(uint16_t protected_total)
{
    if (protected_total == 0) {
        return true;
    }
    uint16_t magic = 0;
    uint16_t total = 0;
    update_image_tlv_info_read(protected_area, &magic, &total);
    return magic == UPDATE_IMAGE_TLV_PROT_INFO_MAGIC && total == protected_total;
}
#endif

/*
 * One pass front to back: the two digests and a copy of the unprotected metadata area, and with the
 * security counter check a copy of the protected area.
 */
static crux_update_result_t hash_pass(const crux_update_source_t *source, attempt_t *a,
                                      const uint8_t fields[UPDATE_IMAGE_HEADER_FIELDS_SIZE])
{
    if (!crux_update_port_hash_begin(CRUX_UPDATE_HASH_IMAGE) ||
        !crux_update_port_hash_begin(CRUX_UPDATE_HASH_COPY)) {
        return CRUX_UPDATE_ERR_HASH;
    }
    for (uint32_t offset = 0; offset < a->total;) {
        uint32_t n = min_u32(step_size(a), a->total - offset);
        if (!source->read(source->context, offset, chunk, n)) {
            return CRUX_UPDATE_ERR_SOURCE;
        }
        if (offset == 0 && memcmp(chunk, fields, UPDATE_IMAGE_HEADER_FIELDS_SIZE) != 0) {
            return CRUX_UPDATE_ERR_SOURCE; /* the header changed while it was checked */
        }
        if (offset < a->tlv_start &&
            !crux_update_port_hash_update(CRUX_UPDATE_HASH_IMAGE, chunk,
                                          min_u32(n, a->tlv_start - offset))) {
            return CRUX_UPDATE_ERR_HASH;
        }
        if (!crux_update_port_hash_update(CRUX_UPDATE_HASH_COPY, chunk, n)) {
            return CRUX_UPDATE_ERR_HASH;
        }
        if (offset + n > a->tlv_start) {
            uint32_t from = offset < a->tlv_start ? a->tlv_start - offset : 0u;
            memcpy(&tlv_area[offset + from - a->tlv_start], &chunk[from], n - from);
        }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
        copy_window(protected_area, a->protected_start, a->protected_total, chunk, offset, n);
#endif
        offset += n;
        progress(CRUX_UPDATE_STATE_CHECKED, offset, a->total);
    }
    if (!crux_update_port_hash_finish(CRUX_UPDATE_HASH_IMAGE, a->image_digest) ||
        !crux_update_port_hash_finish(CRUX_UPDATE_HASH_COPY, a->copy_digest)) {
        return CRUX_UPDATE_ERR_HASH;
    }
    uint16_t magic = 0;
    uint16_t total = 0;
    update_image_tlv_info_read(tlv_area, &magic, &total);
    if (magic != UPDATE_IMAGE_TLV_INFO_MAGIC || total != a->tlv_total) {
        return CRUX_UPDATE_ERR_SOURCE; /* the metadata changed while it was checked */
    }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    if (!protected_copy_ok(a->protected_total)) {
        return CRUX_UPDATE_ERR_SOURCE; /* the protected area changed while it was checked */
    }
#endif
    return CRUX_UPDATE_OK;
}

/*
 * G6 and G7 on a copied unprotected metadata area of @p total bytes and the image's digest. With
 * @p bootable also the key-hash entry: MCUboot takes the key from it and skips a signature entry
 * that no such entry precedes (image_validate.c), so it refuses an image without a good one.
 */
static crux_update_result_t
check_metadata(uint16_t total, const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE], bool bootable)
{
    const uint8_t *value = NULL;
    uint16_t length = 0;
    int found = update_image_tlv_find(tlv_area, total, UPDATE_IMAGE_TLV_SHA256, &value, &length);
    if (found < 0) {
        return CRUX_UPDATE_ERR_FORMAT;
    }
    if (found == 0 || length != CRUX_UPDATE_DIGEST_SIZE ||
        memcmp(value, digest, CRUX_UPDATE_DIGEST_SIZE) != 0) {
        return CRUX_UPDATE_ERR_HASH; /* G6 */
    }
    found = update_image_tlv_find(tlv_area, total, UPDATE_IMAGE_TLV_ECDSA_SIG, &value, &length);
    if (found < 0) {
        return CRUX_UPDATE_ERR_FORMAT;
    }
    if (found == 0) {
        return CRUX_UPDATE_ERR_SIGNATURE;
    }
    const uint8_t *key_hash = NULL;
    if (bootable) {
        uint16_t key_hash_length = 0;
        found = update_image_tlv_find(tlv_area, total, UPDATE_IMAGE_TLV_KEYHASH, &key_hash,
                                      &key_hash_length);
        if (found != 1 || key_hash_length != CRUX_UPDATE_DIGEST_SIZE || key_hash > value) {
            return CRUX_UPDATE_ERR_SIGNATURE;
        }
    }
    if (!crux_update_port_signature_verify(digest, value, length, key_hash)) {
        return CRUX_UPDATE_ERR_SIGNATURE; /* G7, required (W5) */
    }
    return CRUX_UPDATE_OK;
}

static crux_update_result_t check_integrity(const attempt_t *a)
{
    return check_metadata(a->tlv_total, a->image_digest, true);
}

/* Reads of a whole image, from its first byte: the running or the inactive slot, or a release
 * image's source. */
typedef bool (*image_read_t)(const void *context, uint32_t offset, void *data, uint32_t length);

/* What image_verifies() reads from an image that verifies. */
typedef struct {
    uint32_t total;           /* the image's size, metadata included */
    uint16_t protected_total; /* the protected area's; protected_area holds a copy with G8 only */
} verified_image_t;

/*
 * Verifies an image as G6 and G7 verify a candidate, over @p read: the layout, the SHA-256 and the
 * signature. The pass uses the image hash context, the chunk and the metadata copies, so it runs
 * under the lock and finishes before a candidate pass begins. @p bootable: also the key-hash entry,
 * as for a candidate (see check_metadata()).
 */
static bool image_verifies(image_read_t read, const void *context, bool bootable,
                           verified_image_t *image)
{
    uint8_t fields[UPDATE_IMAGE_HEADER_FIELDS_SIZE];
    if (!read(context, 0, fields, sizeof(fields))) {
        return false;
    }
    update_image_header_t h;
    update_image_header_read(fields, &h);
    if (h.magic != UPDATE_IMAGE_MAGIC || h.header_size < UPDATE_IMAGE_HEADER_FIELDS_SIZE) {
        return false;
    }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    if (h.protect_tlv_size > TLV_AREA_MAX) {
        return false; /* the pass copies the area for the counter entry */
    }
#endif
    const uint64_t protected_start = (uint64_t)h.header_size + h.image_size;
    const uint64_t tlv_start = protected_start + h.protect_tlv_size;
    uint8_t info[UPDATE_IMAGE_TLV_INFO_SIZE];
    uint16_t magic = 0;
    uint16_t tlv_total = 0;
    if (tlv_start + UPDATE_IMAGE_TLV_INFO_SIZE > UINT32_MAX ||
        !read(context, (uint32_t)tlv_start, info, sizeof(info))) {
        return false;
    }
    update_image_tlv_info_read(info, &magic, &tlv_total);
    if (magic != UPDATE_IMAGE_TLV_INFO_MAGIC || tlv_total < UPDATE_IMAGE_TLV_INFO_SIZE ||
        tlv_total > TLV_AREA_MAX || tlv_start + tlv_total > UINT32_MAX) {
        return false;
    }
    const uint32_t total = (uint32_t)(tlv_start + tlv_total);
    if (!crux_update_port_hash_begin(CRUX_UPDATE_HASH_IMAGE)) {
        return false;
    }
    for (uint32_t offset = 0; offset < total;) {
        const uint32_t n = min_u32(STEP_MIN, total - offset);
        if (!read(context, offset, chunk, n)) {
            return false;
        }
        if (offset == 0 && memcmp(chunk, fields, sizeof(fields)) != 0) {
            return false; /* the header changed while it was read */
        }
        if (offset < tlv_start &&
            !crux_update_port_hash_update(CRUX_UPDATE_HASH_IMAGE, chunk,
                                          min_u32(n, (uint32_t)tlv_start - offset))) {
            return false;
        }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
        copy_window(protected_area, (uint32_t)protected_start, h.protect_tlv_size, chunk, offset,
                    n);
#endif
        copy_window(tlv_area, (uint32_t)tlv_start, tlv_total, chunk, offset, n);
        offset += n;
        progress_alive();
    }
    uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
    if (!crux_update_port_hash_finish(CRUX_UPDATE_HASH_IMAGE, digest)) {
        return false;
    }
    update_image_tlv_info_read(tlv_area, &magic, &tlv_total);
    if (magic != UPDATE_IMAGE_TLV_INFO_MAGIC || (uint64_t)tlv_start + tlv_total != total) {
        return false; /* the metadata changed while it was read */
    }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    if (!protected_copy_ok(h.protect_tlv_size)) {
        return false; /* the protected area changed while it was read */
    }
#endif
    image->total = total;
    image->protected_total = h.protect_tlv_size;
    return check_metadata(tlv_total, digest, bootable) == CRUX_UPDATE_OK;
}

#if defined(CRUX_UPDATE_AGENT_COUNTER)
/*
 * The security counter entry of a copied protected area of @p total bytes: CRUX_UPDATE_OK with
 * the value, CRUX_UPDATE_ERR_COUNTER when there is none, CRUX_UPDATE_ERR_FORMAT when the entries
 * are malformed, the entry occurs twice or its value is not 4 bytes.
 */
static crux_update_result_t counter_entry(uint16_t total, uint32_t *counter)
{
    if (total == 0) {
        return CRUX_UPDATE_ERR_COUNTER;
    }
    const uint8_t *value = NULL;
    uint16_t length = 0;
    int found =
        update_image_tlv_find(protected_area, total, UPDATE_IMAGE_TLV_SEC_CNT, &value, &length);
    if (found < 0 || (found == 1 && length != 4u)) {
        return CRUX_UPDATE_ERR_FORMAT;
    }
    if (found == 0) {
        return CRUX_UPDATE_ERR_COUNTER;
    }
    *counter = (uint32_t)value[0] | ((uint32_t)value[1] << 8) | ((uint32_t)value[2] << 16) |
               ((uint32_t)value[3] << 24);
    return CRUX_UPDATE_OK;
}

/* G8: the signed counter of the candidate against the comparison value of TR6. */
static crux_update_result_t check_counter(const attempt_t *a)
{
    uint32_t counter = 0;
    crux_update_result_t result = counter_entry(a->protected_total, &counter);
    if (result != CRUX_UPDATE_OK) {
        return result;
    }
    if (counter_view.has_minimum && counter < counter_view.minimum) {
        return CRUX_UPDATE_ERR_COUNTER;
    }
    return CRUX_UPDATE_OK;
}

/*
 * Verifies an image (image_verifies()) and reads its security counter. True only when it verifies
 * and carries a well-formed entry; then @p image holds what the pass read.
 */
static bool verified_counter(image_read_t read, const void *context, verified_image_t *image,
                             uint32_t *counter)
{
    return image_verifies(read, context, false, image) &&
           counter_entry(image->protected_total, counter) == CRUX_UPDATE_OK;
}

static bool running_read(const void *context, uint32_t offset, void *data, uint32_t length)
{
    (void)context;
    return crux_update_port_running_read(offset, data, length);
}

/* The running image's verified security counter (verified_counter() over the running slot). */
static bool running_counter(uint32_t *counter)
{
    verified_image_t image = {0};
    return verified_counter(running_read, NULL, &image, counter);
}

/*
 * The corrupt-store event, at most once per boot. A recovery also sets the status field
 * stored_minimum_reset until the next boot.
 */
static void report_corrupt(bool recovered, uint32_t value)
{
    if (recovered) {
        agent.stored_minimum_reset = true;
    }
    if (!agent.counter_corrupt_reported) {
        agent.counter_corrupt_reported = true;
        crux_update_port_counter_corrupt(recovered, value);
    }
}

/* The unreadable-store event, at most once per boot. */
static void report_unreadable(void)
{
    if (!agent.counter_unreadable_reported) {
        agent.counter_unreadable_reported = true;
        crux_update_port_counter_unreadable();
    }
}

/*
 * Loads both copies of the stored minimum, combines them (counter_view_t) and verifies the running
 * image. A copy that cannot be read, or an unknown result, makes the whole load IO (fail closed),
 * and nothing else is read: the unread copy may hold the higher value.
 */
static void counter_read(counter_view_t *v)
{
    memset(v, 0, sizeof(*v));
    bool any_ok = false;
    bool any_corrupt = false;
    for (uint32_t c = 0; c < CRUX_UPDATE_PORT_COUNTER_COPIES; c++) {
        v->copy[c] = crux_update_port_counter_load(c, &v->copy_value[c]);
        switch (v->copy[c]) {
        case CRUX_UPDATE_PORT_COUNTER_OK:
            if (!any_ok || v->copy_value[c] > v->stored) {
                v->stored = v->copy_value[c];
            }
            any_ok = true;
            break;
        case CRUX_UPDATE_PORT_COUNTER_EMPTY:
            break;
        case CRUX_UPDATE_PORT_COUNTER_CORRUPT:
            any_corrupt = true;
            break;
        default:
            v->load = CRUX_UPDATE_PORT_COUNTER_IO;
            return;
        }
    }
    v->load = any_ok        ? CRUX_UPDATE_PORT_COUNTER_OK
              : any_corrupt ? CRUX_UPDATE_PORT_COUNTER_CORRUPT
                            : CRUX_UPDATE_PORT_COUNTER_EMPTY;
    v->verified = running_counter(&v->running);
}

/*
 * The status field stored_minimum_behind after a load: no valid stored minimum, or one below the
 * verified running counter. False without a verified running counter, which leaves nothing to
 * compare. A write of the target clears it.
 */
static void counter_note(const counter_view_t *v)
{
    agent.stored_minimum_behind =
        v->verified && (v->load != CRUX_UPDATE_PORT_COUNTER_OK || v->stored < v->running);
}

/*
 * The value both copies should hold: the higher of the valid copies and the verified running
 * counter. False when there is none, that is no valid copy and no verified running counter.
 */
static bool counter_target(const counter_view_t *v, uint32_t *target)
{
    if (v->load == CRUX_UPDATE_PORT_COUNTER_OK) {
        *target = v->verified && v->running > v->stored ? v->running : v->stored;
        return true;
    }
    if ((v->load == CRUX_UPDATE_PORT_COUNTER_EMPTY ||
         v->load == CRUX_UPDATE_PORT_COUNTER_CORRUPT) &&
        v->verified) {
        *target = v->running;
        return true;
    }
    return false;
}

static bool copy_holds(const counter_view_t *v, uint32_t c, uint32_t target)
{
    return v->copy[c] == CRUX_UPDATE_PORT_COUNTER_OK && v->copy_value[c] == target;
}

/*
 * A write is due when a copy does not hold the target: a raise to the verified running counter,
 * or the repair of a copy that is damaged, empty or behind the other. It never lowers a copy,
 * because the target is at least every valid copy.
 */
static bool counter_write_due(const counter_view_t *v)
{
    uint32_t target = 0;
    if (!counter_target(v, &target)) {
        return false;
    }
    for (uint32_t c = 0; c < CRUX_UPDATE_PORT_COUNTER_COPIES; c++) {
        if (!copy_holds(v, c, target)) {
            return true;
        }
    }
    return false;
}

/*
 * Writes the target to each copy that does not hold it, in copy order, and stops at the first
 * failure. A cut between two copies leaves one copy at the target, which the next load uses.
 */
static bool counter_write(const counter_view_t *v)
{
    uint32_t target = 0;
    if (!counter_target(v, &target)) {
        return false;
    }
    for (uint32_t c = 0; c < CRUX_UPDATE_PORT_COUNTER_COPIES; c++) {
        if (!copy_holds(v, c, target) && !crux_update_port_counter_store(c, target)) {
            return false;
        }
    }
    agent.stored_minimum_behind = false;
    return true;
}

/*
 * TR6, before the candidate is read: the comparison value. Each combined load result has its own
 * branch, so that a rule for one of them changes that branch only.
 */
static crux_update_result_t counter_prepare(counter_view_t *v)
{
    counter_read(v);
    counter_note(v);
    switch (v->load) {
    case CRUX_UPDATE_PORT_COUNTER_OK:
        v->has_minimum = true;
        v->minimum = v->verified && v->running > v->stored ? v->running : v->stored;
        return CRUX_UPDATE_OK;
    case CRUX_UPDATE_PORT_COUNTER_EMPTY:
        if (!v->verified || PROVISIONED) {
            return CRUX_UPDATE_ERR_COUNTER_IO; /* an empty store fails closed, like CORRUPT */
        }
        v->has_minimum = true;
        v->minimum = v->running;
        return CRUX_UPDATE_OK;
    case CRUX_UPDATE_PORT_COUNTER_CORRUPT:
        if (!v->verified || PROVISIONED) {
            report_corrupt(false, 0);
            return CRUX_UPDATE_ERR_COUNTER_IO; /* damaged, no running counter: fail closed */
        }
        report_corrupt(true, v->running); /* decided recovery: fall back to the running counter */
        v->has_minimum = true;
        v->minimum = v->running;
        return CRUX_UPDATE_OK;
    default:
        report_unreadable();
        return CRUX_UPDATE_ERR_COUNTER_IO;
    }
}

/* After a successful confirm: the raise, best effort. A failure leaves the retry to staging. */
static void counter_raise_at_confirm(void)
{
    counter_view_t v;
    counter_read(&v);
    counter_note(&v);
    if (v.load == CRUX_UPDATE_PORT_COUNTER_IO) {
        report_unreadable();
        return;
    }
    if (PROVISIONED &&
        (v.load == CRUX_UPDATE_PORT_COUNTER_EMPTY || v.load == CRUX_UPDATE_PORT_COUNTER_CORRUPT)) {
        /* No rebuild from the running image: only the service recovery writes this store. */
        if (v.load == CRUX_UPDATE_PORT_COUNTER_CORRUPT) {
            report_corrupt(false, 0);
        }
        return;
    }
    if (v.load == CRUX_UPDATE_PORT_COUNTER_CORRUPT && v.verified) {
        report_corrupt(true, v.running);
    }
    if (counter_write_due(&v)) {
        (void)counter_write(&v);
    }
}
#endif

static crux_update_result_t check_source(const crux_update_source_t *source, attempt_t *a)
{
    uint8_t fields[UPDATE_IMAGE_HEADER_FIELDS_SIZE];
    memset(a, 0, sizeof(*a));
    a->slot = agent.boot.inactive_slot;
    if (!crux_update_port_slot_geometry(a->slot, &a->geo) || !geometry_ok(&a->geo)) {
        return CRUX_UPDATE_ERR_WRITE;
    }
    crux_update_result_t result = check_layout(source, a, fields);
    if (result != CRUX_UPDATE_OK) {
        return result;
    }
    /* G5 / VP1: strictly newer than the running image, read from its header at start. */
    if (crux_image_version_compare(&a->header.version, &agent.boot.running_version) <= 0) {
        return CRUX_UPDATE_ERR_NOT_NEWER;
    }
    result = hash_pass(source, a, fields);
    if (result != CRUX_UPDATE_OK) {
        return result;
    }
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    result = check_integrity(a);
    if (result != CRUX_UPDATE_OK) {
        return result;
    }
    return check_counter(a); /* G8 */
#else
    return check_integrity(a);
#endif
}

/* ---- TR8 to TR17: staging ---- */

static uint32_t sector_count(const attempt_t *a)
{
    return a->geo.size / a->geo.sector_size;
}

/* TR9: erase every sector that is not blank, header sector first, then blank-check all. */
static crux_update_result_t erase_slot(const attempt_t *a)
{
    const uint32_t sectors = sector_count(a);
    for (uint32_t s = 0; s < sectors; s++) {
        if (cancelled()) {
            return CRUX_UPDATE_ERR_CANCELLED;
        }
        bool blank = false;
        if (!crux_update_port_slot_sector_blank(a->slot, s, &blank)) {
            return CRUX_UPDATE_ERR_ERASE;
        }
        if (!blank && !crux_update_port_slot_erase(a->slot, s)) {
            return CRUX_UPDATE_ERR_ERASE;
        }
        progress(CRUX_UPDATE_STATE_ERASED, (s + 1u) * a->geo.sector_size, a->geo.size);
    }
    for (uint32_t s = 0; s < sectors; s++) {
        bool blank = false;
        if (!crux_update_port_slot_sector_blank(a->slot, s, &blank) || !blank) {
            return CRUX_UPDATE_ERR_ERASE;
        }
        progress(CRUX_UPDATE_STATE_ERASED, a->geo.size, a->geo.size);
    }
    return CRUX_UPDATE_OK;
}

/* Copies [from, to) from the source to the slot, padding the last write with the erased value. */
static crux_update_result_t write_range(const crux_update_source_t *source, const attempt_t *a,
                                        uint32_t from, uint32_t to, crux_update_state_t phase)
{
    for (uint32_t offset = from; offset < to;) {
        if (cancelled()) {
            return CRUX_UPDATE_ERR_CANCELLED;
        }
        uint32_t n = min_u32(step_size(a), to - offset);
        if (!source->read(source->context, offset, chunk, n)) {
            return CRUX_UPDATE_ERR_SOURCE;
        }
        uint32_t padded = (uint32_t)align_up(n, a->geo.write_block);
        memset(&chunk[n], a->geo.erased_value, padded - n);
        if (!crux_update_port_slot_write(a->slot, offset, chunk, padded)) {
            return CRUX_UPDATE_ERR_WRITE;
        }
        offset += n;
        progress(phase, offset - from, to - from);
    }
    return CRUX_UPDATE_OK;
}

/*
 * TR11: the header, with the write block that holds its magic last, so that a cut leaves a header
 * whose magic is blank or torn and never a whole magic over a torn header.
 */
static crux_update_result_t write_header(const crux_update_source_t *source, const attempt_t *a,
                                         bool *magic_attempted)
{
    const uint32_t first = (uint32_t)align_up(HEADER_MAGIC_SIZE, a->geo.write_block);
    crux_update_result_t result =
        write_range(source, a, first, a->header.header_size, CRUX_UPDATE_STATE_STAGED);
    if (result != CRUX_UPDATE_OK) {
        return result;
    }
    if (!source->read(source->context, 0, chunk, first)) {
        return CRUX_UPDATE_ERR_SOURCE;
    }
    *magic_attempted = true;
    if (!crux_update_port_slot_write(a->slot, 0, chunk, first)) {
        return CRUX_UPDATE_ERR_WRITE;
    }
    return CRUX_UPDATE_OK;
}

/* TR12: the slot's bytes against the checked digest, the version again, and the slot's state. */
static crux_update_result_t read_back(attempt_t *a)
{
    if (!crux_update_port_hash_begin(CRUX_UPDATE_HASH_COPY)) {
        return CRUX_UPDATE_ERR_VERIFY;
    }
    for (uint32_t offset = 0; offset < a->total;) {
        if (cancelled()) {
            return CRUX_UPDATE_ERR_CANCELLED;
        }
        uint32_t n = min_u32(step_size(a), a->total - offset);
        if (!crux_update_port_slot_read(a->slot, offset, chunk, n)) {
            return CRUX_UPDATE_ERR_VERIFY;
        }
        if (offset == 0) {
            update_image_header_t h;
            update_image_header_read(chunk, &h);
            if (h.magic != UPDATE_IMAGE_MAGIC || !versions_equal(&h.version, &a->header.version) ||
                crux_image_version_compare(&h.version, &agent.boot.running_version) <= 0) {
                return CRUX_UPDATE_ERR_VERIFY; /* VP2 */
            }
        }
        if (!crux_update_port_hash_update(CRUX_UPDATE_HASH_COPY, chunk, n)) {
            return CRUX_UPDATE_ERR_VERIFY;
        }
        offset += n;
        progress(CRUX_UPDATE_STATE_VERIFIED, offset, a->total);
    }
    uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
    if (!crux_update_port_hash_finish(CRUX_UPDATE_HASH_COPY, digest) ||
        memcmp(digest, a->copy_digest, sizeof(digest)) != 0) {
        return CRUX_UPDATE_ERR_VERIFY;
    }
    crux_image_slot_info_t info;
    if (crux_image_slot_get(a->slot, &info) != CRUX_IMAGE_OK ||
        info.state != CRUX_IMAGE_SLOT_STAGED ||
        crux_image_version_compare(&info.version, &a->header.version) != 0) {
        return CRUX_UPDATE_ERR_VERIFY;
    }
    return CRUX_UPDATE_OK;
}

/* TR16: erase the header sector and the trailer sectors, best effort. */
static void invalidate(const attempt_t *a)
{
    const uint32_t sectors = sector_count(a);
    const uint32_t first_trailer = (a->geo.size - a->geo.trailer_size) / a->geo.sector_size;
    bool header_erased = crux_update_port_slot_erase(a->slot, 0);
    for (uint32_t s = first_trailer; s < sectors; s++) {
        if (s != 0) {
            (void)crux_update_port_slot_erase(a->slot, s);
        }
    }
    agent.slot_staged = !header_erased; /* the bootloader refuses it at the reset */
}

static crux_update_result_t abandon(const attempt_t *a, crux_update_result_t reason)
{
    invalidate(a);
    return fail(reason);
}

/* TR17: a failure inside TR13. A slot that reads PENDING_TEST is requested after all. */
static crux_update_result_t request_failed(const attempt_t *a, crux_update_result_t reason)
{
    crux_image_slot_info_t info;
    if (crux_image_slot_get(a->slot, &info) == CRUX_IMAGE_OK &&
        info.state == CRUX_IMAGE_SLOT_PENDING_TEST) {
        agent.last_result = CRUX_UPDATE_OK;
        set_state(CRUX_UPDATE_STATE_WAITING_RESET);
        return CRUX_UPDATE_OK;
    }
    return abandon(a, reason);
}

static crux_update_result_t stage(const crux_update_source_t *source, attempt_t *a)
{
    if (cancelled()) { /* TR19 from CHECKED */
        agent.last_result = CRUX_UPDATE_ERR_CANCELLED;
        set_state(CRUX_UPDATE_STATE_IDLE);
        return CRUX_UPDATE_ERR_CANCELLED;
    }

#if defined(CRUX_UPDATE_AGENT_COUNTER)
    /*
     * The retry of a raise that confirm could not make, and the repair of a damaged or lagging
     * copy, after all checks and before any slot or record write.
     */
    if (counter_write_due(&counter_view) && !counter_write(&counter_view)) {
        return fail(CRUX_UPDATE_ERR_COUNTER_IO);
    }
#endif

    /* TR8: the record before the first change to the slot. */
    crux_image_attempt_t record = {a->slot, a->header.version, false};
    if (!crux_update_port_record_store(&record)) {
        return fail(CRUX_UPDATE_ERR_RECORD);
    }
    agent.attempt = record;
    agent.attempt_present = true;
    agent.outcome = CRUX_IMAGE_OUTCOME_NONE;
    set_state(CRUX_UPDATE_STATE_RECORDED);

    crux_update_result_t result = erase_slot(a); /* TR9 */
    if (result != CRUX_UPDATE_OK) {
        return fail(result);
    }
    set_state(CRUX_UPDATE_STATE_ERASED);

    result = write_range(source, a, a->header.header_size, a->total,
                         CRUX_UPDATE_STATE_BODY_WRITTEN); /* TR10 */
    if (result != CRUX_UPDATE_OK) {
        return fail(result);
    }
    set_state(CRUX_UPDATE_STATE_BODY_WRITTEN);

    bool magic_attempted = false;
    result = write_header(source, a, &magic_attempted); /* TR11 */
    if (result != CRUX_UPDATE_OK) {
        return magic_attempted ? abandon(a, result) : fail(result);
    }
    set_state(CRUX_UPDATE_STATE_STAGED);

    if (cancelled()) {
        return abandon(a, CRUX_UPDATE_ERR_CANCELLED); /* TR16 */
    }
    result = read_back(a); /* TR12 */
    if (result != CRUX_UPDATE_OK) {
        return abandon(a, result);
    }
    set_state(CRUX_UPDATE_STATE_VERIFIED);
    if (cancelled()) {
        return abandon(a, CRUX_UPDATE_ERR_CANCELLED);
    }

    /* TR13: `requested` is durable before the request writes. No cancel from here on. */
    record.requested = true;
    if (!crux_update_port_record_store(&record)) {
        return request_failed(a, CRUX_UPDATE_ERR_RECORD);
    }
    agent.attempt = record;
    publish();
    if (crux_image_request_test(a->slot) != CRUX_IMAGE_OK) {
        return request_failed(a, CRUX_UPDATE_ERR_REQUEST);
    }
    agent.last_result = CRUX_UPDATE_OK;
    set_state(CRUX_UPDATE_STATE_WAITING_RESET);
    return CRUX_UPDATE_OK;
}

static crux_update_result_t begin_locked(const crux_update_source_t *source)
{
    switch (agent.state) {
    case CRUX_UPDATE_STATE_NOT_STARTED:
    case CRUX_UPDATE_STATE_UNAVAILABLE:
        return CRUX_UPDATE_ERR_NOT_READY;
    case CRUX_UPDATE_STATE_TESTING:
        return CRUX_UPDATE_ERR_NOT_CONFIRMED; /* TR7, VP4 */
    case CRUX_UPDATE_STATE_IDLE:
    case CRUX_UPDATE_STATE_OUTCOME:
    case CRUX_UPDATE_STATE_FAILED:
        break;
    default:
        return CRUX_UPDATE_ERR_BUSY; /* TR7: requested, or inside an attempt */
    }

    atomic_store_explicit(&attempt_phase, ATTEMPT_RUNNING, memory_order_release);
    progress_alive();
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    crux_update_result_t result = counter_prepare(&counter_view); /* TR6, before the candidate */
    if (result == CRUX_UPDATE_OK) {
        result = check_source(source, &current);
    }
#else
    crux_update_result_t result = check_source(source, &current); /* TR6 */
#endif
    if (result != CRUX_UPDATE_OK) {
        agent.last_result = result; /* a refusal: nothing written, state unchanged */
        publish();
    } else {
        agent.slot_staged = false;
        agent.last_result = CRUX_UPDATE_OK;
        set_state(CRUX_UPDATE_STATE_CHECKED);
        result = stage(source, &current);
    }
    /* Also drops a request that came after the last cancel point. */
    atomic_store_explicit(&attempt_phase, ATTEMPT_NONE, memory_order_release);
    return result;
}

crux_update_result_t crux_update_begin(const crux_update_source_t *source)
{
    if (source == NULL || source->read == NULL) {
        return CRUX_UPDATE_ERR_INVALID_ARGUMENT;
    }
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    crux_update_result_t result = begin_locked(source);
    lock_give();
    return result;
}

crux_update_result_t crux_update_cancel(void)
{
    int found = ATTEMPT_RUNNING;
    if (atomic_compare_exchange_strong_explicit(&attempt_phase, &found, ATTEMPT_CANCEL_REQUESTED,
                                                memory_order_acq_rel, memory_order_acquire)) {
        return CRUX_UPDATE_OK;
    }
    /* A second cancel of the same attempt finds the first one's request. */
    return found == ATTEMPT_CANCEL_REQUESTED ? CRUX_UPDATE_OK : CRUX_UPDATE_ERR_STATE;
}

/* ---- TR14 and TR15 ---- */

static crux_update_result_t confirm_locked(void)
{
    if (agent.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent.state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return CRUX_UPDATE_ERR_NOT_READY;
    }
    if (agent.state != CRUX_UPDATE_STATE_TESTING) {
        return CRUX_UPDATE_ERR_STATE;
    }
    progress_alive();
    if (crux_image_confirm() != CRUX_IMAGE_OK) {
        agent.last_result = CRUX_UPDATE_ERR_IO;
        publish();
        return CRUX_UPDATE_ERR_IO;
    }
    agent.boot.running_confirmed = true; /* the boot record read at start is now out of date */
#if defined(CRUX_UPDATE_AGENT_COUNTER)
    counter_raise_at_confirm(); /* best effort: confirm's result does not depend on it */
#endif
    agent.last_result = CRUX_UPDATE_OK;
    if (agent.attempt_present && agent.attempt.slot == agent.boot.running_slot &&
        crux_image_version_compare(&agent.attempt.version, &agent.boot.running_version) == 0) {
        agent.outcome = CRUX_IMAGE_OUTCOME_CONFIRMED;
        set_state(CRUX_UPDATE_STATE_OUTCOME);
    } else {
        agent.outcome = CRUX_IMAGE_OUTCOME_NONE; /* no attempt names this image */
        set_state(CRUX_UPDATE_STATE_IDLE);
    }
    return CRUX_UPDATE_OK;
}

crux_update_result_t crux_update_confirm(void)
{
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    crux_update_result_t result = confirm_locked();
    lock_give();
    return result;
}

static crux_update_result_t acknowledge_locked(void)
{
    if (agent.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent.state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return CRUX_UPDATE_ERR_NOT_READY;
    }
    if (agent.state != CRUX_UPDATE_STATE_OUTCOME && agent.state != CRUX_UPDATE_STATE_FAILED) {
        return CRUX_UPDATE_ERR_STATE;
    }
    progress_alive();
    if (!crux_update_port_record_clear()) {
        agent.last_result = CRUX_UPDATE_ERR_RECORD;
        publish();
        return CRUX_UPDATE_ERR_RECORD;
    }
    agent.attempt_present = false;
    agent.attempt = (crux_image_attempt_t){0};
    agent.outcome = CRUX_IMAGE_OUTCOME_NONE;
    agent.slot_staged = false;
    agent.last_result = CRUX_UPDATE_OK;
    set_state(CRUX_UPDATE_STATE_IDLE);
    return CRUX_UPDATE_OK;
}

crux_update_result_t crux_update_acknowledge(void)
{
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    crux_update_result_t result = acknowledge_locked();
    lock_give();
    return result;
}

/* ---- the previous image, before a reset that returns to it ---- */

static bool slot_read(const void *context, uint32_t offset, void *data, uint32_t length)
{
    return crux_update_port_slot_read(*(const crux_image_slot_t *)context, offset, data, length);
}

static crux_update_result_t previous_verify_locked(void)
{
    if (agent.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent.state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return CRUX_UPDATE_ERR_NOT_READY;
    }
    if (agent.state != CRUX_UPDATE_STATE_TESTING) {
        return CRUX_UPDATE_ERR_STATE; /* the inactive slot holds no image to return to */
    }
    verified_image_t image = {0};
    progress_alive();
    return image_verifies(slot_read, &agent.boot.inactive_slot, true, &image)
               ? CRUX_UPDATE_OK
               : CRUX_UPDATE_ERR_VERIFY;
}

crux_update_result_t crux_update_previous_verify(void)
{
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    crux_update_result_t result = previous_verify_locked();
    lock_give();
    return result;
}

/* ---- status and the memory source ---- */

crux_update_result_t crux_update_status_get(crux_update_status_t *status)
{
    if (status == NULL) {
        return CRUX_UPDATE_ERR_INVALID_ARGUMENT;
    }
    for (unsigned attempt = 0; attempt < SNAPSHOT_TRIES; attempt++) {
        unsigned seq = atomic_load_explicit(&snap_seq, memory_order_acquire);
        if ((seq & 1u) != 0) {
            continue;
        }
        int state = atomic_load_explicit(&snap_state, memory_order_relaxed);
        int result = atomic_load_explicit(&snap_result, memory_order_relaxed);
        int outcome = atomic_load_explicit(&snap_outcome, memory_order_relaxed);
        unsigned flags = atomic_load_explicit(&snap_flags, memory_order_relaxed);
        unsigned slot = atomic_load_explicit(&snap_slot, memory_order_relaxed);
        unsigned version = atomic_load_explicit(&snap_version, memory_order_relaxed);
        unsigned build = atomic_load_explicit(&snap_build, memory_order_relaxed);
        unsigned done = atomic_load_explicit(&snap_done, memory_order_relaxed);
        unsigned total = atomic_load_explicit(&snap_total, memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&snap_seq, memory_order_relaxed) != seq) {
            continue;
        }
        status->state = (crux_update_state_t)state;
        status->last_result = (crux_update_result_t)result;
        status->outcome = (crux_image_outcome_t)outcome;
        status->attempt_present = (flags & FLAG_ATTEMPT_PRESENT) != 0;
        status->attempt.slot = (crux_image_slot_t)slot;
        status->attempt.version.major = (uint8_t)(version & 0xFFu);
        status->attempt.version.minor = (uint8_t)((version >> 8) & 0xFFu);
        status->attempt.version.revision = (uint16_t)(version >> 16);
        status->attempt.version.build = build;
        status->attempt.requested = (flags & FLAG_REQUESTED) != 0;
        status->record_lost = (flags & FLAG_RECORD_LOST) != 0;
        status->slot_staged = (flags & FLAG_SLOT_STAGED) != 0;
        status->stored_minimum_behind = (flags & FLAG_STORED_MINIMUM_BEHIND) != 0;
        status->stored_minimum_reset = (flags & FLAG_STORED_MINIMUM_RESET) != 0;
        status->progress_done = done;
        status->progress_total = total;
        return CRUX_UPDATE_OK;
    }
    return CRUX_UPDATE_ERR_BUSY;
}

static bool memory_read(void *context, size_t offset, void *buffer, size_t length)
{
    const crux_update_memory_source_t *memory = context;
    if (offset > memory->size || length > memory->size - offset) {
        return false;
    }
    memcpy(buffer, &memory->data[offset], length);
    return true;
}

crux_update_source_t crux_update_source_memory(crux_update_memory_source_t *memory,
                                               const void *data, size_t size)
{
    memory->data = data;
    memory->size = size;
    return (crux_update_source_t){size, memory_read, memory};
}

#if defined(CRUX_UPDATE_AGENT_SERVICE)
/* The service functions (crux/update_agent_service.h), left out of an image for the field. */
#if !defined(CRUX_UPDATE_AGENT_COUNTER)
#error "CRUX_UPDATE_AGENT_SERVICE needs CRUX_UPDATE_AGENT_COUNTER"
#endif

/* ---- provisioning: the first value of the stored minimum, from a confirmed image ---- */

static crux_update_result_t provision_locked(void)
{
    if (agent.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent.state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return CRUX_UPDATE_ERR_NOT_READY;
    }
    if (agent.state == CRUX_UPDATE_STATE_TESTING || !agent.boot.running_confirmed) {
        return CRUX_UPDATE_ERR_NOT_CONFIRMED; /* never the counter of an image on trial */
    }
    counter_view_t v;
    counter_read(&v);
    counter_note(&v);
    if (v.load == CRUX_UPDATE_PORT_COUNTER_IO || v.load == CRUX_UPDATE_PORT_COUNTER_CORRUPT) {
        return CRUX_UPDATE_ERR_COUNTER_IO; /* not a reset: begin applies the corrupt-store rule */
    }
    if (PROVISIONED && !MANUFACTURING && v.load == CRUX_UPDATE_PORT_COUNTER_EMPTY) {
        /* No rebuild from the running image with no minimum: only the counter recovery. */
        return CRUX_UPDATE_ERR_COUNTER_IO;
    }
    if (!v.verified) {
        return CRUX_UPDATE_ERR_COUNTER;
    }
    if (!counter_write_due(&v)) {
        return CRUX_UPDATE_OK; /* both copies already at or above: never lowered */
    }
    return counter_write(&v) ? CRUX_UPDATE_OK : CRUX_UPDATE_ERR_COUNTER_IO;
}

crux_update_result_t crux_update_counter_provision(void)
{
    if (!lock_take()) {
        return CRUX_UPDATE_ERR_BUSY;
    }
    crux_update_result_t result = provision_locked();
    publish(); /* the status field stored_minimum_behind */
    lock_give();
    return result;
}

/* ---- counter recovery: the device's steps of the service procedure for an unusable store ---- */

/*
 * The request's two facts, in this order: without a minimum from outside the unit nothing happens,
 * whether or not the session is authenticated; with one, the session must be authenticated.
 */
static crux_update_counter_recovery_result_t
recovery_request_ok(const crux_update_counter_recovery_request_t *r)
{
    if (r == NULL || !r->minimum_known) {
        return CRUX_UPDATE_COUNTER_RECOVERY_SERVICE_OR_QUARANTINE;
    }
    if (!r->authenticated) {
        return CRUX_UPDATE_COUNTER_RECOVERY_NOT_AUTHENTICATED;
    }
    return CRUX_UPDATE_COUNTER_RECOVERY_OK;
}

static bool source_read(const void *context, uint32_t offset, void *data, uint32_t length)
{
    const crux_update_source_t *source = context;
    if (offset > source->size || length > source->size - offset) {
        return false;
    }
    return source->read(source->context, offset, data, length);
}

static crux_update_counter_recovery_result_t
recovery_check_locked(const crux_update_counter_recovery_request_t *request,
                      const crux_update_source_t *release)
{
    if (agent.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent.state == CRUX_UPDATE_STATE_UNAVAILABLE) {
        return CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY;
    }
    counter_view_t v;
    counter_read(&v);
    if (v.load == CRUX_UPDATE_PORT_COUNTER_OK) {
        /* Erasing a valid copy could only lower it. */
        return CRUX_UPDATE_COUNTER_RECOVERY_NOT_NEEDED;
    }
    verified_image_t image = {0};
    uint32_t counter = 0;
    if (release == NULL || release->read == NULL || source_too_long(release->size) ||
        !verified_counter(source_read, release, &image, &counter) || image.total != release->size) {
        return CRUX_UPDATE_COUNTER_RECOVERY_IMAGE; /* service programs exactly what was verified */
    }
    if (counter < request->minimum) {
        return CRUX_UPDATE_COUNTER_RECOVERY_BELOW_MINIMUM;
    }
    return CRUX_UPDATE_COUNTER_RECOVERY_OK;
}

crux_update_counter_recovery_result_t
crux_update_counter_recovery_check(const crux_update_counter_recovery_request_t *request,
                                   const crux_update_source_t *release)
{
    crux_update_counter_recovery_result_t result = recovery_request_ok(request);
    if (result != CRUX_UPDATE_COUNTER_RECOVERY_OK) {
        return result;
    }
    if (!lock_take()) {
        return CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY;
    }
    result = recovery_check_locked(request, release);
    lock_give();
    return result;
}

static crux_update_counter_recovery_result_t
recovery_finish_locked(const crux_update_counter_recovery_request_t *request, uint32_t *stored)
{
    if (agent.state == CRUX_UPDATE_STATE_NOT_STARTED ||
        agent.state == CRUX_UPDATE_STATE_UNAVAILABLE || agent.state == CRUX_UPDATE_STATE_TESTING ||
        !agent.boot.running_confirmed) {
        return CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY;
    }
    counter_view_t v;
    counter_read(&v);
    counter_note(&v);
    if (v.load == CRUX_UPDATE_PORT_COUNTER_IO || v.load == CRUX_UPDATE_PORT_COUNTER_CORRUPT) {
        /* A copy is unreadable, or was not erased: write nothing. */
        return CRUX_UPDATE_COUNTER_RECOVERY_FAILED;
    }
    if (!v.verified) {
        return CRUX_UPDATE_COUNTER_RECOVERY_IMAGE;
    }
    if (v.running < request->minimum) {
        return CRUX_UPDATE_COUNTER_RECOVERY_BELOW_MINIMUM;
    }
    uint32_t target = 0;
    if (!counter_target(&v, &target) || (counter_write_due(&v) && !counter_write(&v))) {
        return CRUX_UPDATE_COUNTER_RECOVERY_FAILED;
    }
    /*
     * Read both copies back: each must hold a valid value at or above the target, the higher of the
     * valid copies found and the running counter. The target is at or above M, checked above. A
     * provider that reports a write as done but returns less fails here.
     */
    uint32_t lowest = 0;
    for (uint32_t c = 0; c < CRUX_UPDATE_PORT_COUNTER_COPIES; c++) {
        uint32_t value = 0;
        if (crux_update_port_counter_load(c, &value) != CRUX_UPDATE_PORT_COUNTER_OK ||
            value < target) {
            return CRUX_UPDATE_COUNTER_RECOVERY_FAILED;
        }
        lowest = c == 0 || value < lowest ? value : lowest;
    }
    *stored = lowest;
    return CRUX_UPDATE_COUNTER_RECOVERY_OK;
}

crux_update_counter_recovery_result_t
crux_update_counter_recovery_finish(const crux_update_counter_recovery_request_t *request,
                                    uint32_t *stored)
{
    crux_update_counter_recovery_result_t result = recovery_request_ok(request);
    if (result != CRUX_UPDATE_COUNTER_RECOVERY_OK) {
        return result;
    }
    if (stored == NULL || !lock_take()) {
        return CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY;
    }
    result = recovery_finish_locked(request, stored);
    publish(); /* the status field stored_minimum_behind */
    lock_give();
    return result;
}
#endif
