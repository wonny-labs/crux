/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent on native_sim over the real providers and MCUboot's bootutil library: a test
 * boot that is confirmed, a test boot that reverts, refused images that leave the staging slot
 * untouched, the record provider's store contract with a cut at every byte (row U2), and power
 * cuts across a whole attempt with the recovery that follows (row U5). With
 * CONFIG_CRUX_UPDATE_AGENT_COUNTER, the security counter check (G8) over the flash provider's read
 * of the running image and a fake counter store (counter_store.c). Between two boots the hand
 * model of the bootloader runs (model.c). The emmc configuration runs the same cases with the slots
 * on the eMMC model (write block 512) instead of the flash simulator, except the power cuts, and
 * adds a geometry case. The record_flash configuration runs the default cases with the record-slot
 * provider (CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH) in place of NVS. The emmc_counter_store
 * configuration keeps the slots, the counter store (its flash-area provider in place of the fake),
 * the attempt record and a data partition with a file system and settings on the eMMC model, and
 * adds the cases that erase the settings, format or erase the data partition and check the
 * counter store. The all_options configuration adds the provisioned-product option, whose empty or
 * damaged store refuses every update, and an image that imgtool signed at build time.
 * Every configuration also runs the change of the image signing key: a release signed by the
 * standby key, the refusal of the retired key after it, and the return to the old image without a
 * confirm.
 * Software evidence only (ADR-0005).
 */
#include "image_state_port.h"
#include "suite.h"
#include "update_agent_port.h"
#include "update_agent_record_codec.h"
#include "update_agent_zephyr.h"
#include "version_vectors.h"

#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH)
#include "emmc_sim.h"
#endif

#include <bootutil/bootutil_public.h>
#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
#include <crux/update_agent_service.h>
#endif
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/nvs.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

const crux_update_config_t suite_config = {SUITE_HEADER_SIZE, SUITE_LOAD_ADDRESS};

static uint8_t running_image[SUITE_IMAGE_MAX];
static size_t running_size;
static uint8_t candidate[SUITE_IMAGE_MAX];
static size_t candidate_size;
static uint8_t other[SUITE_IMAGE_MAX];

static void restart(void)
{
    crux_image_core_reset();
    crux_update_core_reset();
    crux_update_zephyr_record_reset();
    zassert_equal(crux_update_start(&suite_config), CRUX_UPDATE_OK, "start failed");
}

/* A reset: the bootloader model, then the agent starts again. */
static void reboot(void)
{
    model_boot();
    restart();
}

static crux_update_status_t status(void)
{
    crux_update_status_t s;
    zassert_equal(crux_update_status_get(&s), CRUX_UPDATE_OK, "status failed");
    return s;
}

static crux_image_boot_record_t boot_record(void)
{
    crux_image_boot_record_t record;
    zassert_equal(crux_image_boot_record_get(&record), CRUX_IMAGE_OK, "no boot record");
    return record;
}

static struct boot_swap_state trailer(crux_image_slot_t slot)
{
    const uint8_t id = slot == 0 ? PARTITION_ID(slot0_partition) : PARTITION_ID(slot1_partition);
    struct boot_swap_state state;
    zassert_ok(boot_read_swap_state_by_id(id, &state), "trailer read failed");
    return state;
}

static crux_update_result_t begin(const uint8_t *data, size_t size)
{
    crux_update_memory_source_t memory;
    crux_update_source_t source = crux_update_source_memory(&memory, data, size);
    return crux_update_begin(&source);
}

static bool record_get(crux_image_attempt_t *attempt)
{
    bool present = false;
    crux_update_zephyr_record_reset();
    zassert_true(crux_update_port_record_load(&present, attempt), "record unreadable");
    return present;
}

#if !SUITE_RECORD_ON_EMMC /* only the record cut case compares records */
static bool attempts_equal(const crux_image_attempt_t *a, const crux_image_attempt_t *b)
{
    return a->slot == b->slot && a->requested == b->requested &&
           crux_image_version_compare(&a->version, &b->version) == 0 &&
           a->version.build == b->version.build;
}
#endif

/* Slot 0 holds a confirmed 1.0.0 image and runs; slot 1 and the record partition are erased. */
static void fresh(void *fixture)
{
    (void)fixture;
    flash_cut_disarm();
    model_erase_all();
    model_install_confirmed(0, running_image, running_size);
    composition_set_running_slot(true, 0);
    composition_set_standby(COMPOSITION_STANDBY_PRESENT);
    composition_set_key_change(false, 0);
#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
    counter_store_set(COUNTER_STORE_OK, 1u); /* the running image's counter, provisioned */
#endif
    restart();
    zassert_equal(status().state, CRUX_UPDATE_STATE_IDLE, "not IDLE after a fresh start");
}

static void *suite_setup(void)
{
    composition_init();
    flash_cut_init();
    image_keys_init();
    running_size = image_build(running_image, sizeof(running_image), 1, 0, 0, false);
    candidate_size = image_build(candidate, sizeof(candidate), 1, 1, 0, false);
    return NULL;
}

ZTEST_SUITE(update_agent_native, NULL, suite_setup, fresh, NULL, NULL);

/* A full update over the real bootutil: test boot, confirm, acknowledge (PC10, TR14, TR15). */
ZTEST(update_agent_native, test_request_then_confirm)
{
    size_t reports = composition_progress_calls();
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "begin failed");
    zassert_equal(status().state, CRUX_UPDATE_STATE_WAITING_RESET, "not WAITING_RESET");
    zassert_true(composition_progress_calls() > reports, "no progress report");

    struct boot_swap_state requested = trailer(1);
    zassert_equal(requested.magic, BOOT_MAGIC_GOOD, "no request magic");
    /* The revert variant of boot_set_next writes no swap information (CMakeLists.txt). */
    zassert_equal(requested.swap_type, BOOT_SWAP_TYPE_NONE, "the request wrote swap information");
    zassert_equal(requested.copy_done, BOOT_FLAG_UNSET, "the request wrote copy_done");
    zassert_equal(requested.image_ok, BOOT_FLAG_UNSET, "the request confirmed the image");
    /* The provider's second request step accepts what the variant wrote. The agent alone cannot
     * show this: on a refused request it reads the slot back as PENDING_TEST and goes on. */
    zassert_equal(crux_image_port_write_swap_info_test(1), CRUX_IMAGE_OK,
                  "the provider refuses its own request");
    crux_image_attempt_t attempt;
    zassert_true(record_get(&attempt) && attempt.requested && attempt.slot == 1, "no record");

    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "not TESTING after the reset");
    zassert_equal(status().outcome, CRUX_IMAGE_OUTCOME_TESTING, "outcome not TESTING");
    zassert_equal(boot_record().running_slot, 1, "slot 1 does not run");

    zassert_equal(crux_update_confirm(), CRUX_UPDATE_OK, "confirm failed");
    zassert_equal(status().state, CRUX_UPDATE_STATE_OUTCOME, "not OUTCOME after confirm");
    zassert_equal(status().outcome, CRUX_IMAGE_OUTCOME_CONFIRMED, "not CONFIRMED");
    zassert_equal(trailer(1).image_ok, BOOT_FLAG_SET, "image_ok not written");
    zassert_equal(trailer(0).image_ok, BOOT_FLAG_SET, "the old image changed");

    reboot();
    zassert_equal(boot_record().running_slot, 1, "the confirmed image does not run");
    zassert_true(boot_record().running_confirmed, "the running image is not confirmed");
    zassert_equal(status().outcome, CRUX_IMAGE_OUTCOME_CONFIRMED, "outcome lost at reset");
    zassert_equal(crux_update_acknowledge(), CRUX_UPDATE_OK, "acknowledge failed");
    zassert_false(record_get(&attempt), "record not cleared");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_IDLE, "not IDLE after acknowledge");
}

/* The check of the previous image over the flash and the PSA Crypto providers. */
ZTEST(update_agent_native, test_previous_image_is_verified)
{
    zassert_equal(crux_update_previous_verify(), CRUX_UPDATE_ERR_STATE, "accepted in IDLE");
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "begin failed");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "not TESTING after the reset");

    const uint32_t digest = model_slot_digest(0);
    size_t reports = composition_progress_calls();
    zassert_equal(crux_update_previous_verify(), CRUX_UPDATE_OK, "the old image was refused");
    zassert_true(composition_progress_calls() > reports + 1u, "no report during the read");
    zassert_equal(model_slot_digest(0), digest, "the check changed the slot");

    memcpy(other, running_image, running_size);
    other[SUITE_HEADER_SIZE] ^= 0x01u;
    model_install_confirmed(0, other, running_size);
    zassert_equal(crux_update_previous_verify(), CRUX_UPDATE_ERR_VERIFY, "a changed body byte");

    /* The key-hash entry follows the metadata header and the SHA-256 entry. Byte 10 of the image
     * header holds the size of the protected area. */
    memcpy(other, running_image, running_size);
    const size_t key_hash = SUITE_HEADER_SIZE + SUITE_BODY_SIZE + other[10] + 4u + 36u;
    zassert_equal(other[key_hash], 0x01u, "not the key-hash entry");
    other[key_hash + 4u] ^= 0x01u;
    model_install_confirmed(0, other, running_size);
    zassert_equal(crux_update_previous_verify(), CRUX_UPDATE_ERR_VERIFY, "a changed key hash");

    /* An image of the standby key carries the hash of that key. */
    const size_t size = image_build_signed(other, sizeof(other), 1, 0, 0, IMAGE_SIGNER_STANDBY,
                                           IS_ENABLED(CONFIG_CRUX_UPDATE_AGENT_COUNTER), 1u);
    model_install_confirmed(0, other, size);
    zassert_equal(crux_update_previous_verify(), CRUX_UPDATE_OK, "the standby key's image");
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "the check ended the trial");
    zassert_equal(crux_update_confirm(), CRUX_UPDATE_OK, "confirm failed");
}

/* A test boot that is not confirmed reverts at the next reset (PC13, case 7). */
ZTEST(update_agent_native, test_request_then_revert)
{
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "begin failed");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "not TESTING");
    reboot(); /* no confirm */
    zassert_equal(boot_record().running_slot, 0, "the old image does not run");
    zassert_true(boot_record().running_confirmed, "the old image is not confirmed");
    zassert_equal(status().state, CRUX_UPDATE_STATE_OUTCOME, "not OUTCOME");
    zassert_equal(status().outcome, CRUX_IMAGE_OUTCOME_REVERTED, "not REVERTED");
    zassert_true(model_slot_blank(1), "the reverted image was not erased");

    /* The next attempt starts from OUTCOME. */
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "retry failed");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "retry not TESTING");
}

/*
 * Case V2: the contract's version rule agrees with the hand model of MCUboot's
 * boot_compare_version() (model.c, the rule by which the model picks the slot to boot) for the
 * vectors of case V1, in both orders, after the versions pass through bootutil's struct
 * image_version.
 */
ZTEST(update_agent_native, test_version_rule_matches_the_bootloader_model)
{
    for (size_t i = 0; i < VERSION_VECTOR_COUNT; i++) {
        const version_vector_t *v = &version_vectors[i];
        int rule = crux_image_version_compare(&v->a, &v->b);
        zassert_equal(rule, v->expected, "%s: rule %d", v->name, rule);
        zassert_equal(model_version_compare(&v->a, &v->b), rule, "%s: model differs", v->name);
        zassert_equal(model_version_compare(&v->b, &v->a), -rule, "%s: reversed", v->name);
    }
}

static void expect_refusal(const uint8_t *data, size_t size, crux_update_result_t expected)
{
    zassert_equal(begin(data, size), expected, "unexpected result");
    zassert_equal(status().state, CRUX_UPDATE_STATE_IDLE, "state changed by a refusal");
    zassert_true(model_slot_blank(1), "a refusal wrote the staging slot");
    crux_image_attempt_t attempt;
    zassert_false(record_get(&attempt), "a refusal wrote the record");
}

/*
 * Refusals before the first erase or write (G5, G6, G7): the staging slot stays untouched. A key
 * other than the active and standby keys is refused; so is the standby key when the composition
 * has none, and every image when its standby key is of the wrong size or not a valid point (fail
 * closed). Last, the positive control: an image signed by the standby key is accepted and boots
 * on trial.
 */
ZTEST(update_agent_native, test_refusals_leave_the_slot_untouched)
{
    size_t size = image_build(other, sizeof(other), 1, 0, 0, false);
    expect_refusal(other, size, CRUX_UPDATE_ERR_NOT_NEWER);
    size = image_build(other, sizeof(other), 0, 9, 9, false);
    expect_refusal(other, size, CRUX_UPDATE_ERR_NOT_NEWER);
    size = image_build(other, sizeof(other), 1, 1, 0, true);
    expect_refusal(other, size, CRUX_UPDATE_ERR_SIGNATURE);
    memcpy(other, candidate, candidate_size);
    other[SUITE_HEADER_SIZE + 10u] ^= 0x01u;
    expect_refusal(other, candidate_size, CRUX_UPDATE_ERR_HASH);
    expect_refusal(candidate, candidate_size - 1u, CRUX_UPDATE_ERR_LENGTH);

    const bool counter_entry = IS_ENABLED(CONFIG_CRUX_UPDATE_AGENT_COUNTER);
    size =
        image_build_signed(other, sizeof(other), 1, 1, 0, IMAGE_SIGNER_STANDBY, counter_entry, 1u);
    composition_set_standby(COMPOSITION_STANDBY_ABSENT);
    expect_refusal(other, size, CRUX_UPDATE_ERR_SIGNATURE);
    composition_set_standby(COMPOSITION_STANDBY_BROKEN);
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_SIGNATURE);
    expect_refusal(other, size, CRUX_UPDATE_ERR_SIGNATURE);
    composition_set_standby(COMPOSITION_STANDBY_INVALID);
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_SIGNATURE);

    composition_set_standby(COMPOSITION_STANDBY_PRESENT);
    zassert_equal(begin(other, size), CRUX_UPDATE_OK, "an image signed by the standby key failed");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "standby-signed image not TESTING");
    zassert_equal(boot_record().running_slot, 1, "the standby-signed image does not run");
}

/*
 * The change of the image signing key (docs/update-agent-contract.md, "Moving to the standby key"):
 * the release that makes the change is signed by the standby key, and while it runs the composition
 * trusts that key alone. Where the counter check is on, its security counter is above the old
 * image's (1), and the counter of the images offered after it is higher again, so a stored minimum
 * raised from a refused image would show.
 */
#define KEY_CHANGE_COUNTER 2u
#define NEXT_COUNTER 3u

static size_t build_with_counter(uint8_t *out, uint8_t minor, image_signer_t signer,
                                 uint32_t counter)
{
    return image_build_signed(out, SUITE_IMAGE_MAX, 1, minor, 0, signer,
                              IS_ENABLED(CONFIG_CRUX_UPDATE_AGENT_COUNTER), counter);
}

static void expect_stored_counter(uint32_t expected)
{
#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
    uint32_t value = 0;
    zassert_equal(counter_store_get(&value), COUNTER_STORE_OK, "no stored minimum");
    zassert_equal(value, expected, "stored minimum %u, expected %u", value, expected);
#else
    ARG_UNUSED(expected);
#endif
}

/* Stages release 1.1.0, signed by the standby key, in slot 1 and resets into its trial. */
static void start_key_change(void)
{
    size_t size = build_with_counter(other, 1, IMAGE_SIGNER_STANDBY, KEY_CHANGE_COUNTER);
    composition_set_key_change(true, 1);
    zassert_equal(begin(other, size), CRUX_UPDATE_OK, "the release that changes the key failed");
    zassert_equal(status().state, CRUX_UPDATE_STATE_WAITING_RESET, "not WAITING_RESET");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "not TESTING after the reset");
    zassert_equal(boot_record().running_slot, 1, "the new release does not run");
    zassert_false(boot_record().running_confirmed, "confirmed without a confirm");
    expect_stored_counter(1u);
}

/* Confirms the release on trial, resets again and acknowledges the outcome. */
static void finish_key_change(void)
{
    zassert_equal(crux_update_confirm(), CRUX_UPDATE_OK, "confirm failed");
    /* With the counter check on, the raise needs the running image to verify, here with the changed
     * key set. With the check off, this checks nothing. */
    expect_stored_counter(KEY_CHANGE_COUNTER);
    reboot();
    zassert_equal(boot_record().running_slot, 1, "the confirmed release does not run");
    zassert_true(boot_record().running_confirmed, "the running release is not confirmed");
    zassert_equal(boot_record().running_version.minor, 1, "another image runs");
    zassert_equal(status().outcome, CRUX_IMAGE_OUTCOME_CONFIRMED, "not CONFIRMED");
    zassert_equal(crux_update_acknowledge(), CRUX_UPDATE_OK, "acknowledge failed");
    zassert_equal(status().state, CRUX_UPDATE_STATE_IDLE, "not IDLE after acknowledge");
}

/*
 * After the change an image signed by the retired key is refused for its signature, and neither
 * slot changes: slot 0 still holds the old image, so an erase would show as well as a write. Then
 * the positive control: the same version and counter, signed by the new active key, is staged.
 */
static void expect_retired_key_refused(void)
{
    const uint32_t staging = model_slot_digest(0);
    const uint32_t running = model_slot_digest(1);
    zassert_false(model_slot_blank(0), "no old image that an erase would remove");

    size_t size = build_with_counter(other, 2, IMAGE_SIGNER_ACTIVE, NEXT_COUNTER);
    zassert_equal(begin(other, size), CRUX_UPDATE_ERR_SIGNATURE, "the retired key's image");
    zassert_equal(status().state, CRUX_UPDATE_STATE_IDLE, "state changed by a refusal");
    zassert_equal(model_slot_digest(0), staging, "a refusal changed the staging slot");
    zassert_equal(model_slot_digest(1), running, "a refusal changed the running slot");
    crux_image_attempt_t attempt;
    zassert_false(record_get(&attempt), "a refusal wrote the record");
    expect_stored_counter(KEY_CHANGE_COUNTER);

    size = build_with_counter(other, 2, IMAGE_SIGNER_STANDBY, NEXT_COUNTER);
    zassert_equal(begin(other, size), CRUX_UPDATE_OK, "the new active key's image was refused");
    zassert_equal(status().state, CRUX_UPDATE_STATE_WAITING_RESET, "not WAITING_RESET");
    zassert_not_equal(model_slot_digest(0), staging, "nothing was staged");
}

/*
 * A release signed by the standby key is staged, starts on trial and is confirmed. The control:
 * a release with the same content is refused for its signature by a composition that has no standby
 * key.
 */
ZTEST(update_agent_native, test_key_change_release_is_confirmed)
{
    size_t size = build_with_counter(other, 1, IMAGE_SIGNER_STANDBY, KEY_CHANGE_COUNTER);
    composition_set_standby(COMPOSITION_STANDBY_ABSENT);
    expect_refusal(other, size, CRUX_UPDATE_ERR_SIGNATURE);
    composition_set_standby(COMPOSITION_STANDBY_PRESENT);

    start_key_change();
    /* The release trusts the new key only, so it cannot vouch for the old image. */
    zassert_equal(crux_update_previous_verify(), CRUX_UPDATE_ERR_VERIFY, "the retired key");
    finish_key_change();
}

/*
 * Once the standby key is the active key, the retired key is refused. The control before the
 * change: an image of the same version, counter and signer as the one refused later is accepted
 * while both keys are trusted.
 */
ZTEST(update_agent_native, test_retired_key_is_refused_after_the_key_change)
{
    size_t size = build_with_counter(other, 2, IMAGE_SIGNER_ACTIVE, NEXT_COUNTER);
    zassert_equal(begin(other, size), CRUX_UPDATE_OK, "refused before the change");

    fresh(NULL);
    start_key_change();
    finish_key_change();
    expect_retired_key_refused();
}

/*
 * A reset during the trial, before the confirm: the old image comes back with both keys trusted,
 * so an image signed by either key is accepted, and a second attempt completes the change.
 */
ZTEST(update_agent_native, test_key_change_without_confirm_brings_the_old_image_back)
{
    /* The first pass tries the old active key after the revert, the second repeats the change. */
    for (int pass = 0; pass < 2; pass++) {
        fresh(NULL);
        const uint32_t old_image = model_slot_digest(0);
        start_key_change();
        reboot(); /* no confirm */
        zassert_equal(boot_record().running_slot, 0, "the old image does not run");
        zassert_true(boot_record().running_confirmed, "the old image is not confirmed");
        zassert_equal(status().outcome, CRUX_IMAGE_OUTCOME_REVERTED, "not REVERTED");
        zassert_equal(model_slot_digest(0), old_image, "the old image changed");
        zassert_true(model_slot_blank(1), "the reverted release was not erased");
        expect_stored_counter(1u);
        if (pass == 0) {
            zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK,
                          "the old image no longer trusts its active key");
        }
    }
    start_key_change();
    finish_key_change();
    expect_retired_key_refused();
}

/*
 * The cut freezes only the flash simulator (flash_cut.c). With the record on the eMMC model it
 * would never fire, so the emmc_counter_store configuration leaves this case out; the Host suite
 * UpdateAgent.attempt_store cuts every write and erase of the record slots.
 */
#if !SUITE_RECORD_ON_EMMC
/*
 * Row U2 on the record provider (NVS, or record slots in the record_flash configuration): after a
 * cut at any byte of a store or a clear, the previous or the new record.
 */
ZTEST(update_agent_native, test_record_cut_at_every_byte)
{
    const crux_image_attempt_t first = {1, {1, 1, 0, 7}, false};
    const crux_image_attempt_t second = {1, {1, 1, 0, 7}, true};

    zassert_true(crux_update_port_record_store(&first), "first store failed");
    flash_cut_arm(UINT32_MAX);
    zassert_true(crux_update_port_record_store(&second), "second store failed");
    const uint32_t store_ops = flash_cut_operations();
    flash_cut_disarm();
    zassert_true(store_ops > 0, "the store wrote nothing");

    for (uint32_t n = 0; n <= store_ops; n++) {
        model_erase_all();
        crux_update_zephyr_record_reset();
        zassert_true(crux_update_port_record_store(&first), "first store failed");
        flash_cut_arm(n);
        (void)crux_update_port_record_store(&second);
        flash_cut_disarm();
        crux_image_attempt_t loaded;
        zassert_true(record_get(&loaded), "no record after a cut at %u", n);
        zassert_true(attempts_equal(&loaded, &first) || attempts_equal(&loaded, &second),
                     "a mixture after a cut at %u", n);
        if (n == store_ops) {
            zassert_true(attempts_equal(&loaded, &second), "the whole store did not land");
        }
    }

    model_erase_all();
    crux_update_zephyr_record_reset();
    zassert_true(crux_update_port_record_store(&first), "store failed");
    flash_cut_arm(UINT32_MAX);
    zassert_true(crux_update_port_record_clear(), "clear failed");
    const uint32_t clear_ops = flash_cut_operations();
    flash_cut_disarm();
    for (uint32_t n = 0; n <= clear_ops; n++) {
        model_erase_all();
        crux_update_zephyr_record_reset();
        zassert_true(crux_update_port_record_store(&first), "store failed");
        flash_cut_arm(n);
        (void)crux_update_port_record_clear();
        flash_cut_disarm();
        crux_image_attempt_t loaded;
        bool present = record_get(&loaded);
        zassert_true(!present || attempts_equal(&loaded, &first), "damaged at clear cut %u", n);
        if (n == clear_ops) {
            zassert_false(present, "the whole clear did not land");
        }
    }
}
#endif /* !SUITE_RECORD_ON_EMMC */

#if defined(CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH)
/*
 * The configurations with record slots: writes raw bytes at the start of the erased record
 * partition, the first record slot of copy 0, padded with zero bytes to the write block (512 on
 * the eMMC model). They do not decode as a record slot, so that slot reads as damaged beside
 * erased slots, which the record-slot provider reports as unreadable.
 */
static void record_write_raw(const uint8_t *bytes, size_t length)
{
    static uint8_t block[512];
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(PARTITION_ID(crux_update_record_partition), &fa), "no partition");
    const size_t align = flash_area_align(fa);
    zassert_true(align > 0 && align <= sizeof(block), "write block %zu", align);
    const size_t padded = ROUND_UP(length, align);
    zassert_true(padded <= sizeof(block), "record of %zu bytes", length);
    memset(block, 0, sizeof(block));
    memcpy(block, bytes, length);
    zassert_ok(flash_area_write(fa, 0, block, padded), "raw write failed");
    flash_area_close(fa);
}
#else
/*
 * Writes raw bytes under the record provider's one NVS id (1 in update_agent_nvs.c), through a
 * mount of its own.
 */
static void record_write_raw(const uint8_t *bytes, size_t length)
{
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(PARTITION_ID(crux_update_record_partition), &fa), "no partition");
    const struct device *dev = flash_area_get_device(fa);
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(dev, fa->fa_off, &info), "no page layout");
    struct nvs_fs fs;
    memset(&fs, 0, sizeof(fs));
    fs.flash_device = dev;
    fs.offset = fa->fa_off;
    fs.sector_size = (uint32_t)info.size;
    fs.sector_count = (uint16_t)(fa->fa_size / info.size);
    flash_area_close(fa);
    zassert_ok(nvs_mount(&fs), "mount failed");
    zassert_equal(nvs_write(&fs, 1u, bytes, length), (ssize_t)length, "raw write failed");
}
#endif

/*
 * Row U2 rule 4 and TR5: a record that the provider finds but that does not decode, here a record
 * with one CRC byte changed (under the NVS id, or raw in a record slot), is unreadable rather than
 * absent, so the agent starts with record_lost and still accepts a new attempt.
 */
ZTEST(update_agent_native, test_corrupt_record_sets_record_lost)
{
    const crux_image_attempt_t attempt = {1, {1, 1, 0, 7}, true};
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    update_record_encode(&attempt, 1u, bytes);
    bytes[UPDATE_RECORD_ENCODED_SIZE - 1u] ^= 0x01u;
    record_write_raw(bytes, sizeof(bytes));

    bool present = false;
    crux_image_attempt_t loaded;
    crux_update_zephyr_record_reset();
    zassert_false(crux_update_port_record_load(&present, &loaded), "a corrupt record was readable");

    restart();
    zassert_true(status().record_lost, "record_lost not set by a corrupt record");
    zassert_equal(status().state, CRUX_UPDATE_STATE_IDLE, "not IDLE after a lost record");
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "no attempt after record_lost");
}

/*
 * The cut freezes only the flash simulator (flash_cut.c). With the slots on the eMMC model it would
 * reach the record alone, so the emmc configuration leaves this case out.
 */
#if !SUITE_SLOTS_ON_EMMC
/*
 * Row U5 on native_sim: a power cut at a sampled operation of a whole attempt, then a reset. The
 * running image is never lost, the agent derives a consistent state, and it recovers: an image on
 * trial confirms, otherwise a new attempt succeeds and boots on trial.
 */
static bool cut_point_sampled(uint32_t n, uint32_t total)
{
    return n < 64u || n + 160u > total || n % 97u == 0;
}

ZTEST(update_agent_native, test_power_cut_across_an_attempt)
{
    flash_cut_arm(UINT32_MAX);
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "uncut attempt failed");
    const uint32_t total = flash_cut_operations();
    flash_cut_disarm();

    unsigned cases = 0;
    for (uint32_t n = 0; n < total; n++) {
        if (!cut_point_sampled(n, total)) {
            continue;
        }
        cases++;
        fresh(NULL);
        flash_cut_arm(n);
        (void)begin(candidate, candidate_size);
        zassert_true(flash_cut_fired(), "the cut at %u did not fire", n);
        flash_cut_disarm();
        reboot();

        crux_image_boot_record_t record = boot_record();
        crux_update_status_t s = status();
        if (record.running_slot == 1) {
            /* The request landed (PC9, PC10): the new image runs on trial. */
            zassert_equal(s.state, CRUX_UPDATE_STATE_TESTING, "cut %u: not TESTING", n);
            zassert_equal(record.running_version.minor, 1, "cut %u: wrong image runs", n);
            zassert_equal(crux_update_confirm(), CRUX_UPDATE_OK, "cut %u: confirm failed", n);
            continue;
        }
        /* The old image runs, confirmed, and the agent can try again (PC0 to PC8). */
        zassert_equal(record.running_slot, 0, "cut %u: no image runs", n);
        zassert_true(record.running_confirmed, "cut %u: old image not confirmed", n);
        zassert_true(s.state == CRUX_UPDATE_STATE_IDLE || s.state == CRUX_UPDATE_STATE_OUTCOME,
                     "cut %u: state %d", n, s.state);
        zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "cut %u: retry failed", n);
        reboot();
        zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "cut %u: retry not TESTING", n);
    }
    printk("power cut cases: %u of %u operations\n", cases, total);
}
#endif /* !SUITE_SLOTS_ON_EMMC */

#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
static uint32_t stored_counter(void)
{
    uint32_t value = 0;
    zassert_equal(counter_store_get(&value), COUNTER_STORE_OK, "no stored minimum");
    return value;
}

/* G8: a newer image whose counter is below the stored minimum is refused before any write. */
ZTEST(update_agent_native, test_counter_refuses_lower_image)
{
    counter_store_set(COUNTER_STORE_OK, 5u);
    size_t size = image_build_counter(other, sizeof(other), 1, 1, 0, false, true, 4u);
    expect_refusal(other, size, CRUX_UPDATE_ERR_COUNTER);
    zassert_equal(stored_counter(), 5u, "a refusal changed the stored minimum");

    size = image_build_counter(other, sizeof(other), 1, 1, 0, false, true, 5u);
    zassert_equal(begin(other, size), CRUX_UPDATE_OK, "an equal counter was refused");
}

/* G8: the counter is read from the signed protected area; an image without the entry is refused. */
ZTEST(update_agent_native, test_counter_entry_read_from_signed_image)
{
    size_t size = image_build_counter(other, sizeof(other), 1, 1, 0, false, false, 0u);
    expect_refusal(other, size, CRUX_UPDATE_ERR_COUNTER);

    /* A changed counter byte breaks the hash over the protected area. */
    size = image_build_counter(other, sizeof(other), 1, 1, 0, false, true, 2u);
    other[SUITE_HEADER_SIZE + SUITE_BODY_SIZE + 8u] ^= 0x01u;
    expect_refusal(other, size, CRUX_UPDATE_ERR_HASH);
}

/* The stored minimum rises to the new image's counter at confirm, not while it is on trial. */
ZTEST(update_agent_native, test_counter_raised_at_confirm)
{
    size_t size = image_build_counter(other, sizeof(other), 1, 1, 0, false, true, 3u);
    zassert_equal(begin(other, size), CRUX_UPDATE_OK, "begin failed");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "not TESTING");
    zassert_equal(stored_counter(), 1u, "raised while on trial");

    /* The confirm reads the running image to verify its counter, and reports progress meanwhile:
     * more than the one report of a confirm that reads nothing. */
    size_t reports = composition_progress_calls();
    zassert_equal(crux_update_confirm(), CRUX_UPDATE_OK, "confirm failed");
    zassert_true(composition_progress_calls() > reports + 1u, "no report during the image check");
    zassert_equal(stored_counter(), 3u, "not raised at confirm");
}

/*
 * The running image is verified through the flash provider's read of the running slot before its
 * counter is used. Signed by another key, it is not: a corrupt store then refuses the update
 * (fail closed) and reports once; signed by the active or the standby key, the agent falls back to
 * its counter and rewrites the store at staging.
 */
ZTEST(update_agent_native, test_running_image_verified_before_raise)
{
    size_t size = image_build_counter(other, sizeof(other), 1, 0, 0, true, true, 9u);
    model_erase_all();
    model_install_confirmed(0, other, size);
    composition_set_running_slot(true, 0);
    counter_store_set(COUNTER_STORE_CORRUPT, 0u);
    restart();
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
    zassert_equal(counter_store_calls(), 0u, "an unverified counter was stored");
    zassert_equal(counter_store_corrupt_calls(), 1u, "the corrupt store was not reported");

#if !defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
    /* With the provisioned-product option a verified running image does not rebuild a damaged
     * store: test_provisioned_damaged_store_refuses_and_reports checks that instead. */
    fresh(NULL);
    counter_store_set(COUNTER_STORE_CORRUPT, 0u);
    restart();
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "no fallback");
    zassert_equal(stored_counter(), 1u, "the running counter was not restored at staging");
    zassert_equal(counter_store_corrupt_calls(), 1u, "the corrupt store was not reported");

    /* A running image signed by the standby key verifies as well, so its counter is used. */
    fresh(NULL);
    size = image_build_signed(other, sizeof(other), 1, 0, 0, IMAGE_SIGNER_STANDBY, true, 1u);
    model_erase_all();
    model_install_confirmed(0, other, size);
    composition_set_running_slot(true, 0);
    counter_store_set(COUNTER_STORE_CORRUPT, 0u);
    restart();
    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK,
                  "a running image signed by the standby key was not verified");
    zassert_equal(stored_counter(), 1u, "the standby-signed running counter was not restored");
#endif /* !CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED */
}

#if !defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
/* Provisioning writes the confirmed running image's verified counter to an empty store. */
ZTEST(update_agent_native, test_provision_writes_running_counter)
{
    counter_store_set(COUNTER_STORE_EMPTY, 0u);
    restart();
    zassert_equal(crux_update_counter_provision(), CRUX_UPDATE_OK, "provisioning failed");
    zassert_equal(stored_counter(), 1u, "the running counter was not written");
}
#else
/*
 * The provisioned-product option (CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED), with the store on
 * the eMMC model: a store whose two copies read empty refuses every update with COUNTER_IO, though
 * the running image verifies, and writes nothing. Provisioning, in a build that is not a
 * manufacturing build, refuses it too. An empty store is no damage, so nothing is reported.
 */
ZTEST(update_agent_native, test_provisioned_empty_store_refuses_every_update)
{
    uint32_t value = 0;
    counter_store_set(COUNTER_STORE_EMPTY, 0u);
    restart();
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
    zassert_equal(counter_store_calls(), 0u, "the empty store was rebuilt");
    zassert_equal(counter_store_corrupt_calls(), 0u, "an empty store was reported as damaged");

    zassert_equal(crux_update_counter_provision(), CRUX_UPDATE_ERR_COUNTER_IO,
                  "provisioning wrote an empty store outside a manufacturing build");
    zassert_equal(counter_store_calls(), 0u, "provisioning wrote the store");

    reboot();
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
    zassert_equal(counter_store_get(&value), COUNTER_STORE_EMPTY, "the store is no longer empty");
}

/*
 * A store with no valid copy and a copy that fails its integrity check: every update is refused
 * with COUNTER_IO, the store is not rebuilt from the verified running image, and the composition's
 * security event hook (update.counter_corrupt) reports it once per boot, as not recovered.
 */
ZTEST(update_agent_native, test_provisioned_damaged_store_refuses_and_reports)
{
    counter_store_set(COUNTER_STORE_CORRUPT, 0u);
    restart();
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
    zassert_equal(counter_store_calls(), 0u, "the damaged store was rebuilt");
    zassert_equal(counter_store_corrupt_calls(), 1u, "the damaged store was not reported");
    zassert_false(counter_store_corrupt_recovered(), "reported as recovered");

    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
    zassert_equal(counter_store_corrupt_calls(), 1u, "reported twice in one boot");
    reboot();
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
    zassert_equal(counter_store_corrupt_calls(), 2u, "not reported again after the reboot");
}
#endif /* CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED */

#if defined(CONFIG_UPDATE_AGENT_NATIVE_IMGTOOL_IMAGE)
/*
 * An image that MCUboot's imgtool signed at build time (imgtool_image.py) with security counter
 * IMGTOOL_IMAGE_COUNTER, version 1.2.0 and a throwaway key, which the composition offers as its
 * standby key here. Over a provisioned store whose minimum lies above that counter, the agent
 * refuses it; over the store as fresh() provisions it (1), it stages the image, the image boots on
 * trial, and the confirm raises the stored minimum to the image's counter.
 */
ZTEST(update_agent_native, test_imgtool_signed_image_over_a_provisioned_store)
{
    const uint8_t *image = NULL;
    size_t size = 0;
    imgtool_image(&image, &size);
    composition_set_standby(COMPOSITION_STANDBY_IMGTOOL);

    counter_store_set(COUNTER_STORE_OK, IMGTOOL_IMAGE_COUNTER + 1u);
    restart();
    expect_refusal(image, size, CRUX_UPDATE_ERR_COUNTER);
    zassert_equal(stored_counter(), IMGTOOL_IMAGE_COUNTER + 1u, "a refusal changed the store");

    counter_store_set(COUNTER_STORE_OK, 1u);
    restart();
    zassert_equal(begin(image, size), CRUX_UPDATE_OK, "the imgtool-signed image was refused");
    reboot();
    zassert_equal(status().state, CRUX_UPDATE_STATE_TESTING, "not TESTING");
    zassert_equal(boot_record().running_slot, 1, "the imgtool-signed image does not run");
    zassert_equal(boot_record().running_version.minor, 2, "another image runs");
    zassert_equal(stored_counter(), 1u, "raised while on trial");
    zassert_equal(crux_update_confirm(), CRUX_UPDATE_OK, "confirm failed");
    zassert_equal(stored_counter(), IMGTOOL_IMAGE_COUNTER, "not raised to the imgtool counter");
}
#endif /* CONFIG_UPDATE_AGENT_NATIVE_IMGTOOL_IMAGE */

#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH)
/*
 * The emmc_counter_store configuration: the counter store on its own partition of the eMMC model,
 * beside the data partition that holds the file system and the settings. A settings erase, a
 * format or an erase of the whole data partition must leave the stored minimum as it was
 * (docs/update-agent-contract.md, requirement on a counter store provider). Each case checks it
 * twice: every byte of the counter partition as a power cut would leave it, and the agent's
 * refusal of an image below the stored minimum. The stored minimum lies above the running image's
 * counter (1), so only the store refuses that image: with the store erased the agent falls back to
 * the running image's counter and accepts it (the last case).
 */
#define STORED_MINIMUM 7u

static uint8_t counter_before[COUNTER_PARTITION_SIZE];
static uint8_t counter_after[COUNTER_PARTITION_SIZE];

static struct emmc_sim_stats emmc_stats(void)
{
    struct emmc_sim_stats out;
    emmc_sim_get_stats(&out);
    return out;
}

/* Sets the stored minimum, mounts the data file system and records the counter partition. */
static void store_minimum_beside_data(void)
{
    counter_store_set(COUNTER_STORE_OK, STORED_MINIMUM);
    data_partition_prepare();
    data_settings_save();
    zassert_true(data_settings_present(), "no settings file");
    counter_partition_read_persistent(counter_before);
    emmc_sim_reset_stats();
}

/* An image newer than the running one, with a counter one below the stored minimum. */
static size_t image_below_minimum(void)
{
    return image_build_counter(other, sizeof(other), 1, 1, 0, false, true, STORED_MINIMUM - 1u);
}

static void expect_counter_store_unchanged(void)
{
    counter_partition_read_persistent(counter_after);
    zassert_mem_equal(counter_after, counter_before, sizeof(counter_before),
                      "the counter partition changed");
    zassert_equal(stored_counter(), STORED_MINIMUM, "the stored minimum changed");
    restart();
    expect_refusal(other, image_below_minimum(), CRUX_UPDATE_ERR_COUNTER);
    zassert_equal(counter_store_corrupt_calls(), 0u, "the store read as damaged");
}

/* The factory reset's settings erase on the data file system. */
ZTEST(update_agent_native, test_settings_erase_leaves_the_counter_store_unchanged)
{
    store_minimum_beside_data();
    data_settings_erase();
    zassert_false(data_settings_present(), "the settings file survived the erase");
    zassert_true(emmc_stats().writes > 0, "the erase wrote nothing to the medium");
    expect_counter_store_unchanged();
}

/* A format of the data partition, which the settings lived on. */
ZTEST(update_agent_native, test_file_system_format_leaves_the_counter_store_unchanged)
{
    store_minimum_beside_data();
    data_partition_unmount();
    const uint32_t data_before = data_partition_digest();
    zassert_ok(data_partition_format(), "format failed");
    zassert_not_equal(data_partition_digest(), data_before, "the format left the data unchanged");
    data_partition_prepare();
    zassert_false(data_settings_present(), "the settings file survived the format");
    expect_counter_store_unchanged();
}

/* An erase of every byte of the data partition, such as a tool that wipes the product data. */
ZTEST(update_agent_native, test_data_partition_erase_leaves_the_counter_store_unchanged)
{
    store_minimum_beside_data();
    data_partition_unmount();
    data_partition_erase();
    zassert_true(emmc_stats().writes > 0, "the erase wrote nothing to the medium");
    expect_counter_store_unchanged();
}

/*
 * The control of the cases above: an erase of the counter partition itself changes its bytes,
 * and the agent then falls back to the running image's counter and accepts the image that the
 * stored minimum refused (a known limit of the store, docs/update-agent-contract.md). With the
 * provisioned-product option the emptied store refuses that image and every other.
 */
ZTEST(update_agent_native, test_counter_partition_erase_is_detected)
{
    store_minimum_beside_data();
    counter_partition_erase();
    counter_partition_read_persistent(counter_after);
    zassert_true(memcmp(counter_after, counter_before, sizeof(counter_before)) != 0,
                 "the counter partition did not change");
    restart();
#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
    expect_refusal(other, image_below_minimum(), CRUX_UPDATE_ERR_COUNTER_IO);
    expect_refusal(candidate, candidate_size, CRUX_UPDATE_ERR_COUNTER_IO);
#else
    zassert_equal(begin(other, image_below_minimum()), CRUX_UPDATE_OK,
                  "the image was refused without a stored minimum");
#endif
}
#endif /* CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH */
#endif /* CONFIG_CRUX_UPDATE_AGENT_COUNTER */

#if SUITE_SLOTS_ON_EMMC
/*
 * The emmc configuration really stages on 512-byte blocks: the slot provider reports the eMMC
 * sector as the write block, bootutil's trailer alignment is at least that block (else
 * boot_write_trailer() refuses each flag write), and the staged slot's header block reads back
 * as the image.
 */
ZTEST(update_agent_native, test_slots_on_emmc_use_a_512_byte_write_block)
{
    crux_update_port_slot_geometry_t geo;
    zassert_true(crux_update_port_slot_geometry(1, &geo), "no geometry for the staging slot");
    zassert_equal(geo.write_block, 512u, "write block %u", geo.write_block);
    zassert_equal(geo.sector_size % geo.write_block, 0u, "sector %u", geo.sector_size);
    zassert_true((uint32_t)BOOT_MAX_ALIGN >= geo.write_block,
                 "BOOT_MAX_ALIGN %u below the write block %u", (unsigned)BOOT_MAX_ALIGN,
                 geo.write_block);

    zassert_equal(begin(candidate, candidate_size), CRUX_UPDATE_OK, "begin failed");
    uint8_t block[512];
    zassert_true(crux_update_port_slot_read(1, 0, block, sizeof(block)), "slot read failed");
    zassert_mem_equal(block, candidate, sizeof(block), "the header block differs");
}
#endif /* SUITE_SLOTS_ON_EMMC */
