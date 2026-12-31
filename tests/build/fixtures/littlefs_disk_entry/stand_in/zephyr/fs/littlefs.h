/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: the configuration object only. */
#ifndef STAND_IN_LITTLEFS_H
#define STAND_IN_LITTLEFS_H

struct fs_littlefs {
    int unused;
};
#define FS_LITTLEFS_DECLARE_DEFAULT_CONFIG(name) static struct fs_littlefs name

#endif
