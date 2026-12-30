/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: the part of Zephyr and of the vendor's common headers that the System provider, its
 * binding, Zephyr's driver for nxp,imx-wdog and the vendor's fsl_wdog.c use. The test makes one
 * file for each header that they include, and it only includes this one. test_hand_over.c holds the
 * registers and the model of the hardware behind them.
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
/* The vendor's driver calls this right after it wrote the registers. */
void hardware_takes_writes(void);
static inline void EnableGlobalIRQ(uint32_t mask)
{
    (void)mask;
    hardware_takes_writes();
}
static inline int EnableIRQ(IRQn_Type irq)
{
    return irq;
}

/* Zephyr: sys/util.h, toolchain.h, sys/clock.h, logging/log.h. A Kconfig option that is on is 1. */
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#endif
#define ARG_UNUSED(value) (void)(value)
#define STAND_IN_1 0,
#define STAND_IN_SECOND(ignored, value, ...) value
#define STAND_IN_PICK(comma_or_junk) STAND_IN_SECOND(comma_or_junk 1, 0, 0)
#define STAND_IN_PASTE(value) STAND_IN_PICK(STAND_IN_##value)
#define IS_ENABLED(option) STAND_IN_PASTE(option)
#define BUILD_ASSERT(condition, message) _Static_assert(condition, message)
#define MSEC_PER_SEC 1000U
#define LOG_MODULE_REGISTER(name) struct stand_in_log
#define LOG_ERR(...)
#define LOG_DBG(...)

/* Zephyr: devicetree.h. The alias crux-watchdog0 selects an enabled nxp,imx-wdog node. */
#define DT_ALIAS(name) name
#define DT_NODE_EXISTS(node) 1
#define DT_NODE_HAS_STATUS(node, status) 1
#define DT_NODE_HAS_COMPAT(node, compatible) 1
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
static inline bool device_is_ready(const struct device *device)
{
    return device != NULL;
}
static inline int pinctrl_apply_state(const struct pinctrl_dev_config *config, int state)
{
    (void)config;
    return state;
}

/* Zephyr: drivers/watchdog.h, with its values. There is no wdt_disable(): a provider that stops the
 * watchdog does not link. */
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

/* Zephyr: kernel.h, sys/reboot.h, drivers/hwinfo.h. One thread, and no reset cause. */
struct k_mutex {
    int unused;
};
#define K_MUTEX_DEFINE(name) static struct k_mutex name
#define K_FOREVER 0
static inline int k_mutex_lock(struct k_mutex *mutex, int timeout)
{
    (void)mutex;
    return timeout;
}
static inline int k_mutex_unlock(struct k_mutex *mutex)
{
    (void)mutex;
    return 0;
}
static inline bool k_is_pre_kernel(void)
{
    return false;
}
#define SYS_REBOOT_COLD 1
_Noreturn void sys_reboot(int type);
enum {
    RESET_PIN = 1,
    RESET_SOFTWARE = 2,
    RESET_POR = 8,
    RESET_WATCHDOG = 16,
    RESET_DEBUG = 32,
    RESET_SECURITY = 64,
    RESET_CPU_LOCKUP = 256,
    RESET_HARDWARE = 2048,
    RESET_USER = 4096,
    RESET_TEMPERATURE = 8192
};
static inline int hwinfo_get_reset_cause(uint32_t *cause)
{
    *cause = 0;
    return 0;
}
static inline int hwinfo_get_supported_reset_cause(uint32_t *supported)
{
    *supported = 0;
    return 0;
}
static inline int hwinfo_clear_reset_cause(void)
{
    return 0;
}
