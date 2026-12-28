/* SPDX-License-Identifier: Apache-2.0 */

/* The framework's fatal error handler (framework/ports/zephyr/fatal_zephyr.c) over the real
 * recovery.c, with Zephyr's calls faked in this file: it stores the record first and then resets at
 * once, or halts in a build without CONFIG_CRUX_FRAMEWORK_FATAL_RESET. Whether the reset works in a
 * fault exception, and whether the region survives it, only a board shows. */

#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#include "boot_record.h"
#include "retained_port.h"

#ifdef CONFIG_CRUX_FRAMEWORK_FATAL_RESET
#define CALLS "write reboot "
#else
#define CALLS "write halt "
#endif

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

static uint8_t bytes[BOOT_REGION_SIZE];
static char calls[64];
static jmp_buf ended; /* the reset and the halt do not return */

static void called(const char *name)
{
    (void)strncat(calls, name, sizeof calls - strlen(calls) - 1u);
}

bool crux_framework_retained_port_present(void)
{
    return true;
}

bool crux_framework_retained_port_read(uint8_t *buffer, size_t size)
{
    memcpy(buffer, bytes, size);
    return true;
}

bool crux_framework_retained_port_write(const uint8_t *buffer, size_t size)
{
    called("write ");
    memcpy(bytes, buffer, size);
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

k_tid_t k_current_get(void)
{
    return NULL;
}

const char *k_thread_name_get(k_tid_t thread)
{
    (void)thread;
    return "main";
}

uint32_t k_uptime_get_32(void)
{
    return 55u;
}

void sys_reboot(int type)
{
    (void)type;
    called("reboot ");
    longjmp(ended, 1);
}

void k_fatal_halt(unsigned int reason)
{
    CHECK(reason == 3u);
    called("halt ");
    longjmp(ended, 1);
}

int main(void)
{
    boot_region_t region;

    /* The last boot of this image left a record that no boot has read: a fault before step 1. */
    crux_framework_boot_region_init(&region,
                                    crux_framework_boot_image_id(CRUX_FRAMEWORK_IMAGE_ID_TEXT));
    region.counter = 1u;
    crux_framework_boot_fault_set(&region, &(boot_fault_info_t){BOOT_FAULT_FATAL, "old", 1u, 4u});
    crux_framework_boot_region_encode(&region, bytes);

    if (setjmp(ended) == 0) {
        k_sys_fatal_error_handler(3u, NULL);
        CHECK(!"the handler returned");
    }
    CHECK(strcmp(calls, CALLS) == 0);
    CHECK(crux_framework_boot_region_decode(bytes, &region));
    CHECK(region.counter == 2u);
    CHECK(region.fault.reason == BOOT_FAULT_FATAL);
    CHECK(region.fault.detail == 3u);
    CHECK(region.fault.uptime_ms == 55u);
    CHECK(strcmp(region.fault.name, "main") == 0);
    CHECK(!region.fault.consumed);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
