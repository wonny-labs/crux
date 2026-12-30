/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: the part of Zephyr, of MCUboot's log and of the vendor's common headers that MCUboot's
 * watchdog.c, Zephyr's driver for nxp,imx-wdog, the vendor's fsl_wdog.c and the hook of Crux use.
 * The test makes one file for each header that they include, and it only includes this one. The
 * registers of the watchdog are a variable of test_boot_watchdog.c.
 */
#pragma once

#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The vendor's device and common headers, for the register layout in the real PERI_WDOG.h */
#define __I volatile const
#define __O volatile
#define __IO volatile
#include <PERI_WDOG.h>
extern WDOG_Type registers;
#define WDOG_BASE_PTRS {&registers}
#define WDOG_IRQS {0}
#define WDOG_CLOCKS {0}
#define MSDK_REG_SECURE_ADDR(address) (address)
#define MSDK_REG_NONSECURE_ADDR(address) (address)
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#endif
typedef int IRQn_Type;
typedef int clock_ip_name_t;
static inline void CLOCK_EnableClock(clock_ip_name_t name)
{
    (void)name;
}
static inline uint32_t DisableGlobalIRQ(void)
{
    return 0;
}
/* The vendor's driver calls this right after it wrote the registers. WCR_IN_HARDWARE is what the
 * hardware then holds instead, for example because a field was written before. */
static inline void EnableGlobalIRQ(uint32_t mask)
{
    (void)mask;
#ifdef WCR_IN_HARDWARE
    registers.WCR = WCR_IN_HARDWARE;
#endif
}
static inline int EnableIRQ(IRQn_Type irq)
{
    return irq;
}

/* Zephyr: toolchain.h, sys/clock.h, logging/log.h. MCUboot: bootutil/bootutil_log.h */
#undef __weak
#define __weak __attribute__((weak))
#define MSEC_PER_SEC 1000U
#define LOG_MODULE_REGISTER(name) struct stand_in_log
#define LOG_ERR(...)
#define LOG_DBG(...)
#define BOOT_LOG_MODULE_DECLARE(name) struct stand_in_log
#define BOOT_LOG_ERR(...) (void)fprintf(stderr, __VA_ARGS__)
#define BOOT_LOG_INF(...)

/* Zephyr: devicetree.h. WATCHDOG_STATUS and _COMPATIBLE say what the alias watchdog0 has. */
#ifndef WATCHDOG_STATUS
#define WATCHDOG_STATUS 1
#endif
#ifndef WATCHDOG_COMPATIBLE
#define WATCHDOG_COMPATIBLE 1
#endif
#define DT_ALIAS(name) name
#define DT_NODE_HAS_STATUS(node, status) WATCHDOG_STATUS
#define DT_NODE_HAS_COMPAT(node, compatible) WATCHDOG_COMPATIBLE
#define DT_REG_ADDR(node) ((uintptr_t) & registers)
#define DT_INST_FOREACH_STATUS_OKAY(function)

/* Zephyr: device.h, sys/device_mmio.h, drivers/pinctrl.h */
struct device {
    const void *config;
    void *data;
};
extern const struct device watchdog;
#define DEVICE_DT_GET(node) (&watchdog)
#define DEVICE_API(class, name) const struct stand_in_api name
#define DEVICE_MMIO_NAMED_ROM(name) int name
#define DEVICE_MMIO_NAMED_RAM(name) int name
#define DEVICE_MMIO_NAMED_GET(device, name) (&registers)
#define DEVICE_MMIO_NAMED_MAP(device, name, flags)
#define PINCTRL_STATE_DEFAULT 0
struct pinctrl_dev_config;
#ifndef WATCHDOG_READY
#define WATCHDOG_READY 1
#endif
static inline bool device_is_ready(const struct device *device)
{
    return WATCHDOG_READY && (device != NULL);
}
static inline int pinctrl_apply_state(const struct pinctrl_dev_config *config, int state)
{
    (void)config;
    return state;
}

/* Zephyr: drivers/watchdog.h, with its values */
#define WDT_OPT_PAUSE_IN_SLEEP (1u << 0)
#define WDT_OPT_PAUSE_HALTED_BY_DBG (1u << 1)
#define WDT_FLAG_RESET_SOC (1u << 1)
typedef void (*wdt_callback_t)(const struct device *device, int channel);
struct wdt_timeout_cfg {
    struct {
        uint32_t min;
        uint32_t max;
    } window;
    wdt_callback_t callback;
    uint8_t flags;
};
struct stand_in_api {
    int (*setup)(const struct device *device, uint8_t options);
    int (*disable)(const struct device *device);
    int (*install_timeout)(const struct device *device, const struct wdt_timeout_cfg *config);
    int (*feed)(const struct device *device, int channel);
};
int wdt_install_timeout(const struct device *device, const struct wdt_timeout_cfg *config);
int wdt_setup(const struct device *device, uint8_t options);
int wdt_feed(const struct device *device, int channel);
