/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_crash_dump.c only: the records and the
 * backend interface of the core dump, with the layout of Zephyr 4.5.0. */
#ifndef STAND_IN_COREDUMP_H
#define STAND_IN_COREDUMP_H

#include <stddef.h>
#include <stdint.h>

#define COREDUMP_ARCH_HDR_ID 'A'
#define COREDUMP_MEM_HDR_ID 'M'
#define COREDUMP_MEM_HDR_VER 1

#pragma pack(push, 1)
struct coredump_hdr_t {
    char id[2];
    uint16_t hdr_version;
    uint16_t tgt_code;
    uint8_t ptr_size_bits;
    uint8_t flag;
    unsigned int reason;
};

struct coredump_arch_hdr_t {
    char id;
    uint16_t hdr_version;
    uint16_t num_bytes;
};

struct coredump_mem_hdr_t {
    char id;
    uint16_t hdr_version;
    uintptr_t start;
    uintptr_t end;
};
#pragma pack(pop)

enum coredump_query_id {
    COREDUMP_QUERY_GET_ERROR,
    COREDUMP_QUERY_HAS_STORED_DUMP,
    COREDUMP_QUERY_GET_STORED_DUMP_SIZE,
};

enum coredump_cmd_id {
    COREDUMP_CMD_CLEAR_ERROR,
    COREDUMP_CMD_ERASE_STORED_DUMP,
};

struct coredump_backend_api {
    void (*start)(void);
    void (*end)(void);
    void (*buffer_output)(uint8_t *buf, size_t buflen);
    int (*query)(enum coredump_query_id query_id, void *arg);
    int (*cmd)(enum coredump_cmd_id cmd_id, void *arg);
};

#endif
