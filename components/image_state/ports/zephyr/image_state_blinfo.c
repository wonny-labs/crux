/*
 * The boot data of the image state port, read from the bootloader information that MCUboot shares
 * with the application (Zephyr's retention subsystem, CONFIG_RETENTION_BOOTLOADER_INFO_TYPE_MCUBOOT
 * with CONFIG_RETENTION_BOOTLOADER_INFO_OUTPUT_FUNCTION). MCUboot writes the mode and the running
 * slot as one byte each and its own version as struct image_version (boot_record.c).
 *
 * Whether the shared data reaches an image that MCUboot loaded to RAM on the board is Not verified:
 * it is item T4 of the image state conformance list and needs a board. On native_sim no bootloader
 * runs, and the test composition supplies the boot data itself instead of this file.
 */
#include "image_state_port.h"

#include <bootutil/boot_status.h>
#include <bootutil/image.h>
#include <zephyr/retention/blinfo.h>

bool crux_image_port_shared_data_get(crux_image_port_shared_data_t *out)
{
    *out = (crux_image_port_shared_data_t){0};

    uint8_t mode = 0;
    bool mode_present = blinfo_lookup(BLINFO_MODE, (char *)&mode, (int)sizeof(mode)) == 1;
    uint8_t slot = 0;
    out->running_slot_present =
        blinfo_lookup(BLINFO_RUNNING_SLOT, (char *)&slot, (int)sizeof(slot)) == 1;
    if (!mode_present && !out->running_slot_present) {
        return false; /* no shared data at all */
    }
    out->running_slot = slot;
    if (!mode_present) {
        out->mode = CRUX_IMAGE_PORT_MODE_MISSING;
    } else {
        out->mode = mode == MCUBOOT_MODE_RAM_LOAD ? CRUX_IMAGE_PORT_MODE_RAM_LOAD
                                                  : CRUX_IMAGE_PORT_MODE_OTHER;
    }

    struct image_version version;
    if (blinfo_lookup(BLINFO_BOOTLOADER_VERSION, (char *)&version, (int)sizeof(version)) ==
        (int)sizeof(version)) {
        out->bootloader_version_present = true;
        out->bootloader_version.major = version.iv_major;
        out->bootloader_version.minor = version.iv_minor;
        out->bootloader_version.revision = version.iv_revision;
        out->bootloader_version.build = version.iv_build_num;
    }
    return true;
}
