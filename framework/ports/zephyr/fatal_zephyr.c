/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The framework's fatal error policy (specification sections 4.3, 4.8 and 5.1): Zephyr documents
 * k_sys_fatal_error_handler() as the place where an application introduces its own policy, and the
 * framework owns it, so a product defines no handler of its own.
 *
 * The handler calls no application entry. It writes a minimal record, with the reason and the name
 * of the thread that failed, through the retained port, which takes no mutex, and then resets the
 * device at once with sys_reboot(), in thread and in interrupt context. Label: standard, because
 * Zephyr's own default handler does the same with CONFIG_RESET_ON_FATAL_ERROR (kernel/fatal.c).
 * crux_system_reset() is not used: it takes a mutex and refuses interrupt context, and on a
 * Cortex-M the handler runs in the fault exception. Unlike Zephyr's handler, this one does not call
 * LOG_PANIC(), which would run every log backend, with polled output, in a system that has just
 * failed and hold the reset back. Deferred log lines that are not written yet are lost; the next
 * boot logs the record.
 *
 * With CONFIG_CRUX_FRAMEWORK_FATAL_RESET=n the handler halts, for work with a debugger; an armed
 * hardware watchdog then resets the device within T, and with none armed the halt is final.
 *
 * With CONFIG_CRUX_FRAMEWORK_CRASH_DUMP, Zephyr has called the core dump backend before this
 * handler (crash_zephyr.c). The backend has then stored the fault record, and the one written here
 * is dropped as the second of the boot. It counts when the dump itself failed at its start.
 *
 * A fault before startup step 1 is counted here, because step 1 did not run
 * (crux_framework_recovery_load()): project-specific workaround, as Zephyr has no boot counter.
 *
 * Status: built in CI for the board and run on native_sim; never run on a board.
 */

#include "../../src/recovery.h"

#include <stddef.h>
#include <stdint.h>

#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP
#include "../../src/crash_port.h"
#endif

void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
#if defined(CONFIG_CRUX_FRAMEWORK_CRASH_DUMP)
    const char *name = crux_framework_crash_port_thread_name();
#elif defined(CONFIG_THREAD_NAME)
    const char *name = k_thread_name_get(k_current_get());
#else
    const char *name = NULL;
#endif

    crux_framework_recovery_load(crux_framework_boot_image_id(CRUX_FRAMEWORK_IMAGE_ID_TEXT),
                                 (uint8_t)CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD,
                                 (uint8_t)CONFIG_CRUX_FRAMEWORK_APP_RESTART_LIMIT);
    crux_framework_recovery_fault(BOOT_FAULT_FATAL, name, k_uptime_get_32(), (uint32_t)reason);
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP
    crux_framework_crash_port_status(esf);
#else
    ARG_UNUSED(esf);
#endif
    if (IS_ENABLED(CONFIG_CRUX_FRAMEWORK_FATAL_RESET)) {
        sys_reboot(SYS_REBOOT_WARM);
    }
    k_fatal_halt(reason);
}
