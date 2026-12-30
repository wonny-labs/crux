/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: calls what MCUboot's main() calls at a start, and prints the registers of the
 * watchdog. ZEPHYR_DRIVER is the path of Zephyr's driver, included so that its functions can be
 * called.
 */
#include <stdio.h>

#include <watchdog.h>

#include ZEPHYR_DRIVER

WDOG_Type registers;
static struct mcux_wdog_data data;
const struct device watchdog = {.config = NULL, .data = &data};

int wdt_install_timeout(const struct device *device, const struct wdt_timeout_cfg *config)
{
    return mcux_wdog_api.install_timeout(device, config);
}

int wdt_setup(const struct device *device, uint8_t options)
{
    return mcux_wdog_api.setup(device, options);
}

int wdt_feed(const struct device *device, int channel)
{
    return mcux_wdog_api.feed(device, channel);
}

int main(void)
{
    /* The values after a reset. */
    registers.WCR = 0x0030;
    registers.WICR = 0x0004;
    registers.WMCR = 0x0001;
    MCUBOOT_WATCHDOG_SETUP();
    printf("WCR=%04x WICR=%04x WMCR=%04x", registers.WCR, registers.WICR, registers.WMCR);
    MCUBOOT_WATCHDOG_FEED();
    printf(" WSR=%04x\n", registers.WSR);
    (void)mcux_wdog_init;
    (void)mcux_wdog_isr;
    return 0;
}
