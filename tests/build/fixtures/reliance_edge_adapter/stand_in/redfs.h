/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the file system header of this name, for host tests of the adapter: only the types
 * and names that zephyr/fs/reliance_edge/os_bdev.c uses, written for these tests. The error values
 * differ from the host's errno, so that a missing translation shows. */
#ifndef STAND_IN_REDFS_H
#define STAND_IN_REDFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RED_EIO 1005
#define RED_EINVAL 1022

typedef int32_t REDSTATUS;
typedef void *REDBDEVCTX;
typedef enum { BDEV_O_RDONLY, BDEV_O_WRONLY, BDEV_O_RDWR } BDEVOPENMODE;
typedef struct {
    uint32_t ulSectorSize;
    uint64_t ullSectorCount;
} BDEVINFO;

REDSTATUS RedOsBDevConfig(uint8_t bVolNum, REDBDEVCTX context);
REDSTATUS RedOsBDevOpen(uint8_t bVolNum, BDEVOPENMODE mode);
REDSTATUS RedOsBDevClose(uint8_t bVolNum);
REDSTATUS RedOsBDevGetGeometry(uint8_t bVolNum, BDEVINFO *pInfo);
REDSTATUS RedOsBDevRead(uint8_t bVolNum, uint64_t ullSectorStart, uint32_t ulSectorCount,
                        void *pBuffer);
REDSTATUS RedOsBDevWrite(uint8_t bVolNum, uint64_t ullSectorStart, uint32_t ulSectorCount,
                         const void *pBuffer);
REDSTATUS RedOsBDevFlush(uint8_t bVolNum);

#endif
