/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_SYSTEM_ZEPHYR_H
#define CRUX_SYSTEM_ZEPHYR_H
#include <stdbool.h>
#include <stdint.h>
#include <zephyr/device.h>
/* Composition-owned binding, not a public device or watchdog interface. */
const struct device *crux_watchdog_zephyr_device(void);
bool crux_watchdog_zephyr_running(void);
/* Of a running watchdog: the time it is set to, and whether the provider's start accepts the
 * settings that software cannot change until the next reset. They are those that it uses itself,
 * but the watchdog may also run on while a debugger stops the processor. */
bool crux_watchdog_zephyr_settings(uint32_t *timeout_ms);
#endif
