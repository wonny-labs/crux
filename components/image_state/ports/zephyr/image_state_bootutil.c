/*
 * The image state port over MCUboot's bootutil library (CONFIG_MCUBOOT_BOOTUTIL_LIB): the two
 * slots' headers and trailers, the test request and the confirm. Only bootutil's public functions
 * are used (bootutil/bootutil_public.h), as Zephyr's own subsys/dfu/boot/mcuboot.c uses them.
 *
 * The slots are the flash partitions with the node labels slot0_partition and slot1_partition, the
 * labels MCUboot's sysflash.h names for image 0.
 *
 * The request: boot_set_next(fa, false, false) on the slot. bootutil_public.c (MCUboot 2.5.2) has
 * two variants of it:
 * - The revert variant, built with MCUBOOT_BOOTUTIL_LIB_FOR_REVERT, which mcuboot_config.h defines
 *   when Zephyr selects it for RAM load with revert, the mode Crux uses. It writes the magic only.
 * - The swap variant, built otherwise. It writes the magic and then the swap information with the
 *   test type.
 * The one call makes every request write, so crux_image_port_write_magic() makes them and
 * crux_image_port_write_swap_info_test() reads back what the variant wrote: a good magic, and in
 * the swap variant the test type. In the swap variant a failure of the second write leaves the
 * magic written, which the contract reads as PENDING_TEST. The request names the slot's flash area
 * directly: boot_set_pending() would always name the secondary slot, and under RAM load the
 * inactive slot can be either.
 *
 * The confirm: boot_set_next(fa, true, true) on the running slot, as Zephyr's
 * boot_write_img_confirmed() does. On a good magic it writes image_ok when it is unset; the revert
 * variant first writes copy_done when it is unset, which after a trial the bootloader has already
 * written.
 */
#include "image_state_port.h"

#include <bootutil/bootutil_public.h>
#include <bootutil/image.h>
#include <zephyr/storage/flash_map.h>

static const uint8_t slot_area[CRUX_IMAGE_SLOT_COUNT] = {
    PARTITION_ID(slot0_partition),
    PARTITION_ID(slot1_partition),
};

static crux_image_port_magic_t magic_of(uint8_t magic)
{
    switch (magic) {
    case BOOT_MAGIC_GOOD:
        return CRUX_IMAGE_PORT_MAGIC_GOOD;
    case BOOT_MAGIC_UNSET:
        return CRUX_IMAGE_PORT_MAGIC_UNSET;
    default:
        return CRUX_IMAGE_PORT_MAGIC_BAD;
    }
}

static crux_image_port_flag_t flag_of(uint8_t flag)
{
    switch (flag) {
    case BOOT_FLAG_SET:
        return CRUX_IMAGE_PORT_FLAG_SET;
    case BOOT_FLAG_UNSET:
        return CRUX_IMAGE_PORT_FLAG_UNSET;
    default:
        return CRUX_IMAGE_PORT_FLAG_INVALID;
    }
}

crux_image_result_t crux_image_port_slot_read(crux_image_slot_t slot,
                                              crux_image_port_slot_view_t *view)
{
    const struct flash_area *fa = NULL;
    if (slot >= CRUX_IMAGE_SLOT_COUNT || flash_area_open(slot_area[slot], &fa) != 0) {
        return CRUX_IMAGE_ERR_IO;
    }

    crux_image_result_t result = CRUX_IMAGE_OK;
    struct image_header header;
    int rc = boot_image_load_header(fa, &header);
    if (rc == BOOT_EFLASH) {
        result = CRUX_IMAGE_ERR_IO;
    } else {
        /* A header is valid when bootutil accepts it: magic, bootable, sizes inside the slot. */
        *view = (crux_image_port_slot_view_t){0};
        view->header_valid = rc == 0;
        if (view->header_valid) {
            view->version.major = header.ih_ver.iv_major;
            view->version.minor = header.ih_ver.iv_minor;
            view->version.revision = header.ih_ver.iv_revision;
            view->version.build = header.ih_ver.iv_build_num;
        }
        struct boot_swap_state state;
        if (boot_read_swap_state(fa, &state) != 0) {
            result = CRUX_IMAGE_ERR_IO;
        } else {
            view->magic = magic_of(state.magic);
            view->image_ok = flag_of(state.image_ok);
            view->copy_done = flag_of(state.copy_done);
        }
    }
    flash_area_close(fa);
    return result;
}

static crux_image_result_t set_next(crux_image_slot_t slot, bool active)
{
    const struct flash_area *fa = NULL;
    if (slot >= CRUX_IMAGE_SLOT_COUNT || flash_area_open(slot_area[slot], &fa) != 0) {
        return CRUX_IMAGE_ERR_IO;
    }
    int rc = boot_set_next(fa, active, active);
    flash_area_close(fa);
    return rc == 0 ? CRUX_IMAGE_OK : CRUX_IMAGE_ERR_IO;
}

crux_image_result_t crux_image_port_write_magic(crux_image_slot_t slot)
{
    return set_next(slot, false);
}

crux_image_result_t crux_image_port_write_swap_info_test(crux_image_slot_t slot)
{
    struct boot_swap_state state;
    if (slot >= CRUX_IMAGE_SLOT_COUNT || boot_read_swap_state_by_id(slot_area[slot], &state) != 0) {
        return CRUX_IMAGE_ERR_IO;
    }
#if defined(MCUBOOT_BOOTUTIL_LIB_FOR_DIRECT_XIP) || defined(MCUBOOT_BOOTUTIL_LIB_FOR_REVERT)
    /* The revert variant's request is the magic alone: there is no swap information to check. */
    return state.magic == BOOT_MAGIC_GOOD ? CRUX_IMAGE_OK : CRUX_IMAGE_ERR_IO;
#else
    return state.magic == BOOT_MAGIC_GOOD && state.swap_type == BOOT_SWAP_TYPE_TEST
               ? CRUX_IMAGE_OK
               : CRUX_IMAGE_ERR_IO;
#endif
}

crux_image_result_t crux_image_port_write_image_ok(crux_image_slot_t slot)
{
    return set_next(slot, true);
}
