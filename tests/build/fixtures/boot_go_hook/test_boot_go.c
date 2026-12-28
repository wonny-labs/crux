/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MCUboot's real main.c, loader and serial recovery with the hook of Crux, from one start to the
 * next. Each start is a new process, so MCUboot's static state is as after a reset. The slots, the
 * boot mode, the reset cause and the time are in memory that all starts share. The time is
 * simulated. The power can fail in any write or erase of a slot. The images have a signature in a
 * build with CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256, else only a SHA-256.
 */
#include "stand_in.h"

#include "boot_serial/boot_serial.h"
#include "bootutil/bootutil.h"
#include "bootutil/bootutil_public.h"
#include "bootutil/crypto/sha.h"
#include "bootutil/image.h"
#include "bootutil/mcuboot_status.h"
#include "bootutil_priv.h"
#include "do_boot.h"
#include "flash_map_backend/flash_map_backend.h"
#include "serial_adapter/serial_adapter.h"
#include "sign.h"
#include "watchdog.h"

#include <zcbor_encode.h>

#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define SLOT_SIZE 0x8000u
#define SECTOR_SIZE 0x1000u
#define HEADER_SIZE 0x200u
#define PAYLOAD_SIZE 0x1000u
#define LOAD_ADDRESS 0x80000000u
#define HASH_SIZE 32u
#define SIGNED_SIZE (HEADER_SIZE + PAYLOAD_SIZE)
#define TLV_SIZE (sizeof(struct image_tlv_info) + sizeof(struct image_tlv) + HASH_SIZE)
#define IMAGE_SIZE_MAX (SIGNED_SIZE + TLV_SIZE + SIGNATURE_SIZE_MAX)
#define CHUNK 512u
#define MESSAGES 16u
#define SESSION_LIMIT_MS 600000u
#define FOR_EVER_MS (6u * SESSION_LIMIT_MS)
#define WATCHDOG_MS 5000u
#define NO_REPLY INT32_MIN

/* The mcumgr protocol (boot_serial_priv.h) */
#define OP_READ 0u
#define OP_WRITE 2u
#define GROUP_OS 0u
#define GROUP_IMAGE 1u
#define ID_RESET 5u
#define ID_STATE 0u
#define ID_UPLOAD 1u
#define RC_NO_ENTRY 5

enum outcome {
    NOTHING,
    IMAGE_STARTED,
    RESTARTED,
    WATCHDOG_BARKED,
    WAITS_FOR_EVER,
    POWER_LOST,
};

struct message {
    uint8_t data[CHUNK + 100];
    size_t size;
};

struct unit {
    uint8_t slots[2][SLOT_SIZE];
    uint32_t reset_cause;
    uint32_t supported_causes;
    int cause_error;
    int boot_mode; /* a negative value: the record is not valid */
    bool boot_mode_is_read_only;
    uint32_t time_ms;
    uint32_t watchdog_fed_ms;
    /* The power fails in this write or erase of the next start. 0: it does not fail. */
    unsigned int power_fails_at;
    unsigned int changes;

    /* The last start */
    enum outcome outcome;
    unsigned int version;
    unsigned int sessions;
    uint32_t session_opened_ms;

    /* What the client of the recovery port sends, and the answers */
    struct message requests[MESSAGES];
    struct message answers[MESSAGES];
    size_t request_count;
    size_t next_request;
};

static struct unit *unit;
static uint8_t ram[SLOT_SIZE];
static struct flash_area areas[2] = {{.id = 1, .size = SLOT_SIZE}, {.id = 2, .size = SLOT_SIZE}};
static int failures;

int mcuboot_main(void);

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            printf("line %d: %s\n", __LINE__, #condition);                                         \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

/* ---- Zephyr ---- */

static void __attribute__((noreturn)) end_of_start(enum outcome outcome)
{
    unit->outcome = outcome;
    exit(0);
}

static void pass(uint32_t ms)
{
    unit->time_ms += ms;
    if (unit->time_ms - unit->watchdog_fed_ms > WATCHDOG_MS) {
        unit->reset_cause = RESET_WATCHDOG;
        end_of_start(WATCHDOG_BARKED);
    }
}

int32_t k_sleep(k_timeout_t timeout)
{
    pass((uint32_t)timeout.ms);
    return 0;
}

void k_busy_wait(uint32_t us)
{
    pass(us / 1000u);
}

void k_cpu_idle(void)
{
}

uint32_t k_uptime_get_32(void)
{
    return unit->time_ms;
}

void sys_reboot(int type)
{
    (void)type;
    unit->reset_cause = RESET_SOFTWARE;
    end_of_start(RESTARTED);
}

int hwinfo_get_reset_cause(uint32_t *cause)
{
    if (unit->cause_error == 0) {
        *cause = unit->reset_cause;
    }
    return unit->cause_error;
}

int hwinfo_get_supported_reset_cause(uint32_t *supported)
{
    *supported = unit->supported_causes;
    return 0;
}

int bootmode_check(uint8_t boot_mode)
{
    return (unit->boot_mode < 0) ? unit->boot_mode : (unit->boot_mode == boot_mode);
}

int bootmode_set(uint8_t boot_mode)
{
    if (unit->boot_mode_is_read_only) {
        return -EIO;
    }
    unit->boot_mode = boot_mode;
    return 0;
}

int bootmode_clear(void)
{
    return bootmode_set(0);
}

/* ---- MCUboot's port ---- */

void os_heap_init(void)
{
}

void mcuboot_watchdog_setup(void)
{
}

void mcuboot_watchdog_feed(void)
{
    unit->watchdog_fed_ms = unit->time_ms;
}

struct nmgr_hdr;
int bs_peruser_system_specific(const struct nmgr_hdr *header, const char *buffer, int size,
                               zcbor_state_t *state)
{
    (void)header;
    (void)buffer;
    (void)size;
    (void)state;
    return -1;
}

void do_boot(const struct boot_rsp *response)
{
    unit->version = response->br_hdr->ih_ver.iv_major;
    end_of_start(IMAGE_STARTED);
}

int boot_console_init(void)
{
    unit->sessions++;
    unit->session_opened_ms = unit->time_ms;
    return 0;
}

int console_out(int c)
{
    return c;
}

/* The client sends one request after the answer to the one before, and is silent after the last. */
int console_read(char *data, int size, int *newline)
{
    const struct message *request = &unit->requests[unit->next_request];

    *newline = 0;
    if (unit->next_request == unit->request_count) {
        pass(1000u);
        if (unit->time_ms - unit->session_opened_ms > FOR_EVER_MS) {
            end_of_start(WAITS_FOR_EVER);
        }
        return 0;
    }
    if ((size_t)size < request->size) {
        printf("the buffer of MCUboot is too small for the request\n");
        exit(4);
    }
    memcpy(data, request->data, request->size);
    unit->next_request++;
    pass(10u);
    return (int)request->size;
}

void console_write(const char *data, int size)
{
    struct message *answer = &unit->answers[unit->next_request - 1u];

    if ((size_t)size > sizeof(answer->data) - answer->size) {
        printf("the answer is too long\n");
        exit(4);
    }
    memcpy(&answer->data[answer->size], data, (size_t)size);
    answer->size += (size_t)size;
}

struct bootsim_ram_info *bootsim_get_ram_info(void)
{
    static struct bootsim_ram_info info;

    info.start = LOAD_ADDRESS;
    info.size = sizeof(ram);
    info.base = (uintptr_t)ram - LOAD_ADDRESS;
    return &info;
}

int flash_area_open(uint8_t id, const struct flash_area **area)
{
    if ((id != 1) && (id != 2)) {
        return -1;
    }
    *area = &areas[id - 1];
    return 0;
}

void flash_area_close(const struct flash_area *area)
{
    (void)area;
}

static bool inside(const struct flash_area *area, uint32_t offset, uint32_t size)
{
    return (offset <= area->size) && (size <= area->size - offset);
}

int flash_area_read(const struct flash_area *area, uint32_t offset, void *data, uint32_t size)
{
    if (!inside(area, offset, size)) {
        return -1;
    }
    memcpy(data, area->memory + offset, size);
    return 0;
}

/* How much of a write or an erase is done: half of it when the power fails in it. */
static uint32_t done_before_the_power_fails(uint32_t size)
{
    unit->changes++;
    return (unit->changes == unit->power_fails_at) ? size / 2u : size;
}

static void end_if_the_power_failed(void)
{
    if (unit->changes == unit->power_fails_at) {
        unit->reset_cause = RESET_POR;
        end_of_start(POWER_LOST);
    }
}

int flash_area_write(const struct flash_area *area, uint32_t offset, const void *data,
                     uint32_t size)
{
    if (!inside(area, offset, size)) {
        return -1;
    }
    memcpy(area->memory + offset, data, done_before_the_power_fails(size));
    end_if_the_power_failed();
    return 0;
}

int flash_area_erase(const struct flash_area *area, uint32_t offset, uint32_t size)
{
    if (!inside(area, offset, size)) {
        return -1;
    }
    memset(area->memory + offset, 0xFF, done_before_the_power_fails(size));
    end_if_the_power_failed();
    return 0;
}

int flash_area_get_sector(const struct flash_area *area, uint32_t offset,
                          struct flash_sector *sector)
{
    if (offset >= area->size) {
        return -1;
    }
    sector->offset = offset / SECTOR_SIZE * SECTOR_SIZE;
    sector->size = SECTOR_SIZE;
    return 0;
}

int flash_area_get_sectors(int id, uint32_t *count, struct flash_sector *sectors)
{
    (void)id;
    for (uint32_t i = 0; i < SLOT_SIZE / SECTOR_SIZE; i++) {
        sectors[i].offset = i * SECTOR_SIZE;
        sectors[i].size = SECTOR_SIZE;
    }
    *count = SLOT_SIZE / SECTOR_SIZE;
    return 0;
}

int flash_area_id_from_multi_image_slot(int image, int slot)
{
    (void)image;
    return slot + 1;
}

int flash_area_id_from_image_slot(int slot)
{
    return slot + 1;
}

/* ---- Images ---- */

/* Who signs the next images, in a build with signatures. */
static enum signer signer = THE_PRODUCT;

static size_t image_size; /* of the last image_of() */

static const uint8_t *image_of(uint8_t version, bool damaged)
{
    static uint8_t image[IMAGE_SIZE_MAX];
    struct image_header header = {
        .ih_magic = IMAGE_MAGIC,
        .ih_load_addr = LOAD_ADDRESS,
        .ih_hdr_size = HEADER_SIZE,
        .ih_img_size = PAYLOAD_SIZE,
        .ih_flags = IMAGE_F_RAM_LOAD,
        .ih_ver = {.iv_major = version},
    };
    struct image_tlv_info info = {.it_magic = IMAGE_TLV_INFO_MAGIC};
    uint8_t *sha = &image[SIGNED_SIZE + TLV_SIZE - HASH_SIZE];
    struct image_tlv entry = {.it_type = IMAGE_TLV_SHA256, .it_len = HASH_SIZE};
    bootutil_sha_context hash;

    memset(image, 0, HEADER_SIZE);
    memcpy(image, &header, sizeof(header));
    memset(image + HEADER_SIZE, version, PAYLOAD_SIZE);
    memcpy(image + SIGNED_SIZE + sizeof(info), &entry, sizeof(entry));
    bootutil_sha_init(&hash);
    bootutil_sha_update(&hash, image, SIGNED_SIZE);
    bootutil_sha_finish(&hash, sha);
    bootutil_sha_drop(&hash);
    image_size = SIGNED_SIZE + TLV_SIZE;
#ifdef CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256
    image_size += add_signature(&image[image_size], sha, signer);
#else
    (void)signer;
#endif
    info.it_tlv_tot = (uint16_t)(image_size - SIGNED_SIZE);
    memcpy(image + SIGNED_SIZE, &info, sizeof(info));
    if (damaged) {
        image[HEADER_SIZE + 1u] ^= 1u;
    }
    return image;
}

enum slot_mark { CONFIRMED, WAITS_FOR_ITS_TRIAL };

static void install(int slot, uint8_t version, bool damaged, enum slot_mark mark)
{
    const uint8_t *image = image_of(version, damaged);

    memset(unit->slots[slot], 0xFF, SLOT_SIZE);
    memcpy(unit->slots[slot], image, image_size);
    CHECK(boot_set_next(&areas[slot], false, mark == CONFIRMED) == 0);
}

/* ---- The client of the recovery port ---- */

/* Adds a request and returns its number. The payload is a CBOR map. */
static size_t request(uint8_t op, uint8_t group, uint8_t id, const uint8_t *payload, size_t size)
{
    struct message *message = &unit->requests[unit->request_count];
    const uint8_t header[8] = {op, 0, (uint8_t)(size >> 8), (uint8_t)size, 0, group, 0, id};

    CHECK(unit->request_count < MESSAGES - 1u);
    memcpy(message->data, header, sizeof(header));
    memcpy(&message->data[sizeof(header)], payload, size);
    message->size = sizeof(header) + size;
    return unit->request_count++;
}

static size_t list(void)
{
    const uint8_t empty_map = 0xA0;

    return request(OP_READ, GROUP_IMAGE, ID_STATE, &empty_map, 1);
}

static size_t reset(void)
{
    const uint8_t empty_map = 0xA0;

    return request(OP_WRITE, GROUP_OS, ID_RESET, &empty_map, 1);
}

/* Without a hash MCUboot marks the first slot and does not look at the image. */
static size_t confirm_without_a_hash(void)
{
    zcbor_state_t state[2];
    uint8_t payload[32];

    zcbor_new_encode_state(state, 2, payload, sizeof(payload), 0);
    CHECK(zcbor_map_start_encode(state, 1) && zcbor_tstr_put_lit(state, "confirm") &&
          zcbor_bool_put(state, true) && zcbor_map_end_encode(state, 1));
    return request(OP_WRITE, GROUP_IMAGE, ID_STATE, payload,
                   (size_t)(state->payload_mut - payload));
}

/* The hash that the image carries. MCUboot looks for it in the images that it accepts. */
static size_t confirm_by_the_hash(uint8_t version)
{
    const struct zcbor_string hash = {
        .value = image_of(version, false) + SIGNED_SIZE + TLV_SIZE - HASH_SIZE, .len = HASH_SIZE};
    zcbor_state_t state[2];
    uint8_t payload[64];

    zcbor_new_encode_state(state, 2, payload, sizeof(payload), 0);
    CHECK(zcbor_map_start_encode(state, 2) && zcbor_tstr_put_lit(state, "confirm") &&
          zcbor_bool_put(state, true) && zcbor_tstr_put_lit(state, "hash") &&
          zcbor_bstr_encode(state, &hash) && zcbor_map_end_encode(state, 2));
    return request(OP_WRITE, GROUP_IMAGE, ID_STATE, payload,
                   (size_t)(state->payload_mut - payload));
}

/* Returns the number of the last request of the upload. */
static size_t upload(uint32_t image_number, uint8_t version, bool damaged)
{
    const uint8_t *image = image_of(version, damaged);
    size_t last = 0;

    for (uint32_t offset = 0; offset < image_size; offset += CHUNK) {
        zcbor_state_t state[2];
        uint8_t payload[CHUNK + 64u];
        struct zcbor_string data = {.value = image + offset,
                                    .len = MIN(CHUNK, image_size - offset)};

        zcbor_new_encode_state(state, 2, payload, sizeof(payload), 0);
        CHECK(zcbor_map_start_encode(state, 4) && zcbor_tstr_put_lit(state, "image") &&
              zcbor_uint32_put(state, image_number) && zcbor_tstr_put_lit(state, "len") &&
              zcbor_uint32_put(state, (uint32_t)image_size) && zcbor_tstr_put_lit(state, "off") &&
              zcbor_uint32_put(state, offset) && zcbor_tstr_put_lit(state, "data") &&
              zcbor_bstr_encode(state, &data) && zcbor_map_end_encode(state, 4));
        last = request(OP_WRITE, GROUP_IMAGE, ID_UPLOAD, payload,
                       (size_t)(state->payload_mut - payload));
    }
    return last;
}

static const uint8_t *find(const struct message *message, const void *text, size_t size)
{
    for (size_t i = 0; i + size <= message->size; i++) {
        if (memcmp(&message->data[i], text, size) == 0) {
            return &message->data[i];
        }
    }
    return NULL;
}

/* The value of "rc" in an answer. The values of these tests are below 24. */
static int32_t rc_of(size_t number)
{
    const uint8_t *rc = find(&unit->answers[number], "\x62rc", 3);

    return ((rc != NULL) && (rc[3] < 24)) ? rc[3] : NO_REPLY;
}

/* MCUboot lists only the images that it accepts. */
static bool lists(size_t number, uint8_t version)
{
    char text[] = "\x65?.0.0";

    text[1] = (char)('0' + version);
    return find(&unit->answers[number], text, sizeof(text) - 1u) != NULL;
}

/* ---- Starts ---- */

static enum outcome start(void)
{
    int status = 0;
    pid_t child;

    unit->outcome = NOTHING;
    unit->version = 0;
    unit->sessions = 0;
    unit->next_request = 0;
    unit->changes = 0;
    memset(unit->answers, 0, sizeof(unit->answers));
    fflush(stdout);
    child = fork();
    if (child == 0) {
        /* Without hardening the panic of MCUboot is an endless loop. */
        alarm(5);
        mcuboot_main();
        exit(5);
    }
    if ((child < 0) || (waitpid(child, &status, 0) != child) || !WIFEXITED(status) ||
        (WEXITSTATUS(status) != 0)) {
        printf("the start ended with status 0x%x\n", (unsigned int)status);
        failures++;
    }
    unit->request_count = 0;
    unit->power_fails_at = 0;
    return unit->outcome;
}

static void power_on(void)
{
    unit->reset_cause = RESET_POR;
}

/* A unit without a working image, up to the restart that precedes serial recovery. */
static void first_failure(void)
{
    power_on();
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 0);
}

/* ---- Scenarios ---- */

static void a_good_image_starts(void)
{
    const uint32_t before = unit->time_ms;

    install(0, 1, false, CONFIRMED);
    power_on();
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 1);
    CHECK(unit->time_ms == before);
    unit->reset_cause = RESET_SOFTWARE;
    CHECK(start() == IMAGE_STARTED);
}

static void the_first_failure_restarts_after_a_second(void)
{
    const uint32_t before = unit->time_ms;

    power_on();
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 0);
    CHECK(unit->time_ms - before == 1000u);
    /* The next start finds the image after all. */
    install(0, 1, false, CONFIRMED);
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->sessions == 0);
}

static void the_next_failure_opens_a_session_with_a_limit(void)
{
    first_failure();
    /* A silent client: each session ends, and the unit tries the images again. */
    for (int i = 0; i < 3; i++) {
        CHECK(start() == RESTARTED);
        CHECK(unit->sessions == 1);
        CHECK(unit->time_ms - unit->session_opened_ms >= SESSION_LIMIT_MS);
        CHECK(unit->time_ms - unit->session_opened_ms < SESSION_LIMIT_MS + 5000u);
        CHECK(unit->boot_mode == 0);
    }
    install(0, 1, false, CONFIRMED);
    CHECK(start() == IMAGE_STARTED);
}

static void a_session_installs_a_good_image(void)
{
    size_t before;
    size_t uploaded;
    size_t after;
    size_t confirmed;

    /* MCUboot copies the damaged image to the RAM before it refuses it. */
    install(0, 1, true, CONFIRMED);
    first_failure();
    before = list();
    uploaded = upload(0, 2, false);
    after = list();
    confirmed = confirm_without_a_hash();
    reset();
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 1);
    CHECK(!lists(before, 1));
    CHECK(rc_of(uploaded) == 0);
    CHECK(lists(after, 2));
    CHECK(lists(confirmed, 2));
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 2);
}

static void a_session_does_not_make_a_damaged_image_start(void)
{
    size_t after;

    install(0, 1, true, CONFIRMED);
    first_failure();
    upload(0, 2, true);
    after = list();
    confirm_without_a_hash();
    reset();
    CHECK(start() == RESTARTED);
    CHECK(!lists(after, 2));
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 1);
}

static void a_request_opens_a_session_and_keeps_the_trial(void)
{
    static uint8_t before[2][SLOT_SIZE];
    size_t listed;

    install(0, 1, false, CONFIRMED);
    install(1, 2, false, WAITS_FOR_ITS_TRIAL);
    memcpy(before, unit->slots, sizeof(before));
    unit->boot_mode = BOOT_MODE_TYPE_BOOTLOADER;
    unit->reset_cause = RESET_SOFTWARE;
    listed = list();
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 1);
    CHECK(lists(listed, 1));
    CHECK(lists(listed, 2));
    CHECK(memcmp(before, unit->slots, sizeof(before)) == 0);
    /* The request holds for one session. */
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->sessions == 0);
    CHECK(unit->version == 2);
}

static void an_unreadable_request_is_no_request(void)
{
    install(0, 1, false, CONFIRMED);
    unit->boot_mode = -EIO;
    unit->reset_cause = RESET_SOFTWARE;
    CHECK(start() == IMAGE_STARTED);
    unit->boot_mode = 0x5A;
    CHECK(start() == IMAGE_STARTED);
}

static void a_boot_mode_that_cannot_be_set_opens_a_session_without_a_limit(void)
{
    size_t uploaded;
    size_t after;

    install(0, 1, true, CONFIRMED);
    unit->boot_mode_is_read_only = true;
    first_failure();
    uploaded = upload(0, 2, false);
    after = list();
    CHECK(start() == WAITS_FOR_EVER);
    CHECK(unit->sessions == 1);
    CHECK(rc_of(uploaded) == 0);
    CHECK(lists(after, 2));
}

/* A unit that cannot tell its restarts apart must not restart for ever. */
static void an_unknown_reset_cause_opens_a_session_at_once(void)
{
    power_on();
    unit->cause_error = -ENOSYS;
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 1);

    power_on();
    unit->cause_error = 0;
    unit->supported_causes = RESET_POR | RESET_WATCHDOG;
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 1);
}

static void an_image_number_that_is_too_high_is_refused(void)
{
    static const uint32_t numbers[] = {1, 2, 0x7FFFFFFF, 0xFFFFFFFE};
    static uint8_t before[2][SLOT_SIZE];

    install(0, 1, false, CONFIRMED);
    install(1, 2, false, CONFIRMED);
    memcpy(before, unit->slots, sizeof(before));
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        size_t last;

        unit->boot_mode = BOOT_MODE_TYPE_BOOTLOADER;
        last = upload(numbers[i], 3, false);
        CHECK(start() == RESTARTED);
        CHECK(unit->sessions == 1);
        for (size_t number = 0; number <= last; number++) {
            CHECK(rc_of(number) == RC_NO_ENTRY);
        }
        CHECK(memcmp(before, unit->slots, sizeof(before)) == 0);
    }
}

/* With a request MCUboot changes nothing in the slots before the first command. */
static void request_a_session(void)
{
    unit->boot_mode = BOOT_MODE_TYPE_BOOTLOADER;
    unit->reset_cause = RESET_SOFTWARE;
}

static void a_damaged_image_cannot_be_confirmed_by_its_hash(void)
{
    size_t uploaded;
    size_t confirmed;

    install(0, 1, false, CONFIRMED);
    request_a_session();
    uploaded = upload(0, 2, true);
    confirmed = confirm_by_the_hash(2);
    reset();
    CHECK(start() == RESTARTED);
    CHECK(rc_of(uploaded) == 0);
    CHECK(rc_of(confirmed) == RC_NO_ENTRY);
    power_on();
    CHECK(start() == RESTARTED);

    /* The same commands with the image as it should be */
    request_a_session();
    upload(0, 2, false);
    confirmed = confirm_by_the_hash(2);
    reset();
    CHECK(start() == RESTARTED);
    CHECK(lists(confirmed, 2));
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 2);
}

/* The hash of these images is right. Only the signature shows that they are not the product's. */
static void an_image_that_the_product_did_not_sign_is_refused(void)
{
    static const enum signer strangers[] = {A_STRANGER, A_STRANGER_AS_THE_PRODUCT};

    for (size_t i = 0; i < sizeof(strangers) / sizeof(strangers[0]); i++) {
        size_t uploaded;
        size_t listed;
        size_t by_hash;

        install(0, 1, false, CONFIRMED);
        request_a_session();
        signer = strangers[i];
        uploaded = upload(0, 2, false);
        listed = list();
        by_hash = confirm_by_the_hash(2);
        confirm_without_a_hash();
        reset();
        signer = THE_PRODUCT;
        CHECK(start() == RESTARTED);
        CHECK(rc_of(uploaded) == 0);
        CHECK(!lists(listed, 2));
        CHECK(rc_of(by_hash) == RC_NO_ENTRY);
        power_on();
        CHECK(start() == RESTARTED);
    }
}

/* Without MCUboot's own counter check nothing in a session refuses an older image. */
static void an_older_image_is_accepted(void)
{
    install(0, 3, false, CONFIRMED);
    request_a_session();
    upload(0, 2, false);
    confirm_by_the_hash(2);
    reset();
    CHECK(start() == RESTARTED);
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 2);
}

/*
 * Uploads version 3 over the confirmed version 1. The power fails in the write or erase with the
 * number power_fails_at, or the client falls silent after some requests. 0 means that it does not
 * happen. Returns whether the power failed.
 */
static bool cut_upload(bool second_slot_is_empty, unsigned int power_fails_at, size_t requests)
{
    static uint8_t before[SLOT_SIZE];
    enum outcome outcome;

    install(0, 1, false, CONFIRMED);
    if (second_slot_is_empty) {
        memset(unit->slots[1], 0xFF, SLOT_SIZE);
    } else {
        install(1, 2, false, CONFIRMED);
    }
    memcpy(before, unit->slots[1], sizeof(before));
    request_a_session();
    upload(0, 3, false);
    if (requests != 0u) {
        unit->request_count = requests;
    }
    unit->power_fails_at = power_fails_at;
    outcome = start();
    CHECK((outcome == POWER_LOST) || (outcome == RESTARTED));
    CHECK(unit->sessions == 1);
    CHECK(memcmp(before, unit->slots[1], sizeof(before)) == 0);
    return outcome == POWER_LOST;
}

static size_t requests_of_an_upload(void)
{
    image_of(3, false);
    return (image_size + CHUNK - 1u) / CHUNK;
}

static void check_the_other_slot_starts(void)
{
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 2);
}

static void a_cut_upload_leaves_the_other_slot_to_start(void)
{
    unsigned int cut = 1;

    /* The last round has no cut. Its image is complete, but nobody confirmed it. */
    while (cut_upload(false, cut, 0)) {
        check_the_other_slot_starts();
        cut++;
    }
    check_the_other_slot_starts();
    CHECK(cut > requests_of_an_upload());
    for (size_t requests = 1; requests < requests_of_an_upload(); requests++) {
        CHECK(!cut_upload(false, 0, requests));
        check_the_other_slot_starts();
    }
}

static void check_the_upload_can_be_repeated(void)
{
    if (start() == IMAGE_STARTED) {
        /* The cut came before the upload changed a byte of the old image. */
        CHECK(unit->version == 1);
        request_a_session();
    } else {
        CHECK(unit->outcome == RESTARTED);
    }
    upload(0, 3, false);
    confirm_by_the_hash(3);
    reset();
    CHECK(start() == RESTARTED);
    CHECK(unit->sessions == 1);
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 3);
}

static void a_cut_upload_without_another_image_can_be_repeated(void)
{
    unsigned int cut = 1;

    while (cut_upload(true, cut, 0)) {
        check_the_upload_can_be_repeated();
        cut++;
    }
    CHECK(cut > requests_of_an_upload());
    for (size_t requests = 1; requests < requests_of_an_upload(); requests++) {
        CHECK(!cut_upload(true, 0, requests));
        check_the_upload_can_be_repeated();
    }
}

/* CONFIG_BOOT_SERIAL_WAIT_FOR_DFU: a session can follow a successful boot_go(). */
static void a_window_after_a_good_start_judges_the_slot(void)
{
    size_t damaged;
    size_t good;

    install(0, 1, false, CONFIRMED);
    power_on();
    CHECK(start() == IMAGE_STARTED);
    CHECK(unit->version == 1);

    upload(0, 2, true);
    damaged = list();
    reset();
    CHECK(start() == RESTARTED);
    CHECK(!lists(damaged, 1));
    CHECK(!lists(damaged, 2));

    install(0, 1, false, CONFIRMED);
    upload(0, 3, false);
    good = list();
    reset();
    CHECK(start() == RESTARTED);
    CHECK(lists(good, 3));
}

static void without_recovery_the_unit_restarts_every_10_seconds(void)
{
    power_on();
    for (int i = 0; i < 5; i++) {
        const uint32_t before = unit->time_ms;

        CHECK(start() == RESTARTED);
        CHECK(unit->time_ms - before == 10000u);
        CHECK(unit->sessions == 0);
    }
    install(0, 1, false, CONFIRMED);
    CHECK(start() == IMAGE_STARTED);
}

int main(int argc, char **argv)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } scenarios[] = {
#define SCENARIO(name) {#name, name}
        SCENARIO(a_good_image_starts),
        SCENARIO(the_first_failure_restarts_after_a_second),
        SCENARIO(the_next_failure_opens_a_session_with_a_limit),
        SCENARIO(a_session_installs_a_good_image),
        SCENARIO(a_session_does_not_make_a_damaged_image_start),
        SCENARIO(a_request_opens_a_session_and_keeps_the_trial),
        SCENARIO(an_unreadable_request_is_no_request),
        SCENARIO(a_boot_mode_that_cannot_be_set_opens_a_session_without_a_limit),
        SCENARIO(an_unknown_reset_cause_opens_a_session_at_once),
        SCENARIO(an_image_number_that_is_too_high_is_refused),
        SCENARIO(a_damaged_image_cannot_be_confirmed_by_its_hash),
        SCENARIO(an_image_that_the_product_did_not_sign_is_refused),
        SCENARIO(an_older_image_is_accepted),
        SCENARIO(a_cut_upload_leaves_the_other_slot_to_start),
        SCENARIO(a_cut_upload_without_another_image_can_be_repeated),
        SCENARIO(a_window_after_a_good_start_judges_the_slot),
        SCENARIO(without_recovery_the_unit_restarts_every_10_seconds),
    };

    unit = mmap(NULL, sizeof(*unit), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (unit == MAP_FAILED) {
        return 2;
    }
    memset(unit->slots, 0xFF, sizeof(unit->slots));
    unit->supported_causes = RESET_POR | RESET_SOFTWARE | RESET_WATCHDOG;
    areas[0].memory = unit->slots[0];
    areas[1].memory = unit->slots[1];
#ifdef CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256
    make_keys();
#endif
    for (size_t i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
        if ((argc == 2) && (strcmp(argv[1], scenarios[i].name) == 0)) {
            scenarios[i].run();
            return (failures == 0) ? 0 : 1;
        }
    }
    printf("unknown scenario\n");
    return 2;
}
