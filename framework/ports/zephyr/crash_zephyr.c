/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The adapter zone of the crash record (framework/src/crash_port.h): the backend of Zephyr's core
 * dump. A fault dumps the failed thread to RAM that a reset keeps, and the fatal error handler
 * (fatal_zephyr.c) resets the device at once. The next start reports the record.
 *
 * Label: documented but optional. Zephyr's Kconfig offers a backend that is defined outside its
 * tree (DEBUG_COREDUMP_BACKEND_OTHER, subsys/debug/coredump/Kconfig), and the bytes of the dump are
 * those that Zephyr's own PC tools read. Zephyr's in-memory backend is not used, because it has no
 * checksum and does not write the data cache back.
 *
 * What this file adds is a project-specific workaround: the cause apart from the dump, and a window
 * of memory. When the stack pointer is outside the stack of the thread, Zephyr dumps the whole
 * stack (select_stack_region() in coredump_core.c), and the calls that failed are not in it. The
 * window is one more memory block, which the format allows.
 *
 * Everything here runs in the fault, with interrupts masked. The order is by how likely the next
 * step is to fault again: first the fault record, then the cause, and only then what needs the
 * memory of the thread. Only the first fault of a boot is recorded.
 *
 * Status: run in host tests and on an emulated Cortex-M7 (QEMU); never run on a board.
 */

#include "../../src/crash_port.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/debug/coredump.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>

#include "../../src/recovery.h"

#define CRASH_NODE DT_NODELABEL(crux_framework_crash)
#define CRASH_RAM_NODE DT_NODELABEL(crux_framework_crash_ram)
/* The bytes from the stack pointer that the window holds at most. A starting value: with it, a
 * thread stack of 16 KiB still fits an area of 32 KiB. */
#define WINDOW_MAX 12288u
/* The exception number in xPSR (Armv7-M); zero in thread mode. */
#define XPSR_EXCEPTION 0x1ffu

BUILD_ASSERT(DT_REG_SIZE(DT_PARENT(CRASH_NODE)) >= CRASH_AREA_MIN,
             "the memory of crux_framework_crash is too small");
BUILD_ASSERT(!IS_ENABLED(CONFIG_RETAINED_MEM_MUTEXES),
             "the crash record is written in a fault: set "
             "CONFIG_RETAINED_MEM_MUTEX_FORCE_DISABLE=y");
BUILD_ASSERT(!IS_ENABLED(CONFIG_DCACHE) || IS_ENABLED(CONFIG_CACHE_MANAGEMENT),
             "a reset loses what is only in the data cache: set CONFIG_CACHE_MANAGEMENT=y");
BUILD_ASSERT(IS_ENABLED(CONFIG_DEBUG_COREDUMP_BACKEND_OTHER) &&
                 IS_ENABLED(CONFIG_DEBUG_COREDUMP_MEMORY_DUMP_MIN),
             "the crash record is the core dump backend of the image and holds one thread");
BUILD_ASSERT(!IS_ENABLED(CONFIG_DEBUG_COREDUMP_THREADS_METADATA),
             "scripts/crash_dump.py does not read a dump with a list of threads: set "
             "CONFIG_DEBUG_COREDUMP_THREADS_METADATA=n");
BUILD_ASSERT(!IS_ENABLED(CONFIG_DEBUG_COREDUMP_FATAL_UNLOCK_IRQS),
             "the dump runs with interrupts masked");
/* Each of these reads the thread, walks its stack or logs registers before the dump. */
BUILD_ASSERT(!IS_ENABLED(CONFIG_EXCEPTION_DUMP) && !IS_ENABLED(CONFIG_EXCEPTION_DEBUG) &&
                 !IS_ENABLED(CONFIG_EXCEPTION_STACK_TRACE),
             "set CONFIG_EXCEPTION_DUMP=n, CONFIG_EXCEPTION_DEBUG=n and "
             "CONFIG_ARCH_STACKWALK=n: they run before the dump and can fault again");
BUILD_ASSERT(!IS_ENABLED(CONFIG_SIMPLIFIED_EXCEPTION_CODES),
             "the crash record needs the exact reason: set CONFIG_SIMPLIFIED_EXCEPTION_CODES=n");
BUILD_ASSERT(IS_ENABLED(CONFIG_EXTRA_EXCEPTION_INFO),
             "without CONFIG_EXTRA_EXCEPTION_INFO=y the dump has no r4 to r11");

static const struct device *const area = DEVICE_DT_GET(CRASH_NODE);

static bool area_read(size_t offset, uint8_t *bytes, size_t size)
{
    return device_is_ready(area) && retained_mem_read(area, (off_t)offset, bytes, size) == 0;
}

static bool area_write(size_t offset, const uint8_t *bytes, size_t size)
{
    return device_is_ready(area) && retained_mem_write(area, (off_t)offset, bytes, size) == 0;
}

static const crash_memory_t memory = {DT_REG_SIZE(DT_PARENT(CRASH_NODE)), area_read, area_write};

/* What Zephyr hands over next. */
typedef enum { NEXT_HEADER, NEXT_REGISTERS_HEAD, NEXT_REGISTERS, NEXT_MEMORY } next_t;

static struct {
    bool used;      /* this boot has had a fault */
    bool recording; /* the dump that runs is the one of the first fault */
    bool complete;  /* it ended */
    next_t next;
    crash_writer_t writer;
    crash_cause_t cause; /* not on the stack of the fault handler, which is small */
} crash;

/* The bytes of known RAM from address on, or zero outside of it. *start is where they begin.
 * Addresses are 32 bits, as in the registers; the difference holds on a host with 64 bits too. */
static size_t known_ram(uint32_t address, const uint8_t **start)
{
    const struct {
        uintptr_t start;
        size_t size;
    } ranges[] = {
        {DT_REG_ADDR(DT_CHOSEN(zephyr_sram)), DT_REG_SIZE(DT_CHOSEN(zephyr_sram))},
#if DT_HAS_CHOSEN(zephyr_dtcm)
        {DT_REG_ADDR(DT_CHOSEN(zephyr_dtcm)), DT_REG_SIZE(DT_CHOSEN(zephyr_dtcm))},
#endif
#if DT_NODE_HAS_STATUS_OKAY(CRASH_RAM_NODE)
        {DT_REG_ADDR(CRASH_RAM_NODE), DT_REG_SIZE(CRASH_RAM_NODE)},
#endif
    };

    for (size_t index = 0; index < ARRAY_SIZE(ranges); index++) {
        const uint32_t offset = address - (uint32_t)ranges[index].start;

        if (offset < ranges[index].size) {
            /* The devicetree and the registers give addresses as numbers. */
            /* NOLINTNEXTLINE(performance-no-int-to-ptr) */
            *start = (const uint8_t *)(ranges[index].start + offset);
            return ranges[index].size - offset;
        }
    }
    return 0u;
}

/* The current thread, or NULL when its pointer cannot be one. It is asked of the kernel, which is
 * the thread that Zephyr dumps; k_current_get() can go through thread local storage, one more
 * pointer that may be damaged. */
static k_tid_t readable_thread(void)
{
    const k_tid_t thread = k_sched_current_thread_query();
    const uintptr_t address = (uintptr_t)thread;
    const uint8_t *start = NULL;

    if (address % _Alignof(struct k_thread) != 0u ||
        known_ram((uint32_t)address, &start) < sizeof *thread || start != (const uint8_t *)thread) {
        return NULL;
    }
    return thread;
}

const char *crux_framework_crash_port_thread_name(void)
{
#ifdef CONFIG_THREAD_NAME
    const k_tid_t thread = readable_thread();

    return thread != NULL ? k_thread_name_get(thread) : NULL;
#else
    return NULL;
#endif
}

static void copy_text(char *field, size_t size, const char *text)
{
    size_t length = 0;

    for (; text != NULL && length + 1u < size && text[length] != '\0'; length++) {
        field[length] = text[length];
    }
    field[length] = '\0';
}

/* The header of the dump: the fault is recorded and counted before anything else can fail. */
static void begin(const uint8_t *bytes, size_t size)
{
    struct coredump_hdr_t header = {0};
    const char *name = crux_framework_crash_port_thread_name();
    crash_cause_t *cause = &crash.cause;

    memcpy(&header, bytes, size < sizeof header ? size : sizeof header);
    cause->reason = header.reason;
    cause->uptime_ms = k_uptime_get_32();
    copy_text(cause->name, sizeof cause->name, name);
    copy_text(cause->image, sizeof cause->image, CRUX_FRAMEWORK_IMAGE_ID_TEXT);
    crux_framework_recovery_load(crux_framework_boot_image_id(CRUX_FRAMEWORK_IMAGE_ID_TEXT),
                                 (uint8_t)CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD,
                                 (uint8_t)CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT);
    crux_framework_recovery_fault(BOOT_FAULT_FATAL, cause->name, cause->uptime_ms, cause->reason);
    cause->sequence = crux_framework_recovery_fault_sequence();
    (void)crux_framework_crash_begin(&crash.writer, &memory);
}

/* The memory at the stack pointer, when Zephyr's part of the dump does not have it. In an interrupt
 * the stack pointer is that of the interrupt stack, which the dump leaves out. */
static void put_window(void)
{
    const uint32_t sp = crash.cause.registers[CRASH_REG_SP];
    const k_tid_t thread = readable_thread();
    const uint8_t *start = NULL;
    size_t size = known_ram(sp, &start);

    if (size == 0u || (crash.cause.registers[CRASH_REG_XPSR] & XPSR_EXCEPTION) != 0u ||
        (thread != NULL &&
         sp - (uint32_t)thread->stack_info.start < (uint32_t)thread->stack_info.size)) {
        return;
    }
    if (size > WINDOW_MAX) {
        size = WINDOW_MAX;
    }
    const struct coredump_mem_hdr_t header = {
        .id = COREDUMP_MEM_HDR_ID,
        .hdr_version = COREDUMP_MEM_HDR_VER,
        .start = (uintptr_t)start,
        .end = (uintptr_t)start + size,
    };

    crux_framework_crash_put_dump(&crash.writer, (const uint8_t *)&header, sizeof header);
    crux_framework_crash_put_dump(&crash.writer, start, size);
}

static void backend_start(void)
{
    /* Zephyr starts a second dump when the handler faults. The first fault is the cause, so the
     * record of a second one would only hide it. */
    crash.recording = !crash.used;
    crash.complete = false;
    crash.used = true;
    crash.next = NEXT_HEADER;
}

static void backend_output(uint8_t *bytes, size_t size)
{
    if (!crash.recording) {
        return;
    }
    switch (crash.next) {
    case NEXT_HEADER:
        begin(bytes, size);
        crash.next = NEXT_REGISTERS_HEAD;
        break;
    case NEXT_REGISTERS_HEAD:
        if (size == sizeof(struct coredump_arch_hdr_t) && bytes[0] == COREDUMP_ARCH_HDR_ID) {
            crash.next = NEXT_REGISTERS;
        } else {
            /* A fault without a frame: Zephyr leaves the registers out. */
            crux_framework_crash_put_cause(&crash.writer, &crash.cause);
            crash.next = NEXT_MEMORY;
        }
        break;
    case NEXT_REGISTERS:
        if (size >= sizeof crash.cause.registers) {
            memcpy(crash.cause.registers, bytes, sizeof crash.cause.registers);
            crash.cause.registers_valid = true;
        }
        crux_framework_crash_put_cause(&crash.writer, &crash.cause);
        crash.next = NEXT_MEMORY;
        crux_framework_crash_put_dump(&crash.writer, bytes, size);
        if (crash.cause.registers_valid) {
            put_window();
        }
        return;
    default:
        break;
    }
    crux_framework_crash_put_dump(&crash.writer, bytes, size);
}

static void backend_end(void)
{
    if (crash.recording) {
        crux_framework_crash_end_dump(&crash.writer);
        crash.complete = true;
    }
}

void crux_framework_crash_port_status(const struct arch_esf *esf)
{
#if defined(CONFIG_CPU_CORTEX_M) && defined(CONFIG_EXTRA_EXCEPTION_INFO)
    /* A panic or a failed assertion has no fault status. */
    if (!crash.complete || esf == NULL ||
        (esf->extra_info.cfsr == 0u && esf->extra_info.hfsr == 0u)) {
        return;
    }
    const crash_status_t status = {
        .cfsr = esf->extra_info.cfsr,
        .hfsr = esf->extra_info.hfsr,
        .mmfar = esf->extra_info.mmfar,
        .bfar = esf->extra_info.bfar,
    };

    crux_framework_crash_put_status(&crash.writer, &status);
#else
    ARG_UNUSED(esf);
#endif
}

void crux_framework_crash_port_read(crash_report_t *report)
{
    crux_framework_crash_read(&memory, report);
}

bool crux_framework_crash_port_erase(void)
{
    return crux_framework_crash_erase(&memory);
}

/* The record is read at the next start and with a debug probe, not through Zephyr's calls. */
static int backend_query(enum coredump_query_id query, void *arg)
{
    ARG_UNUSED(query);
    ARG_UNUSED(arg);
    return -ENOTSUP;
}

static int backend_command(enum coredump_cmd_id command, void *arg)
{
    ARG_UNUSED(command);
    ARG_UNUSED(arg);
    return -ENOTSUP;
}

/* The name that Zephyr looks for. */
struct coredump_backend_api coredump_backend_other = {
    .start = backend_start,
    .end = backend_end,
    .buffer_output = backend_output,
    .query = backend_query,
    .cmd = backend_command,
};
