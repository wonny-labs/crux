/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FILE_LITTLEFS_FLASH_DISK_H
#define CRUX_FILE_LITTLEFS_FLASH_DISK_H

/*
 * The build-time checks of a zephyr,fstab,littlefs entry whose partition is on a crux,flash-disk
 * device, for BUILD_ASSERT.
 *
 * The program size is one page of the device (erase-block-size). LittleFS appends records to a
 * block, and a page that holds an older record and a new one would be written again: a power cut
 * that damages this page would lose the older record, which File had acknowledged.
 *
 * Every open file takes a cache of the entry's cache-size from a heap that Zephyr sizes with
 * CONFIG_FS_LITTLEFS_CACHE_SIZE, unless CONFIG_FS_LITTLEFS_FC_HEAP_SIZE gives its size. A larger
 * cache-size would fail the open of a file at run time.
 */
#if (CONFIG_FS_LITTLEFS_FC_HEAP_SIZE - 0) > 0
#define CRUX_FILE_LITTLEFS_CACHE_FITS(cache) 1
#else
#define CRUX_FILE_LITTLEFS_CACHE_FITS(cache) ((cache) <= CONFIG_FS_LITTLEFS_CACHE_SIZE)
#endif

#define CRUX_FILE_LITTLEFS_ENTRY_CHECK(path, prog, page, cache)                                    \
    BUILD_ASSERT((prog) == (page),                                                                 \
                 path ": prog-size must be the erase-block-size of the crux,flash-disk device");   \
    BUILD_ASSERT(CRUX_FILE_LITTLEFS_CACHE_FITS(cache),                                             \
                 path ": cache-size is above CONFIG_FS_LITTLEFS_CACHE_SIZE, which sizes the heap " \
                      "of the open files");

#endif
