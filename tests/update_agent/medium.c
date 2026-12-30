/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The Host test composition of the update agent. See medium.h. The fake digest is not SHA-256 and
 * the fake signature is not ECDSA: they stand in for the verify port, so that the agent's order and
 * gates can be tested. The verify provider over PSA Crypto is separate work.
 */
#include "medium.h"

#include "image_state_host.h"
#include "update_agent_port.h"

#include <string.h>

#define LOG_CAPACITY 512u
#define FAKE_SIGNATURE_SIZE 64u
#define ERASED 0xFFu

const crux_update_config_t medium_config = {MEDIUM_HEADER_SIZE, MEDIUM_LOAD_ADDRESS};

typedef enum { OP_FULL = 0, OP_TORN = 1, OP_NONE = 2 } op_effect_t;

static uint8_t bytes[CRUX_IMAGE_SLOT_COUNT][MEDIUM_SLOT_SIZE];
static uint32_t write_block = 1;
static size_t op_count;
static medium_op_t op_log[LOG_CAPACITY];
static size_t cut_n;
static medium_cut_t cut_mode;
static bool power_lost;
static size_t slot_writes[CRUX_IMAGE_SLOT_COUNT];

static bool record_present;
static crux_image_attempt_t record_value;
static bool record_unreadable;
static bool record_store_fails;
static bool record_clear_fails;

static bool slot_erase_fails;
static size_t slot_erases_before_failure;
static uint32_t reported_size;
static uint32_t reported_sector_size;
static uint32_t reported_trailer_size;
static bool geometry_fails;

static size_t progress_calls;
static void (*progress_hook)(crux_update_state_t, uint32_t, uint32_t);
static size_t quiet_now;  /* slot and running-image calls since the last progress call */
static size_t quiet_most; /* the highest value of quiet_now */

static medium_counter_state_t counter_state[MEDIUM_COUNTER_COPIES];
static uint32_t counter_value[MEDIUM_COUNTER_COPIES];
static bool counter_store_fails;
static size_t counter_load_fault_n; /* loads until the faulty one; 0 is no fault */
static medium_counter_state_t counter_load_fault_state;
static uint32_t counter_load_fault_value;
static size_t counter_store_calls;
static size_t counter_load_calls;
static size_t counter_corrupt_calls;
static bool counter_corrupt_recovered;
static uint32_t counter_corrupt_value;
static size_t counter_unreadable_calls;
static int boot_protection = CRUX_UPDATE_PORT_BOOT_PROTECTION_ON;
static size_t boot_protection_reads;
static size_t boot_protection_reports;
static bool boot_protection_readable;
static bool running_read_fails;
static bool slot_read_fails;
static size_t running_read_calls;

/* ---- fake digest: four FNV-1a lanes, streaming ---- */

typedef struct {
    uint64_t lane[4];
} fake_hash_t;

static fake_hash_t hash_contexts[2];

static void fake_hash_init(fake_hash_t *h)
{
    for (unsigned i = 0; i < 4u; i++) {
        h->lane[i] = 0xcbf29ce484222325ull ^ (0x9e3779b97f4a7c15ull * (i + 1u));
    }
}

static void fake_hash_update(fake_hash_t *h, const uint8_t *data, size_t length)
{
    for (size_t at = 0; at < length; at++) {
        for (unsigned i = 0; i < 4u; i++) {
            h->lane[i] ^= data[at];
            h->lane[i] *= 0x100000001b3ull + 2ull * i;
        }
    }
}

static void fake_hash_final(const fake_hash_t *h, uint8_t out[CRUX_UPDATE_DIGEST_SIZE])
{
    for (unsigned i = 0; i < 4u; i++) {
        for (unsigned b = 0; b < 8u; b++) {
            out[i * 8u + b] = (uint8_t)(h->lane[i] >> (8u * b));
        }
    }
}

/* The trusted fake key is 0; another value is a key that the fake verify does not trust. */
#define TRUSTED_KEY 0x00u
#define UNTRUSTED_KEY 0x5Au

static void fake_signature_by(const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE], uint8_t key,
                              uint8_t *out)
{
    for (unsigned i = 0; i < CRUX_UPDATE_DIGEST_SIZE; i++) {
        out[i] = (uint8_t)(digest[i] ^ key);
        out[CRUX_UPDATE_DIGEST_SIZE + i] = (uint8_t)(~digest[i] ^ key);
    }
}

static void fake_signature(const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE], uint8_t *out)
{
    fake_signature_by(digest, TRUSTED_KEY, out);
}

/* ---- the medium ---- */

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_u16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    put_u16(p, v);
    put_u16(p + 2, v >> 16);
}

/* The double's header view follows the bytes: valid while the header magic is whole. */
static void sync_header(crux_image_slot_t slot)
{
    crux_image_port_slot_view_t view = image_state_host_slot_peek(slot);
    view.header_valid = read_u32(bytes[slot]) == 0x96f3b83du;
    if (view.header_valid) {
        view.version.major = bytes[slot][20];
        view.version.minor = bytes[slot][21];
        view.version.revision = (uint16_t)(bytes[slot][22] | (bytes[slot][23] << 8));
        view.version.build = read_u32(&bytes[slot][24]);
    } else {
        view.version = (crux_image_version_t){0, 0, 0, 0};
    }
    image_state_host_slot_put(slot, &view);
}

static void clear_trailer(crux_image_slot_t slot)
{
    crux_image_port_slot_view_t view = image_state_host_slot_peek(slot);
    view.magic = CRUX_IMAGE_PORT_MAGIC_UNSET;
    view.image_ok = CRUX_IMAGE_PORT_FLAG_UNSET;
    view.copy_done = CRUX_IMAGE_PORT_FLAG_UNSET;
    image_state_host_slot_put(slot, &view);
}

static bool trailer_sector(uint32_t sector)
{
    uint32_t start = sector * MEDIUM_SECTOR_SIZE;
    return start + MEDIUM_SECTOR_SIZE > MEDIUM_SLOT_SIZE - MEDIUM_TRAILER_SIZE;
}

static op_effect_t op_begin(medium_op_kind_t kind, crux_image_slot_t slot, uint32_t offset,
                            uint32_t length)
{
    if (power_lost) {
        return OP_NONE;
    }
    if (op_count < LOG_CAPACITY) {
        op_log[op_count] = (medium_op_t){kind, slot, offset, length};
    }
    op_count++;
    if (cut_n != 0 && op_count == cut_n) {
        power_lost = true;
        if (cut_mode == MEDIUM_CUT_TORN) {
            return OP_TORN;
        }
        return cut_mode == MEDIUM_CUT_LANDS ? OP_FULL : OP_NONE;
    }
    return OP_FULL;
}

static bool running_slot(crux_image_slot_t *running)
{
    crux_image_boot_record_t record;
    if (crux_image_boot_record_get(&record) != CRUX_IMAGE_OK) {
        return false;
    }
    *running = record.running_slot;
    return true;
}

/* Every write of the image state contract is a medium operation too. */
static void contract_write_hook(void)
{
    op_effect_t effect = op_begin(MEDIUM_OP_CONTRACT_WRITE, 0, 0, 0);
    if (effect == OP_FULL) {
        return;
    }
    if (effect == OP_TORN) {
        crux_image_slot_t running = 0;
        if (running_slot(&running)) {
            crux_image_slot_t other = (crux_image_slot_t)(1u - running);
            crux_image_port_slot_view_t run = image_state_host_slot_peek(running);
            crux_image_port_slot_view_t view = image_state_host_slot_peek(other);
            if (run.image_ok != CRUX_IMAGE_PORT_FLAG_SET) {
                run.image_ok = CRUX_IMAGE_PORT_FLAG_INVALID; /* a torn confirm flag */
                image_state_host_slot_put(running, &run);
            } else if (view.magic == CRUX_IMAGE_PORT_MAGIC_UNSET) {
                view.magic = CRUX_IMAGE_PORT_MAGIC_BAD; /* a torn request magic */
                image_state_host_slot_put(other, &view);
            }
        }
    }
    image_state_host_fail_nth_write(1); /* this write does not land */
}

void medium_init(void)
{
    image_state_host_init();
    image_state_host_set_write_hook(contract_write_hook);
    memset(bytes, ERASED, sizeof(bytes));
    write_block = 1;
    op_count = 0;
    cut_n = 0;
    power_lost = false;
    memset(slot_writes, 0, sizeof(slot_writes));
    record_present = false;
    record_unreadable = false;
    record_store_fails = false;
    record_clear_fails = false;
    slot_erase_fails = false;
    slot_erases_before_failure = 0;
    medium_set_reported_geometry(0, 0, 0);
    geometry_fails = false;
    progress_calls = 0;
    progress_hook = NULL;
    quiet_now = 0;
    quiet_most = 0;
    medium_counter_set(MEDIUM_COUNTER_OK, 1);
    counter_store_fails = false;
    counter_load_fault_n = 0;
    counter_store_calls = 0;
    counter_load_calls = 0;
    counter_corrupt_calls = 0;
    counter_corrupt_recovered = false;
    counter_corrupt_value = 0;
    counter_unreadable_calls = 0;
    boot_protection = CRUX_UPDATE_PORT_BOOT_PROTECTION_ON;
    boot_protection_reads = 0;
    boot_protection_reports = 0;
    boot_protection_readable = false;
    running_read_fails = false;
    slot_read_fails = false;
    running_read_calls = 0;

    static uint8_t image[MEDIUM_IMAGE_MAX];
    medium_image_spec_t spec = medium_image_default(1, 0, 0);
    size_t size = medium_image_build(&spec, image, sizeof(image));
    medium_slot_load(0, image, size, true);
    crux_update_core_reset();
}

void medium_set_write_block(uint32_t block)
{
    write_block = block;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in medium.h
void medium_cut_at(size_t n, medium_cut_t mode)
{
    cut_n = n == 0 ? 0 : op_count + n;
    cut_mode = mode;
}

bool medium_power_lost(void)
{
    return power_lost;
}

size_t medium_op_count(void)
{
    return op_count;
}

medium_op_t medium_op(size_t index)
{
    return op_log[index];
}

size_t medium_op_find(medium_op_kind_t kind, uint32_t offset)
{
    for (size_t i = 0; i < op_count && i < LOG_CAPACITY; i++) {
        if (op_log[i].kind == kind && (offset == UINT32_MAX || op_log[i].offset == offset)) {
            return i + 1u;
        }
    }
    return 0;
}

void medium_reboot(void)
{
    crux_image_port_slot_view_t before[CRUX_IMAGE_SLOT_COUNT];
    power_lost = false;
    cut_n = 0;
    op_count = 0;
    record_store_fails = false;
    record_clear_fails = false;
    slot_erase_fails = false;
    slot_erases_before_failure = 0;
    counter_store_fails = false;
    counter_load_fault_n = 0;
    image_state_host_fail_nth_write(0);
    for (crux_image_slot_t s = 0; s < CRUX_IMAGE_SLOT_COUNT; s++) {
        before[s] = image_state_host_slot_peek(s);
    }
    image_state_host_boot();
    for (crux_image_slot_t s = 0; s < CRUX_IMAGE_SLOT_COUNT; s++) {
        crux_image_port_slot_view_t after = image_state_host_slot_peek(s);
        if (before[s].header_valid && !after.header_valid) {
            memset(bytes[s], ERASED, sizeof(bytes[s])); /* the model erased the whole slot */
        }
    }
    crux_image_core_reset();
    crux_update_core_reset();
}

void medium_slot_load(crux_image_slot_t slot, const uint8_t *image, size_t size, bool confirmed)
{
    memset(bytes[slot], ERASED, sizeof(bytes[slot]));
    memcpy(bytes[slot], image, size);
    clear_trailer(slot);
    sync_header(slot);
    crux_image_port_slot_view_t view = image_state_host_slot_peek(slot);
    if (confirmed) {
        view.magic = CRUX_IMAGE_PORT_MAGIC_GOOD;
        view.image_ok = CRUX_IMAGE_PORT_FLAG_SET;
        view.copy_done = CRUX_IMAGE_PORT_FLAG_SET;
    }
    image_state_host_slot_put(slot, &view);
}

const uint8_t *medium_slot_bytes(crux_image_slot_t slot)
{
    return bytes[slot];
}

static bool trailer_blank(crux_image_slot_t slot)
{
    crux_image_port_slot_view_t view = image_state_host_slot_peek(slot);
    return view.magic == CRUX_IMAGE_PORT_MAGIC_UNSET &&
           view.image_ok == CRUX_IMAGE_PORT_FLAG_UNSET &&
           view.copy_done == CRUX_IMAGE_PORT_FLAG_UNSET;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): offset then length, as the slot port
static bool range_blank(crux_image_slot_t slot, uint32_t offset, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) {
        if (bytes[slot][offset + i] != ERASED) {
            return false;
        }
    }
    return true;
}

bool medium_slot_blank(crux_image_slot_t slot)
{
    return range_blank(slot, 0, MEDIUM_SLOT_SIZE) && trailer_blank(slot);
}

crux_image_slot_state_t medium_slot_state(crux_image_slot_t slot)
{
    crux_image_slot_info_t info;
    if (crux_image_slot_get(slot, &info) != CRUX_IMAGE_OK) {
        return CRUX_IMAGE_SLOT_INVALID;
    }
    return info.state;
}

static void erase_sector_bytes(crux_image_slot_t slot, uint32_t sector, uint32_t length)
{
    memset(&bytes[slot][(size_t)sector * MEDIUM_SECTOR_SIZE], ERASED, length);
    if (trailer_sector(sector) && length == MEDIUM_SECTOR_SIZE) {
        clear_trailer(slot);
    }
    if (sector == 0) {
        /* the double's verdict was about the old image, which is gone with its header */
        image_state_host_slot_set_image_valid(slot, true);
    }
    sync_header(slot);
}

void medium_slot_erase_sector(crux_image_slot_t slot, uint32_t sector)
{
    erase_sector_bytes(slot, sector, MEDIUM_SECTOR_SIZE);
}

size_t medium_slot_write_count(crux_image_slot_t slot)
{
    return slot_writes[slot];
}

bool medium_record_get(crux_image_attempt_t *attempt)
{
    if (record_present && attempt != NULL) {
        *attempt = record_value;
    }
    return record_present;
}

void medium_record_set(const crux_image_attempt_t *attempt)
{
    record_present = attempt != NULL;
    if (attempt != NULL) {
        record_value = *attempt;
    }
}

void medium_record_set_unreadable(bool unreadable)
{
    record_unreadable = unreadable;
}

void medium_record_fail_next_store(bool fails)
{
    record_store_fails = fails;
}

void medium_record_fail_next_clear(bool fails)
{
    record_clear_fails = fails;
}

void medium_fail_next_slot_erase(bool fails)
{
    slot_erase_fails = fails;
}

void medium_fail_slot_erase_after(size_t erases)
{
    slot_erases_before_failure = erases + 1u;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in medium.h
void medium_set_reported_geometry(uint32_t size, uint32_t sector_size, uint32_t trailer_size)
{
    const bool own = size == 0 && sector_size == 0 && trailer_size == 0;
    reported_size = own ? MEDIUM_SLOT_SIZE : size;
    reported_sector_size = own ? MEDIUM_SECTOR_SIZE : sector_size;
    reported_trailer_size = own ? MEDIUM_TRAILER_SIZE : trailer_size;
}

void medium_fail_slot_geometry(bool fails)
{
    geometry_fails = fails;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in medium.h
void medium_counter_set(medium_counter_state_t state, uint32_t value)
{
    for (uint32_t c = 0; c < MEDIUM_COUNTER_COPIES; c++) {
        medium_counter_copy_set(c, state, value);
    }
}

medium_counter_state_t medium_counter_get(uint32_t *value)
{
    for (uint32_t c = 1; c < MEDIUM_COUNTER_COPIES; c++) {
        if (counter_state[c] != counter_state[0] ||
            (counter_state[0] == MEDIUM_COUNTER_OK && counter_value[c] != counter_value[0])) {
            return MEDIUM_COUNTER_MIXED;
        }
    }
    if (value != NULL) {
        *value = counter_value[0];
    }
    return counter_state[0];
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in medium.h
void medium_counter_copy_set(uint32_t copy, medium_counter_state_t state, uint32_t value)
{
    counter_state[copy] = state;
    counter_value[copy] = value;
}

medium_counter_state_t medium_counter_copy_get(uint32_t copy, uint32_t *value)
{
    if (value != NULL) {
        *value = counter_value[copy];
    }
    return counter_state[copy];
}

void medium_counter_fail_next_store(bool fails)
{
    counter_store_fails = fails;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in medium.h
void medium_counter_fault_load(size_t n, medium_counter_state_t state, uint32_t value)
{
    counter_load_fault_n = n;
    counter_load_fault_state = state;
    counter_load_fault_value = value;
}

size_t medium_counter_store_calls(void)
{
    return counter_store_calls;
}

size_t medium_counter_load_calls(void)
{
    return counter_load_calls;
}

size_t medium_counter_corrupt_calls(void)
{
    return counter_corrupt_calls;
}

bool medium_counter_corrupt_recovered(void)
{
    return counter_corrupt_recovered;
}

uint32_t medium_counter_corrupt_value(void)
{
    return counter_corrupt_value;
}

size_t medium_counter_unreadable_calls(void)
{
    return counter_unreadable_calls;
}

void medium_boot_protection_set(int state)
{
    boot_protection = state;
}

size_t medium_boot_protection_reads(void)
{
    return boot_protection_reads;
}

size_t medium_boot_protection_reports(void)
{
    return boot_protection_reports;
}

bool medium_boot_protection_readable(void)
{
    return boot_protection_readable;
}

void medium_running_read_fails(bool fails)
{
    running_read_fails = fails;
}

void medium_fail_slot_reads(bool fails)
{
    slot_read_fails = fails;
}

size_t medium_running_read_calls(void)
{
    return running_read_calls;
}

size_t medium_progress_count(void)
{
    return progress_calls;
}

size_t medium_quiet_most(void)
{
    return quiet_most;
}

void medium_set_progress_hook(void (*hook)(crux_update_state_t, uint32_t, uint32_t))
{
    progress_hook = hook;
}

/* ---- ports ---- */

static void quiet_call(void)
{
    quiet_now++;
    quiet_most = quiet_now > quiet_most ? quiet_now : quiet_most;
}

static bool staging_slot(crux_image_slot_t slot)
{
    crux_image_slot_t running = 0;
    return slot < CRUX_IMAGE_SLOT_COUNT && running_slot(&running) && slot != running;
}

bool crux_update_port_slot_geometry(crux_image_slot_t slot, crux_update_port_slot_geometry_t *geo)
{
    if (geometry_fails || !staging_slot(slot)) {
        return false;
    }
    *geo = (crux_update_port_slot_geometry_t){reported_size, reported_sector_size,
                                              reported_trailer_size, write_block, ERASED};
    return true;
}

bool crux_update_port_slot_erase(crux_image_slot_t slot, uint32_t sector)
{
    quiet_call();
    if (!staging_slot(slot) || sector >= MEDIUM_SECTOR_COUNT) {
        return false;
    }
    slot_writes[slot]++;
    if (slot_erase_fails) {
        slot_erase_fails = false;
        return false;
    }
    if (slot_erases_before_failure != 0) {
        slot_erases_before_failure--;
        if (slot_erases_before_failure == 0) {
            return false;
        }
    }
    op_effect_t effect = op_begin(MEDIUM_OP_SLOT_ERASE, slot, sector, MEDIUM_SECTOR_SIZE);
    if (effect == OP_FULL) {
        erase_sector_bytes(slot, sector, MEDIUM_SECTOR_SIZE);
        return true;
    }
    if (effect == OP_TORN) {
        erase_sector_bytes(slot, sector, MEDIUM_SECTOR_SIZE / 2u);
    }
    return false;
}

bool crux_update_port_slot_sector_blank(crux_image_slot_t slot, uint32_t sector, bool *blank)
{
    quiet_call();
    if (slot >= CRUX_IMAGE_SLOT_COUNT || sector >= MEDIUM_SECTOR_COUNT) {
        return false;
    }
    *blank = range_blank(slot, sector * MEDIUM_SECTOR_SIZE, MEDIUM_SECTOR_SIZE) &&
             (!trailer_sector(sector) || trailer_blank(slot));
    return true;
}

/* A NOR write programs erased bytes only, at aligned offsets, outside the trailer. */
bool crux_update_port_slot_write(crux_image_slot_t slot, uint32_t offset, const void *data,
                                 uint32_t length)
{
    quiet_call();
    if (!staging_slot(slot) || offset % write_block != 0 || length % write_block != 0 ||
        offset + length > MEDIUM_SLOT_SIZE - MEDIUM_TRAILER_SIZE ||
        !range_blank(slot, offset, length)) {
        return false;
    }
    slot_writes[slot]++;
    op_effect_t effect = op_begin(MEDIUM_OP_SLOT_WRITE, slot, offset, length);
    if (effect == OP_NONE) {
        return false;
    }
    uint32_t landed = effect == OP_FULL ? length : (length / 2u) / write_block * write_block;
    memcpy(&bytes[slot][offset], data, landed);
    sync_header(slot);
    return effect == OP_FULL;
}

bool crux_update_port_slot_read(crux_image_slot_t slot, uint32_t offset, void *data,
                                uint32_t length)
{
    quiet_call();
    if (slot_read_fails || slot >= CRUX_IMAGE_SLOT_COUNT || offset + length > MEDIUM_SLOT_SIZE) {
        return false;
    }
    memcpy(data, &bytes[slot][offset], length);
    return true;
}

bool crux_update_port_record_load(bool *present, crux_image_attempt_t *attempt)
{
    if (record_unreadable) {
        return false;
    }
    *present = record_present;
    if (record_present) {
        *attempt = record_value;
    }
    return true;
}

/* The store contract of row U2: a torn or lost store leaves the previous record. */
bool crux_update_port_record_store(const crux_image_attempt_t *attempt)
{
    if (record_store_fails) {
        record_store_fails = false;
        return false;
    }
    if (op_begin(MEDIUM_OP_RECORD_STORE, 0, 0, 0) != OP_FULL) {
        return false;
    }
    record_present = true;
    record_value = *attempt;
    record_unreadable = false;
    return true;
}

bool crux_update_port_record_clear(void)
{
    if (record_clear_fails) {
        record_clear_fails = false;
        return false;
    }
    if (op_begin(MEDIUM_OP_RECORD_CLEAR, 0, 0, 0) != OP_FULL) {
        return false;
    }
    record_present = false;
    return true;
}

bool crux_update_port_hash_begin(crux_update_hash_context_t context)
{
    fake_hash_init(&hash_contexts[context]);
    return true;
}

bool crux_update_port_hash_update(crux_update_hash_context_t context, const void *data,
                                  size_t length)
{
    fake_hash_update(&hash_contexts[context], data, length);
    return true;
}

bool crux_update_port_hash_finish(crux_update_hash_context_t context,
                                  uint8_t digest[CRUX_UPDATE_DIGEST_SIZE])
{
    fake_hash_final(&hash_contexts[context], digest);
    return true;
}

/* Stands for the SHA-256 of the trusted key, which selects the key in the bootloader. */
static const uint8_t trusted_key_hash[CRUX_UPDATE_DIGEST_SIZE] = {0x4b};

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the private port fixes this signature
bool crux_update_port_signature_verify(const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE],
                                       const uint8_t *signature, size_t signature_length,
                                       const uint8_t *key_hash)
{
    uint8_t expected[FAKE_SIGNATURE_SIZE];
    fake_signature(digest, expected);
    return signature_length == FAKE_SIGNATURE_SIZE &&
           memcmp(signature, expected, FAKE_SIGNATURE_SIZE) == 0 &&
           (key_hash == NULL || memcmp(key_hash, trusted_key_hash, sizeof(trusted_key_hash)) == 0);
}

crux_update_port_counter_result_t crux_update_port_counter_load(uint32_t copy, uint32_t *value)
{
    counter_load_calls++;
    if (copy >= MEDIUM_COUNTER_COPIES) {
        return CRUX_UPDATE_PORT_COUNTER_IO;
    }
    bool faulty = false;
    if (counter_load_fault_n != 0) {
        counter_load_fault_n--;
        faulty = counter_load_fault_n == 0;
    }
    switch (faulty ? counter_load_fault_state : counter_state[copy]) {
    case MEDIUM_COUNTER_OK:
        *value = faulty ? counter_load_fault_value : counter_value[copy];
        return CRUX_UPDATE_PORT_COUNTER_OK;
    case MEDIUM_COUNTER_EMPTY:
        return CRUX_UPDATE_PORT_COUNTER_EMPTY;
    case MEDIUM_COUNTER_CORRUPT:
        return CRUX_UPDATE_PORT_COUNTER_CORRUPT;
    default:
        return CRUX_UPDATE_PORT_COUNTER_IO;
    }
}

/*
 * The store contract for one copy: durable on true, the other copy untouched, never lower than a
 * valid value. After a cut the copy holds the previous value (lost) or fails its integrity check
 * (torn). The operation's offset is the copy.
 */
bool crux_update_port_counter_store(uint32_t copy, uint32_t value)
{
    counter_store_calls++;
    if (counter_store_fails) {
        counter_store_fails = false;
        return false;
    }
    if (copy >= MEDIUM_COUNTER_COPIES || counter_state[copy] == MEDIUM_COUNTER_IO ||
        (counter_state[copy] == MEDIUM_COUNTER_OK && value < counter_value[copy])) {
        return false;
    }
    op_effect_t result = op_begin(MEDIUM_OP_COUNTER_STORE, 0, copy, 4);
    if (result == OP_TORN) {
        counter_state[copy] = MEDIUM_COUNTER_CORRUPT;
        return false;
    }
    if (result != OP_FULL) {
        return false; /* lost: the previous value stays */
    }
    counter_state[copy] = MEDIUM_COUNTER_OK;
    counter_value[copy] = value;
    return true;
}

bool crux_update_port_running_read(uint32_t offset, void *data, uint32_t length)
{
    quiet_call();
    running_read_calls++;
    crux_image_slot_t running = 0;
    if (running_read_fails || !running_slot(&running) || offset > MEDIUM_SLOT_SIZE ||
        length > MEDIUM_SLOT_SIZE - offset) {
        return false;
    }
    memcpy(data, &bytes[running][offset], length);
    return true;
}

void crux_update_port_counter_corrupt(bool recovered, uint32_t value)
{
    counter_corrupt_calls++;
    counter_corrupt_recovered = recovered;
    counter_corrupt_value = value;
}

void crux_update_port_counter_unreadable(void)
{
    counter_unreadable_calls++;
}

crux_update_port_boot_protection_t crux_update_port_boot_protection_read(void)
{
    boot_protection_reads++;
    return (crux_update_port_boot_protection_t)boot_protection;
}

void crux_update_port_boot_protection_missing(bool readable)
{
    boot_protection_reports++;
    boot_protection_readable = readable;
}

void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    progress_calls++;
    quiet_now = 0;
    if (progress_hook != NULL) {
        progress_hook(phase, done, total);
    }
}

/* ---- image builder ---- */

medium_image_spec_t medium_image_default(uint8_t major, uint8_t minor, uint16_t revision)
{
    return (medium_image_spec_t){{major, minor, revision, 7},
                                 3000,
                                 0x00000020u,
                                 MEDIUM_LOAD_ADDRESS,
                                 MEDIUM_HEADER_SIZE,
                                 true,
                                 true,
                                 true,
                                 1,
                                 MEDIUM_COUNTER_ENTRY_PROTECTED,
                                 0,
                                 MEDIUM_KEY_HASH_ENTRY_PRESENT};
}

#define TLV_KEYHASH 0x01u
#define TLV_SEC_CNT 0x50u
#define TLV_EXTRA 0x60u /* a protected entry of another type, for size tests */

/* The protected area's size for the spec: information header and entries. */
static uint16_t protected_size_of(const medium_image_spec_t *spec)
{
    if (!spec->protected_area) {
        return 0;
    }
    uint32_t size = 4u;
    switch (spec->counter_entry) {
    case MEDIUM_COUNTER_ENTRY_PROTECTED:
        size += 8u;
        break;
    case MEDIUM_COUNTER_ENTRY_DUPLICATE:
        size += 16u;
        break;
    case MEDIUM_COUNTER_ENTRY_SHORT:
        size += 6u;
        break;
    default:
        break;
    }
    if (spec->protected_extra != 0) {
        size += 4u + spec->protected_extra;
    }
    return (uint16_t)size;
}

static size_t put_tlv(uint8_t *out, uint16_t type, const uint8_t *value, uint16_t length)
{
    put_u16(out, type);
    put_u16(out + 2, length);
    memcpy(out + 4, value, length);
    return 4u + length;
}

size_t medium_image_build(const medium_image_spec_t *spec, uint8_t *out, size_t capacity)
{
    const uint16_t protected_size = protected_size_of(spec);
    uint8_t counter[4];
    put_u32(counter, spec->security_counter);
    memset(out, 0, capacity);
    put_u32(&out[0], 0x96f3b83du);
    put_u32(&out[4], spec->load_address);
    put_u16(&out[8], spec->header_size);
    put_u16(&out[10], protected_size);
    put_u32(&out[12], spec->body_size);
    put_u32(&out[16], spec->flags);
    out[20] = spec->version.major;
    out[21] = spec->version.minor;
    put_u16(&out[22], spec->version.revision);
    put_u32(&out[24], spec->version.build);

    size_t at = spec->header_size;
    for (uint32_t i = 0; i < spec->body_size; i++) {
        out[at + i] = (uint8_t)(i * 7u + spec->version.minor + spec->version.revision);
    }
    at += spec->body_size;
    if (spec->protected_area) {
        put_u16(&out[at], 0x6908u);
        put_u16(&out[at + 2], protected_size);
        at += 4u;
        if (spec->counter_entry == MEDIUM_COUNTER_ENTRY_PROTECTED ||
            spec->counter_entry == MEDIUM_COUNTER_ENTRY_DUPLICATE) {
            at += put_tlv(&out[at], TLV_SEC_CNT, counter, sizeof(counter));
        }
        if (spec->counter_entry == MEDIUM_COUNTER_ENTRY_DUPLICATE) {
            at += put_tlv(&out[at], TLV_SEC_CNT, counter, sizeof(counter));
        }
        if (spec->counter_entry == MEDIUM_COUNTER_ENTRY_SHORT) {
            at += put_tlv(&out[at], TLV_SEC_CNT, counter, 2u);
        }
        if (spec->protected_extra != 0) {
            put_u16(&out[at], TLV_EXTRA);
            put_u16(&out[at + 2], spec->protected_extra);
            at += 4u + spec->protected_extra; /* zero bytes, cleared above */
        }
    }

    uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
    fake_hash_t h;
    fake_hash_init(&h);
    fake_hash_update(&h, out, at);
    fake_hash_final(&h, digest);

    size_t info = at;
    at += 4u;
    if (spec->key_hash_entry == MEDIUM_KEY_HASH_ENTRY_SHORT) {
        at += put_tlv(&out[at], TLV_KEYHASH, trusted_key_hash, sizeof(trusted_key_hash) - 1u);
    } else if (spec->key_hash_entry != MEDIUM_KEY_HASH_ENTRY_NONE &&
               spec->key_hash_entry != MEDIUM_KEY_HASH_ENTRY_LAST) {
        at += put_tlv(&out[at], TLV_KEYHASH, trusted_key_hash, sizeof(trusted_key_hash));
    }
    if (spec->key_hash_entry == MEDIUM_KEY_HASH_ENTRY_DUPLICATE) {
        at += put_tlv(&out[at], TLV_KEYHASH, trusted_key_hash, sizeof(trusted_key_hash));
    }
    if (spec->sha256) {
        at += put_tlv(&out[at], 0x10u, digest, sizeof(digest));
    }
    if (spec->signature) {
        uint8_t signature[FAKE_SIGNATURE_SIZE];
        fake_signature(digest, signature);
        at += put_tlv(&out[at], 0x22u, signature, sizeof(signature));
    }
    if (spec->key_hash_entry == MEDIUM_KEY_HASH_ENTRY_LAST) {
        at += put_tlv(&out[at], TLV_KEYHASH, trusted_key_hash, sizeof(trusted_key_hash));
    }
    if (spec->counter_entry == MEDIUM_COUNTER_ENTRY_UNPROTECTED) {
        at += put_tlv(&out[at], TLV_SEC_CNT, counter, sizeof(counter));
    }
    put_u16(&out[info], 0x6907u);
    put_u16(&out[info + 2], (uint32_t)(at - info));
    return at;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in medium.h
size_t medium_image_tlv_value_offset(const uint8_t *image, size_t size, uint16_t type)
{
    uint32_t header = image[8] | (image[9] << 8);
    uint32_t protected_size = image[10] | (image[11] << 8);
    size_t at = header + read_u32(&image[12]) + protected_size + 4u;
    while (at + 4u <= size) {
        uint16_t t = (uint16_t)(image[at] | (image[at + 1] << 8));
        uint16_t l = (uint16_t)(image[at + 2] | (image[at + 3] << 8));
        if (t == type) {
            return at + 4u;
        }
        at += 4u + l;
    }
    return 0;
}

/* The digest of the range that the SHA-256 entry covers: header, body and protected area. */
static void covered_digest(const uint8_t *image, uint8_t digest[CRUX_UPDATE_DIGEST_SIZE])
{
    uint32_t header = image[8] | (image[9] << 8);
    uint32_t protected_size = image[10] | (image[11] << 8);
    fake_hash_t h;
    fake_hash_init(&h);
    fake_hash_update(&h, image, header + read_u32(&image[12]) + protected_size);
    fake_hash_final(&h, digest);
}

void medium_image_reseal_digest(uint8_t *image, size_t size)
{
    size_t at = medium_image_tlv_value_offset(image, size, 0x10u);
    if (at != 0) {
        covered_digest(image, &image[at]);
    }
}

void medium_image_sign_with_untrusted_key(uint8_t *image, size_t size)
{
    size_t at = medium_image_tlv_value_offset(image, size, 0x22u);
    if (at != 0) {
        uint8_t digest[CRUX_UPDATE_DIGEST_SIZE];
        covered_digest(image, digest);
        fake_signature_by(digest, UNTRUSTED_KEY, &image[at]);
    }
}

/* ---- source ---- */

static bool source_read(void *context, size_t offset, void *buffer, size_t length)
{
    medium_source_t *s = context;
    s->reads++;
    if (s->fail_reads || offset > s->size || length > s->size - offset) {
        return false;
    }
    memcpy(buffer, &s->data[offset], length);
    if (s->mutate && s->reached_end && s->mutate_offset >= offset &&
        s->mutate_offset < offset + length) {
        uint8_t *out = buffer;
        out[s->mutate_offset - offset] = (uint8_t)~out[s->mutate_offset - offset];
    }
    if (offset + length == s->size) {
        s->reached_end = true;
    }
    return true;
}

crux_update_source_t medium_source(medium_source_t *state, const uint8_t *data, size_t size)
{
    *state = (medium_source_t){data, size, false, 0, false, false, 0};
    return (crux_update_source_t){size, source_read, state};
}
