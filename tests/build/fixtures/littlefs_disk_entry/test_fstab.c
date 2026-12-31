/* SPDX-License-Identifier: Apache-2.0 */
/* The mount object of a crux,fstab,littlefs-disk entry (zephyr/fs/littlefs_disk/fstab.c). */
#include <stdio.h>
#include <string.h>

#include <zephyr/fs/fs.h>

extern struct fs_mount_t FS_FSTAB_ENTRY(entry);

int main(void)
{
    const struct fs_mount_t *mount = &FS_FSTAB_ENTRY(entry);
    /* No-format without the property: Zephyr's mount otherwise formats a card that it cannot read.
     */
    const int right = mount->type == FS_LITTLEFS && strcmp(mount->mnt_point, "/lfs") == 0 &&
                      strcmp(mount->storage_dev, "SD") == 0 && mount->fs_data != NULL &&
                      mount->flags == (FS_MOUNT_FLAG_READ_ONLY | FS_MOUNT_FLAG_USE_DISK_ACCESS |
                                       FS_MOUNT_FLAG_NO_FORMAT);

    printf("the mount object %s\n", right ? "is right" : "differs");
    return right ? 0 : 1;
}
