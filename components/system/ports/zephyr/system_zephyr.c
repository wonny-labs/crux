/* SPDX-License-Identifier: Apache-2.0 */
#include "system_zephyr.h"
#include "interrupt.h"
#include "system_port.h"
#include <errno.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

K_MUTEX_DEFINE(system_mutex);

bool crux_system_context_allowed(void)
{
    return !crux_is_in_isr() && !k_is_pre_kernel();
}

crux_status_t system_port_lock(void)
{
    return k_mutex_lock(&system_mutex, K_FOREVER) == 0 ? CRUX_OK : CRUX_ERR_IO;
}

void system_port_unlock(void)
{
    (void)k_mutex_unlock(&system_mutex);
}

bool crux_watchdog_is_emulated(void)
{
    /* True only when the simulated device of native_sim tests is the bound watchdog. */
    return IS_ENABLED(CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG);
}

crux_status_t crux_watchdog_validate_timeout(uint32_t timeout_ms)
{
    if (timeout_ms < 500 || timeout_ms > 64000) {
        return CRUX_ERR_OUT_OF_RANGE;
    }
    return timeout_ms % 500 == 0 ? CRUX_OK : CRUX_ERR_NOT_SUPPORTED;
}

static crux_status_t watchdog_ready(const struct device *device)
{
    if (device == NULL) {
        return CRUX_ERR_NOT_SUPPORTED;
    }
    return device_is_ready(device) ? CRUX_OK : CRUX_ERR_NOT_READY;
}

crux_status_t crux_watchdog_probe(system_watchdog_probe_t *out)
{
    crux_status_t result = watchdog_ready(crux_watchdog_zephyr_device());
    if (result == CRUX_OK) {
        *out = (system_watchdog_probe_t){crux_watchdog_zephyr_running(), false};
    }
    return result;
}

bool crux_watchdog_hand_over_allowed(void)
{
    return IS_ENABLED(CONFIG_CRUX_SYSTEM_WATCHDOG_HAND_OVER);
}

crux_status_t crux_watchdog_impl_start(uint32_t timeout_ms)
{
    const struct device *device = crux_watchdog_zephyr_device();
    crux_status_t result = watchdog_ready(device);
    if (result != CRUX_OK) {
        return result;
    }
    const bool take_over = crux_watchdog_hand_over_allowed() && crux_watchdog_zephyr_running();
    uint32_t set_ms;
    if (take_over && !crux_watchdog_zephyr_settings(&set_ms)) {
        return CRUX_ERR_IO;
    }
    const struct wdt_timeout_cfg cfg = {
        .window = {.min = 0, .max = timeout_ms}, .callback = NULL, .flags = WDT_FLAG_RESET_SOC};
    /* The pinned nxp,imx-wdog driver has exactly channel zero. Any other return is
     * uncertain installation; common code quarantines, never disables/retries. */
    if (wdt_install_timeout(device, &cfg) != 0) {
        return CRUX_ERR_IO;
    }
    if (wdt_setup(device, WDT_OPT_PAUSE_HALTED_BY_DBG) != 0) {
        return CRUX_ERR_IO;
    }
    if (!take_over) {
        return CRUX_OK;
    }
    /* A running counter keeps the bootloader's time until it is fed. */
    if (wdt_feed(device, 0) != 0) {
        return CRUX_ERR_IO;
    }
    return crux_watchdog_zephyr_settings(&set_ms) && set_ms == timeout_ms ? CRUX_OK : CRUX_ERR_IO;
}

crux_status_t crux_watchdog_impl_feed(void)
{
    const struct device *device = crux_watchdog_zephyr_device();
    crux_status_t result = watchdog_ready(device);
    if (result != CRUX_OK) {
        return result;
    }
    return wdt_feed(device, 0) == 0 ? CRUX_OK : CRUX_ERR_IO;
}

crux_status_t crux_system_reset_status(void)
{
    return CRUX_OK;
}

crux_status_t crux_system_impl_reset(void)
{
    /* Deferred logging keeps records for its thread, and a reset would lose them. Panic mode
     * writes every pending record out synchronously first, and keeps logging synchronous until the
     * reset. Minimal logging has no deferred records and no log_panic(). */
#if defined(CONFIG_LOG) && !defined(CONFIG_LOG_MODE_MINIMAL)
    log_panic();
#endif
    sys_reboot(SYS_REBOOT_COLD);
    /* Native declaration is nonreturning: no fabricated success result. */
}

bool crux_reset_cause_supported(void)
{
    return true;
}

static crux_status_t hwinfo_result(int result)
{
    if (result == 0) {
        return CRUX_OK;
    }
    return result == -ENOSYS || result == -ENOTSUP ? CRUX_ERR_NOT_SUPPORTED : CRUX_ERR_IO;
}

static uint32_t normalize(uint32_t raw)
{
    const struct {
        uint32_t native;
        uint32_t portable;
    } bits[] = {{RESET_POR, CRUX_RESET_CAUSE_POR},
                {RESET_PIN, CRUX_RESET_CAUSE_PIN},
                {RESET_SOFTWARE, CRUX_RESET_CAUSE_SOFTWARE},
                {RESET_WATCHDOG, CRUX_RESET_CAUSE_WATCHDOG},
                {RESET_DEBUG, CRUX_RESET_CAUSE_DEBUG},
                {RESET_CPU_LOCKUP, CRUX_RESET_CAUSE_CPU_LOCKUP},
                {RESET_HARDWARE, CRUX_RESET_CAUSE_HARDWARE},
                {RESET_SECURITY, CRUX_RESET_CAUSE_SECURITY},
                {RESET_USER, CRUX_RESET_CAUSE_USER},
                {RESET_TEMPERATURE, CRUX_RESET_CAUSE_TEMPERATURE}};
    uint32_t normalized = 0, known = 0;
    for (size_t i = 0; i < ARRAY_SIZE(bits); ++i) {
        known |= bits[i].native;
        if ((raw & bits[i].native) != 0) {
            normalized |= bits[i].portable;
        }
    }
    if ((raw & ~known) != 0) {
        normalized |= CRUX_RESET_CAUSE_OTHER;
    }
    return normalized;
}

crux_status_t crux_reset_cause_get(crux_reset_cause_t *out)
{
    uint32_t supported, causes;
    crux_status_t result = hwinfo_result(hwinfo_get_supported_reset_cause(&supported));
    if (result != CRUX_OK) {
        return result;
    }
    result = hwinfo_result(hwinfo_get_reset_cause(&causes));
    if (result != CRUX_OK) {
        return result;
    }
    if ((causes & ~supported) != 0) {
        return CRUX_ERR_IO;
    }
    *out = (crux_reset_cause_t){normalize(supported), normalize(causes)};
    return CRUX_OK;
}

crux_status_t crux_reset_cause_clear(void)
{
    return hwinfo_result(hwinfo_clear_reset_cause());
}
