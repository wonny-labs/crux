/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The measurement report of the base image (README.md). One thread waits until main() returns,
 * which the base image's main() does right after the framework's start function returns, and prints
 * the uptime at which it then runs. Then it prints Zephyr's thread analyzer output and the
 * statistics of each system heap that sys_heap_array_get() lists, at most
 * CONFIG_SYS_HEAP_ARRAY_SIZE heaps (8 in measurement.conf; later heaps are left out without a
 * message), at once and every CONFIG_CRUX_BASE_MEASUREMENT_PERIOD_S seconds. It only reads: it
 * changes no thread, heap or setting of the image.
 */

#include <errno.h>
#include <string.h>

/* First: the architecture headers that thread_analyzer.h reaches use struct k_thread, which
 * kernel.h defines. */
#include <zephyr/kernel.h>

#include <zephyr/debug/thread_analyzer.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/sys_heap.h>

#if !defined(CONFIG_SYS_HEAP_ARRAY_SIZE) || CONFIG_SYS_HEAP_ARRAY_SIZE <= 0
#error "The measurement report lists the system heaps: set CONFIG_SYS_HEAP_ARRAY_SIZE above 0"
#endif

/* Above every preemptible thread of the image (the main thread runs at 8), so it runs as soon as
 * main() has ended, after any ready cooperative thread such as the system work queue. It blocks
 * until then, and drops to the lowest priority before it reports. */
#define JOIN_PRIORITY K_PRIO_PREEMPT(0)

struct named_thread {
    const char *name;
    struct k_thread *thread;
};

static void find_named(const struct k_thread *thread, void *user_data)
{
    struct named_thread *wanted = user_data;
    const char *name = k_thread_name_get((k_tid_t)thread);

    if (wanted->thread == NULL && name != NULL && strcmp(name, wanted->name) == 0) {
        wanted->thread = (struct k_thread *)thread;
    }
}

/* The uptime in milliseconds once the join on the thread named "main" returns, or a negative errno
 * value: -ENOENT when no such thread runs any more. Zephyr's main thread is static, so its object
 * stays valid for the join. */
static int64_t main_ended_ms(void)
{
    struct named_thread wanted = {.name = "main", .thread = NULL};
    int result;

    k_thread_foreach(find_named, &wanted);
    if (wanted.thread == NULL) {
        return -ENOENT;
    }
    result = k_thread_join(wanted.thread, K_FOREVER);
    return result == 0 ? k_uptime_get() : result;
}

/* As MCUmgr's memory pool statistics (os mpstat, subsys/mgmt/mcumgr/grp/os_mgmt) do, the heaps are
 * read without their locks: a report is a snapshot, and a value may lag an allocation in
 * progress. */
static void report_heaps(void)
{
    struct sys_heap **heaps = NULL;
    const int count = sys_heap_array_get(&heaps);

    for (int i = 0; i < count; i++) {
        struct sys_memory_stats stats;

        if (sys_heap_runtime_stats_get(heaps[i], &stats) != 0) {
            continue;
        }
        printk("MEASURE-HEAP index=%d size=%u in_use=%u peak=%u\n", i,
               (unsigned int)(stats.allocated_bytes + stats.free_bytes),
               (unsigned int)stats.allocated_bytes, (unsigned int)stats.max_allocated_bytes);
    }
}

static void report(void)
{
    printk("MEASURE-REPORT begin uptime_ms=%u\n", k_uptime_get_32());
    thread_analyzer_print(0);
    report_heaps();
    printk("MEASURE-REPORT end\n");
}

static void measurement_thread(void *first, void *second, void *third)
{
    ARG_UNUSED(first);
    ARG_UNUSED(second);
    ARG_UNUSED(third);

    const int64_t ended = main_ended_ms();

    if (ended >= 0) {
        printk("MEASURE-START main_ended_ms=%u\n", (unsigned int)ended);
    } else {
        printk("MEASURE-START unavailable error=%d\n", (int)ended);
    }
    k_thread_priority_set(k_current_get(), K_LOWEST_APPLICATION_THREAD_PRIO);
    for (;;) {
        report();
        k_sleep(K_SECONDS(CONFIG_CRUX_BASE_MEASUREMENT_PERIOD_S));
    }
}

K_THREAD_DEFINE(crux_base_measurement, CONFIG_CRUX_BASE_MEASUREMENT_STACK_SIZE, measurement_thread,
                NULL, NULL, NULL, JOIN_PRIORITY, 0, 0);
