/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the file system header of this name, for host tests of the adapter: the one value
 * of the volume table that zephyr/fs/reliance_edge/os_bdev.c reads. Here the test can change it. */
#ifndef STAND_IN_REDVOLUME_H
#define STAND_IN_REDVOLUME_H

#include <stdint.h>

#define VOLCONF_CONST

typedef struct {
    uint64_t ullSectorOffset;
} VOLCONF;

extern VOLCONF_CONST VOLCONF gaRedVolConf[1];

#endif
