/*
 * A hand model of the bootloader for RAM load with revert, run on the flash simulator between two
 * simulated boots. It applies the same rules as the image state Host double
 * (image_state_host_boot()): the slot with the highest version and a valid header is tried first,
 * the lower slot on equal versions; a slot whose magic is not good, or whose copy_done is set
 * without image_ok, is erased whole; otherwise copy_done is written and the slot runs. It reads and
 * writes the trailers through bootutil, so it uses the same trailer layout as the providers. It
 * does not validate the image (the agent's own check is under test), and whether the real
 * bootloader behaves like this model is Not verified: it needs a board.
 *
 * In the emmc configuration the slots, and so the model's reads and writes, are on the eMMC model.
 */
#include "suite.h"

#include <bootutil/bootutil_public.h>
#include <bootutil/image.h>
#include <string.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/ztest.h>

static const uint8_t slot_area[CRUX_IMAGE_SLOT_COUNT] = {
    PARTITION_ID(slot0_partition),
    PARTITION_ID(slot1_partition),
};

static const struct flash_area *open_slot(crux_image_slot_t slot)
{
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(slot_area[slot], &fa), "slot %u does not open", slot);
    return fa;
}

static void erase_area(uint8_t id)
{
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(id, &fa), "area %u does not open", id);
    zassert_ok(flash_area_flatten(fa, 0, fa->fa_size), "area %u does not erase", id);
    flash_area_close(fa);
}

void model_erase_all(void)
{
    erase_area(slot_area[0]);
    erase_area(slot_area[1]);
    erase_area(PARTITION_ID(crux_update_record_partition));
}

/* The largest write block of the configurations: one eMMC sector of crux,flash-disk. */
#define MODEL_WRITE_BLOCK_MAX 512u

/*
 * The slot's write block, which every write of the model fills with the erased value, as
 * bootutil's boot_write_trailer() pads to flash_area_align(): 1 on the flash simulator, 512 on the
 * eMMC model. boot_write_trailer() refuses a block above BOOT_MAX_ALIGN, so the model does too.
 */
static size_t write_block(const struct flash_area *fa)
{
    const size_t align = flash_area_align(fa);
    zassert_true(align > 0 && align <= MODEL_WRITE_BLOCK_MAX && align <= BOOT_MAX_ALIGN,
                 "write block %zu, BOOT_MAX_ALIGN %u", align, (unsigned)BOOT_MAX_ALIGN);
    return align;
}

/* copy_done sits one alignment unit above the swap information (bootutil's trailer layout). */
static void write_copy_done(const struct flash_area *fa)
{
    static uint8_t block[MODEL_WRITE_BLOCK_MAX];
    const size_t n = write_block(fa);
    memset(block, flash_area_erased_val(fa), n);
    block[0] = BOOT_FLAG_SET;
    zassert_ok(flash_area_write(fa, (off_t)(boot_swap_info_off(fa) + BOOT_MAX_ALIGN), block, n),
               "copy_done write failed");
}

void model_install_confirmed(crux_image_slot_t slot, const uint8_t *image, size_t size)
{
    static uint8_t padded[SUITE_IMAGE_MAX + MODEL_WRITE_BLOCK_MAX];
    erase_area(slot_area[slot]);
    const struct flash_area *fa = open_slot(slot);
    const size_t n = write_block(fa);
    const size_t length = (size + n - 1u) / n * n;
    zassert_true(length <= sizeof(padded), "image too large");
    memset(padded, flash_area_erased_val(fa), length);
    memcpy(padded, image, size);
    zassert_ok(flash_area_write(fa, 0, padded, length), "image write failed");
    /* As a programming tool leaves a confirmed image: magic, copy_done and image_ok. The revert
     * variant of boot_set_next writes all three; the model adds copy_done if a variant did not. */
    zassert_ok(boot_set_next(fa, false, true), "trailer write failed");
    struct boot_swap_state state;
    zassert_ok(boot_read_swap_state(fa, &state), "trailer read failed");
    if (state.copy_done != BOOT_FLAG_SET) {
        write_copy_done(fa);
    }
    flash_area_close(fa);
}

/*
 * MCUboot's boot_compare_version() (boot/bootutil/src/bootutil_loader.c at the pinned revision)
 * without MCUBOOT_VERSION_CMP_USE_BUILD_NUMBER, which is off by default: major, minor, revision,
 * and the build number ignored.
 */
static int compare(const struct image_version *a, const struct image_version *b)
{
    if (a->iv_major != b->iv_major) {
        return a->iv_major < b->iv_major ? -1 : 1;
    }
    if (a->iv_minor != b->iv_minor) {
        return a->iv_minor < b->iv_minor ? -1 : 1;
    }
    if (a->iv_revision != b->iv_revision) {
        return a->iv_revision < b->iv_revision ? -1 : 1;
    }
    return 0;
}

static struct image_version to_image_version(const crux_image_version_t *v)
{
    return (struct image_version){v->major, v->minor, v->revision, v->build};
}

int model_version_compare(const crux_image_version_t *a, const crux_image_version_t *b)
{
    const struct image_version left = to_image_version(a);
    const struct image_version right = to_image_version(b);
    return compare(&left, &right);
}

void model_boot(void)
{
    bool tried[CRUX_IMAGE_SLOT_COUNT] = {false, false};
    struct image_header header[CRUX_IMAGE_SLOT_COUNT];
    bool valid[CRUX_IMAGE_SLOT_COUNT];

    for (;;) {
        int best = -1;
        for (crux_image_slot_t s = 0; s < CRUX_IMAGE_SLOT_COUNT; s++) {
            const struct flash_area *fa = open_slot(s);
            valid[s] = boot_image_load_header(fa, &header[s]) == 0;
            flash_area_close(fa);
            if (!valid[s] || tried[s]) {
                continue;
            }
            if (best < 0 || compare(&header[s].ih_ver, &header[best].ih_ver) > 0) {
                best = s;
            }
        }
        if (best < 0) {
            composition_set_running_slot(false, 0);
            return;
        }
        crux_image_slot_t slot = (crux_image_slot_t)best;
        tried[slot] = true;
        const struct flash_area *fa = open_slot(slot);
        struct boot_swap_state state;
        zassert_ok(boot_read_swap_state(fa, &state), "trailer read failed");
        if (state.magic != BOOT_MAGIC_GOOD ||
            (state.copy_done == BOOT_FLAG_SET && state.image_ok != BOOT_FLAG_SET)) {
            flash_area_close(fa);
            erase_area(slot_area[slot]);
            continue;
        }
        if (state.copy_done != BOOT_FLAG_SET) {
            write_copy_done(fa);
        }
        flash_area_close(fa);
        composition_set_running_slot(true, slot);
        return;
    }
}

bool model_slot_blank(crux_image_slot_t slot)
{
    const struct flash_area *fa = open_slot(slot);
    const uint8_t erased = flash_area_erased_val(fa);
    uint8_t buffer[256];
    bool blank = true;
    for (size_t offset = 0; blank && offset < fa->fa_size; offset += sizeof(buffer)) {
        size_t n = fa->fa_size - offset < sizeof(buffer) ? fa->fa_size - offset : sizeof(buffer);
        zassert_ok(flash_area_read(fa, (off_t)offset, buffer, n), "slot read failed");
        for (size_t i = 0; i < n; i++) {
            if (buffer[i] != erased) {
                blank = false;
                break;
            }
        }
    }
    flash_area_close(fa);
    return blank;
}

uint32_t model_slot_digest(crux_image_slot_t slot)
{
    const struct flash_area *fa = open_slot(slot);
    uint8_t buffer[256];
    uint32_t digest = 0x811c9dc5u;
    for (size_t offset = 0; offset < fa->fa_size; offset += sizeof(buffer)) {
        size_t n = fa->fa_size - offset < sizeof(buffer) ? fa->fa_size - offset : sizeof(buffer);
        zassert_ok(flash_area_read(fa, (off_t)offset, buffer, n), "slot read failed");
        for (size_t i = 0; i < n; i++) {
            digest = (digest ^ buffer[i]) * 0x01000193u;
        }
    }
    flash_area_close(fa);
    return digest;
}
