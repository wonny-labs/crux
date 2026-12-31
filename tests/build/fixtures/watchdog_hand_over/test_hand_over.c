/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: a bootloader starts the watchdog, then the application asks Crux System for the state
 * and starts it. Prints the results, the registers and the counter. ZEPHYR_DRIVER is the path of
 * Zephyr's driver, included so that its functions can be called.
 *
 * The model of the hardware follows the reference manual of the i.MX RT1060 (Rev. 3, 57.6.1 and
 * 57.8.1): WDZST, WDBG, WDW and the interrupt register can be written once, WDE and WDT can be set
 * only, and the counter takes the time when the watchdog is enabled and at each service, not when
 * the time is written. It is not a board result.
 */
#include <crux/system.h>
#include <stdlib.h>

#include ZEPHYR_DRIVER

WDOG_Type registers;
static struct mcux_wdog_data data;
const struct device watchdog = {.config = NULL, .data = &data};

enum {
    ONCE = WDOG_WCR_WDZST_MASK | WDOG_WCR_WDBG_MASK | WDOG_WCR_WDW_MASK,
    SET_ONLY = WDOG_WCR_WDE_MASK | WDOG_WCR_WDT_MASK
};
/* After a reset */
static uint16_t control = 0x0030, interrupt = 0x0004;
static bool written, time_is_stuck;
static unsigned services;
static int counter = -1; /* off; else the time it counts down from, as WCR.WT */

void hardware_takes_writes(void)
{
    uint16_t value = registers.WCR;

    if (written) {
        value = (uint16_t)((value & ~ONCE) | (control & ONCE));
    }
    value |= control & SET_ONLY;
    if (time_is_stuck) {
        value = (uint16_t)((value & ~WDOG_WCR_WT_MASK) | (control & WDOG_WCR_WT_MASK));
    }
    if (value != control) {
        const bool enabled = (value & ~control & WDOG_WCR_WDE_MASK) != 0;

        interrupt = written ? interrupt : registers.WICR;
        written = true;
        control = value;
        counter = enabled ? value >> WDOG_WCR_WT_SHIFT : counter;
    }
    if (registers.WSR == 0xAAAA) { /* the second half of the service sequence */
        counter = control >> WDOG_WCR_WT_SHIFT;
        registers.WSR = 0;
        services++;
    }
    registers.WCR = control;
    registers.WICR = interrupt;
}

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

_Noreturn void sys_reboot(int type)
{
    exit(type);
}

bool crux_is_in_isr(void)
{
    return false;
}

/* mcuboot_watchdog_setup() in boot/zephyr/watchdog.c of MCUboot, with a time of 60 s. The
 * bootloader is another image, so the application's driver starts with its own data. */
static void mcuboot_starts_it(void)
{
    const struct wdt_timeout_cfg config = {.window = {.min = 0, .max = 60000},
                                           .flags = WDT_FLAG_RESET_SOC};

    assert(wdt_install_timeout(&watchdog, &config) == 0);
    assert(wdt_setup(&watchdog, 0) == 0);
    data = (struct mcux_wdog_data){0};
    printf("boot=%04x ", registers.WCR);
}

/* test <WCR of the bootloader, 0, or mcuboot> <WICR of the bootloader> <timeout in ms> [stuck] */
int main(int argc, char **argv)
{
    assert(argc >= 4);
    registers.WCR = control;
    registers.WICR = interrupt;
    if (strcmp(argv[1], "mcuboot") == 0) {
        mcuboot_starts_it();
    } else if (strtoul(argv[1], NULL, 16) != 0) {
        registers.WCR = (uint16_t)strtoul(argv[1], NULL, 16);
        registers.WICR = (uint16_t)strtoul(argv[2], NULL, 16);
        hardware_takes_writes();
    }
    time_is_stuck = argc > 4;

    crux_system_status_t status;
    crux_watchdog_t token = {42};
    assert(crux_system_status_get(&status) == CRUX_OK);
    printf("before=%d", (int)status.watchdog_state);
    printf(" start=%d", (int)crux_watchdog_start((uint32_t)strtoul(argv[3], NULL, 10), &token));
    assert(crux_system_status_get(&status) == CRUX_OK);
    printf(" state=%d timeout=%u token=%u WCR=%04x counter=%d services=%u\n",
           (int)status.watchdog_state, (unsigned)status.watchdog_timeout_ms,
           (unsigned)token.reserved, registers.WCR, counter, services);
    (void)mcux_wdog_init;
    (void)mcux_wdog_isr;
    return 0;
}
