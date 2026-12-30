/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MCUboot starts the hardware watchdog of the devicetree alias watchdog0
 * (CONFIG_CRUX_BOOT_WATCHDOG). This replaces MCUboot's weak mcuboot_watchdog_setup(), so an image
 * with this file cannot have its own. MCUboot's mcuboot_watchdog_feed() stays: it feeds the same
 * watchdog through Zephyr's driver.
 *
 * The registers are set with the vendor's driver, because Zephyr's driver refuses more than 64.5 s:
 * wdt_mcux_imx_wdog.c of v4.5.0 compares the time in half seconds with 128. MCUboot then logs the
 * error and starts the image without a watchdog. The hardware counts 128 s.
 */
#include <watchdog.h>

#include <zephyr/devicetree.h>

#include <fsl_wdog.h>

#define BOOT_WATCHDOG DT_ALIAS(watchdog0)

#if !DT_NODE_HAS_STATUS(BOOT_WATCHDOG, okay)
#error "CONFIG_CRUX_BOOT_WATCHDOG needs the devicetree alias watchdog0, and its node enabled"
#elif !DT_NODE_HAS_COMPAT(BOOT_WATCHDOG, nxp_imx_wdog)
#error "CONFIG_CRUX_BOOT_WATCHDOG supports nxp,imx-wdog only"
#endif

void mcuboot_watchdog_setup(void)
{
    wdog_config_t config;

    WDOG_GetDefaultConfig(&config);
    /* In half seconds, and 0 is the first of them. The CMakeLists.txt here checks the range. */
    config.timeoutValue = CONFIG_BOOT_WATCHDOG_TIMEOUT_MS / 500 - 1;
    /* The three modes can be written once after a reset. Crux System sets the same ones. */
    config.workMode.enableWait = true;
    config.workMode.enableStop = true;
    config.workMode.enableDebug = false;
    config.interruptTimeValue = 0U;
    WDOG_Init((WDOG_Type *)DT_REG_ADDR(BOOT_WATCHDOG), &config);
}
