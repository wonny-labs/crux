/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What MCUboot does when it finds no image to start (CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE). By
 * itself it stops, or waits in serial recovery without a limit. This is the image's boot_go_hook()
 * (CONFIG_BOOT_GO_HOOKS), which MCUboot calls in place of boot_go(). So an image with this file
 * cannot have its own.
 */
#include <bootutil/boot_hooks.h>
#include <bootutil/bootutil.h>
#include <bootutil/bootutil_log.h>
#include <bootutil/fault_injection_hardening.h>
#include <src/bootutil_priv.h>
#include <watchdog.h>

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#ifdef CONFIG_MCUBOOT_SERIAL
#include <zephyr/devicetree.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/retention/bootmode.h>

/* Without both, Zephyr can take a byte that a power-on left in the RAM for the boot mode, and one
 * value of it opens recovery. */
BUILD_ASSERT((DT_PROP_LEN_OR(DT_CHOSEN(zephyr_boot_mode), prefix, 0) > 0) &&
                 (DT_PROP_OR(DT_CHOSEN(zephyr_boot_mode), checksum, 0) > 0),
             "The chosen node zephyr,boot-mode needs a prefix and a checksum");

#define WAIT_SECONDS 1
#else
#define WAIT_SECONDS 10
#endif

BOOT_LOG_MODULE_DECLARE(mcuboot);

static void __attribute__((noreturn)) wait_and_restart(void)
{
    BOOT_LOG_WRN("No image starts, restarting in %d s", WAIT_SECONDS);
    for (int i = 0; i < WAIT_SECONDS; i++) {
        MCUBOOT_WATCHDOG_FEED();
#ifdef CONFIG_MULTITHREADING
        k_sleep(K_SECONDS(1));
#else
        k_busy_wait(1000000);
#endif
    }
    ZEPHYR_BOOT_LOG_STOP();
    sys_reboot(SYS_REBOOT_COLD);
}

#ifdef CONFIG_MCUBOOT_SERIAL
/* The end of a recovery session is a restart by software too, so each session is followed by one
 * new try. A driver that cannot tell counts as "yes": otherwise the unit would restart for ever and
 * never offer recovery. */
static bool restarted_by_software(void)
{
    uint32_t cause = 0;
    uint32_t supported = 0;

    if ((hwinfo_get_supported_reset_cause(&supported) != 0) ||
        ((supported & RESET_SOFTWARE) == 0) || (hwinfo_get_reset_cause(&cause) != 0)) {
        return true;
    }
    return (cause & RESET_SOFTWARE) != 0;
}
#endif

fih_ret boot_go_hook(struct boot_rsp *rsp)
{
    FIH_DECLARE(fih_rc, FIH_FAILURE);

#ifdef CONFIG_MCUBOOT_SERIAL
    /* A request for recovery: do not look for an image, because boot_go() would use up the one
     * trial of a new image that then does not run. MCUboot clears the request and opens the session
     * after this return. */
    if (bootmode_check(BOOT_MODE_TYPE_BOOTLOADER) == 1) {
        boot_set_image_data_in_nvm();
        FIH_RET(FIH_FAILURE);
    }
#endif

    FIH_CALL(boot_go, fih_rc, rsp);

#ifdef CONFIG_MCUBOOT_SERIAL
    /* From here only serial recovery checks images, and it must check what is in the slots and not
     * the copy that boot_go() left in the RAM. MCUboot says so itself only in boot_serial_start(),
     * which opens the sessions without a limit. */
    boot_set_image_data_in_nvm();
#endif

    if (FIH_EQ(fih_rc, FIH_SUCCESS)) {
        FIH_RET(fih_rc);
    }

#ifdef CONFIG_MCUBOOT_SERIAL
    if (restarted_by_software()) {
        /* With this request MCUboot opens the session with CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT.
         * If it cannot be stored, CONFIG_BOOT_SERIAL_NO_APPLICATION opens one without a limit. */
        if (bootmode_set(BOOT_MODE_TYPE_BOOTLOADER) != 0) {
            BOOT_LOG_ERR("The boot mode cannot be set, recovery has no time limit");
        }
        /* Not fih_rc: without hardening, "no image" has the value of FIH_BOOT_HOOK_REGULAR, and
         * MCUboot would call boot_go() again. */
        FIH_RET(FIH_FAILURE);
    }
#endif

    wait_and_restart();
}
