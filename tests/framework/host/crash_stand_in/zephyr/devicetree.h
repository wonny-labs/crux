/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_crash_dump.c only: a node is one of the
 * tokens below, and its address and size are those of an array in the test. The build has no DTCM.
 */
#ifndef STAND_IN_DEVICETREE_H
#define STAND_IN_DEVICETREE_H

#include <stddef.h>
#include <stdint.h>

#define STAND_IN_SRAM_SIZE 65536u
#define STAND_IN_BOARD_RAM_SIZE 4096u
#define STAND_IN_AREA_SIZE 32768u

struct stand_in_memory {
    uint8_t *sram;
    uint8_t *board_ram;
};

extern struct stand_in_memory stand_in_memory;

#define DT_CHOSEN(name) STAND_IN_##name
#define DT_HAS_CHOSEN(name) STAND_IN_HAS_##name
#define DT_NODELABEL(label) STAND_IN_##label
#define DT_PARENT(node) node
#define DT_NODE_HAS_STATUS_OKAY(node) 1
#define STAND_IN_HAS_zephyr_sram 1
#define STAND_IN_HAS_zephyr_dtcm 0

#define DT_REG_ADDR(node) DT_REG_ADDR_OF(node)
#define DT_REG_ADDR_OF(node) node##_ADDR
#define DT_REG_SIZE(node) DT_REG_SIZE_OF(node)
#define DT_REG_SIZE_OF(node) node##_SIZE
#define STAND_IN_zephyr_sram_ADDR ((uintptr_t)stand_in_memory.sram)
#define STAND_IN_zephyr_sram_SIZE STAND_IN_SRAM_SIZE
#define STAND_IN_crux_framework_crash_ram_ADDR ((uintptr_t)stand_in_memory.board_ram)
#define STAND_IN_crux_framework_crash_ram_SIZE STAND_IN_BOARD_RAM_SIZE
#define STAND_IN_crux_framework_crash_SIZE STAND_IN_AREA_SIZE

#endif
