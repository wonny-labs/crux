/* SPDX-License-Identifier: Apache-2.0 */
/* The mount object of a crux,fstab,reliance-edge entry (zephyr/fs/reliance_edge/fstab.c). */
#include "fs_reliance_edge.h"

#include <stdio.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>

extern struct fs_mount_t FS_FSTAB_ENTRY(entry);

int main(void)
{
    const struct fs_mount_t *mount = &FS_FSTAB_ENTRY(entry);
    const int right = mount->type == CRUX_FS_RELIANCE_EDGE &&
                      strcmp(mount->mnt_point, "/data") == 0 &&
                      strcmp(mount->storage_dev, "MMC") == 0 && mount->fs_data == NULL &&
                      mount->flags == (FS_MOUNT_FLAG_READ_ONLY | FS_MOUNT_FLAG_USE_DISK_ACCESS);

    printf("the mount object %s\n", right ? "is right" : "differs");
    return right ? 0 : 1;
}
