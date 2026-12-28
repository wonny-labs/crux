/* SPDX-License-Identifier: Apache-2.0 */

/* The core dump backend and the fatal error handler of the framework
 * (framework/ports/zephyr/crash_zephyr.c, fatal_zephyr.c) over the real crash_record.c and
 * recovery.c. This file plays Zephyr: it calls the backend as coredump_core.c of Zephyr 4.5.0 does,
 * and then the handler. Each boot runs in its own child process, so it starts with fresh normal
 * RAM; the retained memory is shared, so it alone survives. Real registers, a real fault and
 * whether the RAM keeps its content only a target shows. */

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <zephyr/debug/coredump.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#include "boot_record.h"
#include "crash_port.h"
#include "recovery.h"
#include "retained_port.h"

extern struct coredump_backend_api coredump_backend_other;

#define THREAD_MODE 0x61000000u
#define IN_USAGE_FAULT_HANDLER 0x61000006u
#define REGISTERS 17u
#define SP_AT 8u
#define XPSR_AT 7u
#define WINDOW 12288u

/* What the processes share: the results, and what a reset keeps. */
static struct {
    int failures;
    int checks;
    uint8_t region[BOOT_REGION_SIZE];
    uint8_t area[STAND_IN_AREA_SIZE];
    bool area_ready;
    uint8_t stream[2u * STAND_IN_AREA_SIZE]; /* what Zephyr and the backend put in the dump */
    size_t stream_size;
    int reboots;
} *shared;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        shared->checks++;                                                                          \
        if (!(condition)) {                                                                        \
            shared->failures++;                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

/* The normal RAM of a boot. */
static _Alignas(16) uint8_t sram[STAND_IN_SRAM_SIZE];
static _Alignas(16) uint8_t board_ram[STAND_IN_BOARD_RAM_SIZE];
static _Alignas(16) uint8_t elsewhere[64];
struct stand_in_memory stand_in_memory = {sram, board_ram};
const struct device stand_in_area;
static k_tid_t current;

/* A thread pointer with any value, also one that no thread has. */
static k_tid_t thread_at(uintptr_t address)
{
    const union {
        uintptr_t address;
        k_tid_t thread;
    } pointer = {.address = address};

    return pointer.thread;
}

#define THREAD thread_at((uintptr_t) & sram[1024])
#define STACK (&sram[8192])
#define STACK_SIZE 4096u

bool crux_framework_retained_port_present(void)
{
    return true;
}

bool crux_framework_retained_port_read(uint8_t *buffer, size_t size)
{
    memcpy(buffer, shared->region, size);
    return true;
}

bool crux_framework_retained_port_write(const uint8_t *buffer, size_t size)
{
    memcpy(shared->region, buffer, size);
    return true;
}

unsigned int crux_framework_retained_port_lock(void)
{
    return 0u;
}

void crux_framework_retained_port_unlock(unsigned int key)
{
    (void)key;
}

bool device_is_ready(const struct device *dev)
{
    CHECK(dev == &stand_in_area);
    return shared->area_ready;
}

int retained_mem_read(const struct device *dev, off_t offset, uint8_t *buffer, size_t size)
{
    (void)dev;
    CHECK(offset >= 0 && (size_t)offset <= STAND_IN_AREA_SIZE &&
          size <= STAND_IN_AREA_SIZE - (size_t)offset);
    memcpy(buffer, &shared->area[offset], size);
    return 0;
}

int retained_mem_write(const struct device *dev, off_t offset, const uint8_t *buffer, size_t size)
{
    (void)dev;
    CHECK(offset >= 0 && (size_t)offset <= STAND_IN_AREA_SIZE &&
          size <= STAND_IN_AREA_SIZE - (size_t)offset);
    memcpy(&shared->area[offset], buffer, size);
    return 0;
}

k_tid_t k_sched_current_thread_query(void)
{
    return current;
}

const char *k_thread_name_get(k_tid_t thread)
{
    return thread->name;
}

uint32_t k_uptime_get_32(void)
{
    static uint32_t now = 5000u;

    return now++; /* time goes on between two calls */
}

_Noreturn static void end_of_boot(void)
{
    (void)fflush(stdout);
    _exit(0);
}

_Noreturn void sys_reboot(int type)
{
    (void)type;
    shared->reboots++;
    end_of_boot();
}

_Noreturn void k_fatal_halt(unsigned int reason)
{
    (void)reason;
    CHECK(!"halted");
    end_of_boot();
}

/* Zephyr's side of a dump. The expected stream is kept to compare with the area. */
static void expect(const void *bytes, size_t size)
{
    memcpy(&shared->stream[shared->stream_size], bytes, size);
    shared->stream_size += size;
}

static void output(const void *bytes, size_t size)
{
    uint8_t copy[STACK_SIZE];

    CHECK(size <= sizeof copy);
    memcpy(copy, bytes, size);
    coredump_backend_other.buffer_output(copy, size);
}

static void dump_header(unsigned int reason)
{
    struct coredump_hdr_t header;

    memset(&header, 0, sizeof header);
    header.id[0] = 'Z';
    header.id[1] = 'E';
    header.hdr_version = 2u;
    header.tgt_code = 3u;
    header.ptr_size_bits = 5u;
    header.reason = reason;
    expect(&header, sizeof header);
    output(&header, sizeof header);
}

static void dump_registers(const uint32_t registers[REGISTERS])
{
    struct coredump_arch_hdr_t header = {COREDUMP_ARCH_HDR_ID, 3u, 76u};
    uint32_t block[REGISTERS + 2u] = {0};

    memcpy(block, registers, REGISTERS * sizeof registers[0]);
    expect(&header, sizeof header);
    expect(block, sizeof block);
    output(&header, sizeof header);
    output(block, sizeof block);
}

static void expect_memory(const uint8_t *start, size_t size)
{
    struct coredump_mem_hdr_t header = {COREDUMP_MEM_HDR_ID, COREDUMP_MEM_HDR_VER, (uintptr_t)start,
                                        (uintptr_t)start + size};

    expect(&header, sizeof header);
    expect(start, size);
}

static void dump_memory(const void *start, size_t size)
{
    struct coredump_mem_hdr_t header = {COREDUMP_MEM_HDR_ID, COREDUMP_MEM_HDR_VER, (uintptr_t)start,
                                        (uintptr_t)start + size};

    expect_memory(start, size);
    output(&header, sizeof header);
    output(start, size);
}

static void dump_thread(void)
{
    dump_memory(THREAD, sizeof *THREAD);
    dump_memory(STACK, STACK_SIZE);
}

/* The low half of an address of this 64-bit process stands for the stack pointer. */
static void set_registers(uint32_t registers[REGISTERS], const uint8_t *sp, uint32_t xpsr)
{
    for (uint32_t index = 0; index < REGISTERS; index++) {
        registers[index] = 0x11111111u * index;
    }
    registers[SP_AT] = (uint32_t)(uintptr_t)sp;
    registers[XPSR_AT] = xpsr;
}

static const struct arch_esf bad_access = {{0x00008200u, 0x40000000u, 1u, 0x20u, 0x24u}};
static const struct arch_esf software = {{0u, 0u, 0u, 0u, 0u}};

/* A whole fatal error, as z_fatal_error() runs it. */
_Noreturn static void fatal_error(unsigned int reason, const uint8_t *sp, uint32_t xpsr,
                                  const uint8_t *window, size_t window_size,
                                  const struct arch_esf *esf)
{
    uint32_t registers[REGISTERS];

    set_registers(registers, sp, xpsr);
    shared->stream_size = 0u;
    coredump_backend_other.start();
    dump_header(reason);
    dump_registers(registers);
    if (window != NULL) {
        expect_memory(window, window_size);
    }
    dump_thread();
    coredump_backend_other.end();
    k_sys_fatal_error_handler(reason, esf);
    CHECK(!"the handler returned");
    end_of_boot();
}

static void in_a_boot(void (*boot)(void))
{
    int status = 0;

    (void)fflush(stdout);
    const pid_t child = fork();

    if (child == 0) {
        for (size_t index = 0; index < sizeof sram; index++) {
            sram[index] = (uint8_t)(index * 7u + (index >> 8));
        }
        for (size_t index = 0; index < sizeof board_ram; index++) {
            board_ram[index] = (uint8_t)(index * 5u + 3u);
        }
        memset(THREAD, 0, sizeof *THREAD);
        THREAD->stack_info.start = (uintptr_t)STACK;
        THREAD->stack_info.size = STACK_SIZE;
        (void)snprintf(THREAD->name, sizeof THREAD->name, "a-thread-with-a-long-name");
        current = THREAD;
        boot();
        end_of_boot();
    }
    CHECK(child > 0 && waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static crash_report_t report;
static boot_region_t region;

/* The next start: what it finds. */
static void read_all(void)
{
    crux_framework_crash_port_read(&report);
    CHECK(crux_framework_boot_region_decode(shared->region, &region));
}

static bool dump_is_the_stream(void)
{
    return report.dump_valid && report.dump_stored == shared->stream_size &&
           report.dump_full == shared->stream_size &&
           memcmp(&shared->area[CRASH_DUMP_AT], shared->stream, shared->stream_size) == 0;
}

static void clean(void)
{
    memset(shared->region, 0, sizeof shared->region);
    memset(shared->area, 0xff, sizeof shared->area);
    shared->area_ready = true;
    shared->reboots = 0;
}

static void boot_bad_access(void)
{
    fatal_error(25u, STACK + 1000u, THREAD_MODE, NULL, 0u, &bad_access);
}

static void fault_in_a_thread(void)
{
    clean();
    in_a_boot(boot_bad_access);
    read_all();
    CHECK(shared->reboots == 1);
    CHECK(region.fault.reason == BOOT_FAULT_FATAL && region.fault.detail == 25u);
    CHECK(region.fault.sequence == 1u && !region.fault.consumed);
    CHECK(strcmp(region.fault.name, "a-thread-with-a") == 0);
    CHECK(report.cause_valid && report.cause.reason == 25u && report.cause.registers_valid);
    CHECK(strcmp(report.cause.name, "a-thread-with-a-long-name") == 0);
    CHECK(strcmp(report.cause.image, CRUX_FRAMEWORK_IMAGE_ID_TEXT) == 0);
    CHECK(report.cause.registers[CRASH_REG_PC] == 0x66666666u);
    CHECK(report.cause.registers[CRASH_REG_XPSR] == THREAD_MODE);
    CHECK(report.cause.registers[CRASH_REG_SP] == (uint32_t)(uintptr_t)(STACK + 1000u));
    CHECK(report.cause.registers[CRASH_REG_R11] == 0x11111110u);
    CHECK(crux_framework_crash_matches(&report, &region.fault));
    CHECK(report.status_valid && report.status.cfsr == 0x8200u && report.status.bfar == 0x24u);
    CHECK(report.status.hfsr == 0x40000000u && report.status.mmfar == 0x20u);
    CHECK(dump_is_the_stream());
}

static void boot_software(void)
{
    fatal_error(4u, STACK + 8u, THREAD_MODE, NULL, 0u, &software);
}

static void panic_has_no_fault_status(void)
{
    clean();
    in_a_boot(boot_software);
    read_all();
    CHECK(report.cause_valid && report.cause.reason == 4u);
    CHECK(!report.status_valid);
    CHECK(dump_is_the_stream());
}

/* A stack pointer outside the stack of the thread: Zephyr then dumps the stack, which can miss the
 * calls that failed, so the backend adds the memory at the stack pointer. */
static void boot_window(void)
{
    fatal_error(25u, &sram[20000], THREAD_MODE, &sram[20000], WINDOW, &bad_access);
}

static void boot_window_at_the_end(void)
{
    fatal_error(25u, &sram[sizeof sram - 100u], THREAD_MODE, &sram[sizeof sram - 100u], 100u,
                &bad_access);
}

static void boot_window_board_ram(void)
{
    fatal_error(25u, &board_ram[96], THREAD_MODE, &board_ram[96], sizeof board_ram - 96u,
                &bad_access);
}

static void boot_window_above_the_stack(void)
{
    fatal_error(25u, STACK + STACK_SIZE, THREAD_MODE, STACK + STACK_SIZE, WINDOW, &bad_access);
}

static void boot_no_window_outside_ram(void)
{
    fatal_error(25u, elsewhere, THREAD_MODE, NULL, 0u, &bad_access);
}

static void boot_no_window_in_an_interrupt(void)
{
    fatal_error(25u, &sram[20000], IN_USAGE_FAULT_HANDLER, NULL, 0u, &bad_access);
}

static void window_from_the_stack_pointer(void)
{
    static void (*const boots[])(void) = {
        boot_window,
        boot_window_at_the_end,
        boot_window_board_ram,
        boot_window_above_the_stack,
        boot_no_window_outside_ram,
        boot_no_window_in_an_interrupt,
    };

    for (size_t index = 0; index < ARRAY_SIZE(boots); index++) {
        clean();
        in_a_boot(boots[index]);
        read_all();
        CHECK(report.cause_valid);
        CHECK(dump_is_the_stream());
    }
}

/* A damaged pointer to the thread: nothing reads the thread before the cause is stored. */
static void boot_bad_thread(void)
{
    uint32_t registers[REGISTERS];

    set_registers(registers, &sram[20000], THREAD_MODE);
    coredump_backend_other.start();
    dump_header(25u);
    dump_registers(registers);
    /* Here Zephyr reads the thread and faults again: the first dump is abandoned. */
    k_sys_fatal_error_handler(19u, &bad_access);
}

static void boot_thread_outside_ram(void)
{
    current = thread_at(16u);
    boot_bad_thread();
}

static void boot_thread_not_aligned(void)
{
    current = thread_at((uintptr_t)&sram[1026]);
    boot_bad_thread();
}

static void boot_thread_past_the_end(void)
{
    current = thread_at((uintptr_t)&sram[sizeof sram - 16u]);
    boot_bad_thread();
}

static void damaged_thread_pointer(void)
{
    static void (*const boots[])(void) = {
        boot_thread_outside_ram,
        boot_thread_not_aligned,
        boot_thread_past_the_end,
    };

    for (size_t index = 0; index < ARRAY_SIZE(boots); index++) {
        clean();
        in_a_boot(boots[index]);
        read_all();
        CHECK(shared->reboots == 1);
        /* The first reason stays, and the second fault adds nothing to the record. */
        CHECK(region.fault.detail == 25u && region.fault.sequence == 1u);
        CHECK(region.fault.name[0] == '\0');
        CHECK(report.cause_valid && report.cause.reason == 25u && report.cause.name[0] == '\0');
        CHECK(!report.dump_valid && !report.status_valid);
        CHECK(crux_framework_crash_matches(&report, &region.fault));
    }
}

/* A second fault after the dump, for example in the handler: Zephyr starts a new dump. */
static void boot_second_fault(void)
{
    uint32_t registers[REGISTERS];

    set_registers(registers, STACK + 1000u, THREAD_MODE);
    shared->stream_size = 0u;
    coredump_backend_other.start();
    dump_header(25u);
    dump_registers(registers);
    dump_thread();
    coredump_backend_other.end();
    const size_t first = shared->stream_size;

    coredump_backend_other.start();
    dump_header(19u);
    dump_registers(registers);
    dump_thread();
    coredump_backend_other.end();
    shared->stream_size = first;
    k_sys_fatal_error_handler(19u, &bad_access);
}

static void first_fault_of_a_boot_stays(void)
{
    clean();
    in_a_boot(boot_second_fault);
    read_all();
    CHECK(region.fault.detail == 25u && region.fault.sequence == 1u);
    CHECK(report.cause_valid && report.cause.reason == 25u);
    CHECK(dump_is_the_stream());
    CHECK(!report.status_valid); /* the values would be those of the second fault */
}

/* The dump fails before its header: the handler alone still counts the fault. */
static void boot_no_dump(void)
{
    coredump_backend_other.start();
    k_sys_fatal_error_handler(19u, &bad_access);
}

static void old_record_does_not_match_a_new_fault(void)
{
    clean();
    in_a_boot(boot_bad_access);
    in_a_boot(boot_no_dump);
    read_all();
    CHECK(shared->reboots == 2);
    CHECK(region.fault.detail == 19u && region.fault.sequence == 2u);
    CHECK(report.cause_valid && report.cause.reason == 25u);
    CHECK(!crux_framework_crash_matches(&report, &region.fault));

    in_a_boot(boot_bad_access);
    read_all();
    CHECK(region.fault.sequence == 3u && crux_framework_crash_matches(&report, &region.fault));
}

/* The supervisor latched a hang before the fatal error: the start reports the hang. */
static void boot_hang_then_fault(void)
{
    crux_framework_recovery_load(crux_framework_boot_image_id(CRUX_FRAMEWORK_IMAGE_ID_TEXT), 3u,
                                 2u);
    crux_framework_recovery_fault(BOOT_FAULT_CHANNEL, "worker", 77u, 0u);
    boot_bad_access();
}

static void hang_before_the_fault(void)
{
    clean();
    in_a_boot(boot_hang_then_fault);
    read_all();
    CHECK(region.fault.reason == BOOT_FAULT_CHANNEL);
    CHECK(report.cause_valid && report.dump_valid);
    CHECK(!crux_framework_crash_matches(&report, &region.fault));
}

static void boot_without_registers(void)
{
    shared->stream_size = 0u;
    coredump_backend_other.start();
    dump_header(2u);
    dump_thread();
    coredump_backend_other.end();
    k_sys_fatal_error_handler(2u, NULL);
}

static void fault_without_registers(void)
{
    clean();
    in_a_boot(boot_without_registers);
    read_all();
    CHECK(report.cause_valid && !report.cause.registers_valid && report.cause.reason == 2u);
    CHECK(!report.status_valid);
    CHECK(dump_is_the_stream());
}

static void memory_not_ready(void)
{
    clean();
    shared->area_ready = false;
    in_a_boot(boot_bad_access);
    read_all();
    CHECK(shared->reboots == 1 && region.fault.detail == 25u);
    CHECK(!report.cause_valid && shared->area[0] == 0xffu);
    CHECK(!crux_framework_crash_port_erase());
}

static void erase(void)
{
    clean();
    in_a_boot(boot_bad_access);
    CHECK(crux_framework_crash_port_erase());
    for (size_t index = 0; index < sizeof shared->area; index++) {
        if (shared->area[index] != 0u) {
            CHECK(!"a byte is left");
            break;
        }
    }
    read_all();
    CHECK(!report.cause_valid);
}

static void queries_are_not_supported(void)
{
    CHECK(coredump_backend_other.query(COREDUMP_QUERY_HAS_STORED_DUMP, NULL) == -ENOTSUP);
    CHECK(coredump_backend_other.cmd(COREDUMP_CMD_ERASE_STORED_DUMP, NULL) == -ENOTSUP);
}

int main(void)
{
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        printf("no shared memory\n");
        return 1;
    }
    fault_in_a_thread();
    panic_has_no_fault_status();
    window_from_the_stack_pointer();
    damaged_thread_pointer();
    first_fault_of_a_boot_stays();
    old_record_does_not_match_a_new_fault();
    hang_before_the_fault();
    fault_without_registers();
    memory_not_ready();
    erase();
    queries_are_not_supported();
    printf("%d checks, %d failures\n", shared->checks, shared->failures);
    return shared->failures == 0 ? 0 : 1;
}
