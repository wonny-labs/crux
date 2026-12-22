/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The SSH-MEASURE line of the native_sim services image: crux_native_management_ssh_report() in
 * crux_native_management_ssh.h. It reads the wolfSSH provider's stack probe, a private test hook
 * that exists only with CRUX_SSH_WOLF_TESTING, so it sits apart from the start, which uses the
 * public <crux/ssh_zephyr.h> only. Test only: ssh.cmake adds it to a declared test image.
 */
#include "crux_native_management_ssh.h"

#include "crux_ssh_wolf_provider.h"

#include <string.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/sys_heap.h>

/* In Zephyr's malloc.c, with no header of its own at this revision. */
int malloc_runtime_stats_get(struct sys_memory_stats *stats);

void crux_native_management_ssh_report(void)
{
    struct sys_memory_stats stats = {0};
    size_t worker = 0;
    size_t listener = 0;

    static size_t last[4];
    size_t now[4];

    (void)malloc_runtime_stats_get(&stats);
    crux_ssh_wolf_test_stack_used(&worker, &listener);
    now[0] = stats.max_allocated_bytes;
    now[1] = stats.allocated_bytes;
    now[2] = worker;
    now[3] = listener;
    if (memcmp(now, last, sizeof(now)) == 0) {
        return;
    }
    memcpy(last, now, sizeof(now));
    printk("SSH-MEASURE heap_peak=%zu heap_now=%zu worker_stack_used=%zu listener_stack_used=%zu\n",
           stats.max_allocated_bytes, stats.allocated_bytes, worker, listener);
}
