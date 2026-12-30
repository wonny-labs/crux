/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update agent's report of the boot partitions' write protection, from the register of the eMMC
 * model to the line in the log. The kernel starts the drivers once in a run, so each state is an
 * image of its own (CONFIG_TEST_BOOT_WP_STATUS).
 */
#include "emmc_sim.h"
#include "image_state_port.h"

#include <crux/update_agent.h>
#include <crux/update_agent_key_port.h>
#include <string.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_backend.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/ztest.h>

#define BOOT_WP_STATUS 174U /* EXT_CSD byte */

static int leave_the_card_as_a_bootloader_does(void)
{
    emmc_sim_set_ext_csd(BOOT_WP_STATUS, CONFIG_TEST_BOOT_WP_STATUS);
    return 0;
}
SYS_INIT(leave_the_card_as_a_bootloader_does, POST_KERNEL, 0);

/* The composition: no bootloader runs on native_sim, and no image is checked here. */
bool crux_image_port_shared_data_get(crux_image_port_shared_data_t *out)
{
    *out = (crux_image_port_shared_data_t){
        .running_slot_present = true,
        .running_slot = 0,
        .mode = CRUX_IMAGE_PORT_MODE_RAM_LOAD,
        .bootloader_version_present = true,
        .bootloader_version = {2, 4, 0, 0},
    };
    return true;
}

bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length)
{
    ARG_UNUSED(key);
    ARG_UNUSED(length);
    return false;
}

bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length)
{
    ARG_UNUSED(key);
    ARG_UNUSED(length);
    return false;
}

/* The lines of the report's log source. */
static char text[256];
static size_t text_used;
static unsigned int lines;

static int collect(uint8_t *data, size_t length, void *context)
{
    ARG_UNUSED(context);
    size_t part = MIN(length, sizeof(text) - 1U - text_used);

    memcpy(&text[text_used], data, part);
    text_used += part;
    return (int)length;
}

static uint8_t output_buffer[64];
LOG_OUTPUT_DEFINE(output, collect, output_buffer, sizeof(output_buffer));

static void process(const struct log_backend *const backend, union log_msg_generic *message)
{
    ARG_UNUSED(backend);
    const void *source = log_msg_get_source(&message->log);

    if (source == NULL) {
        return;
    }
    const char *name =
        log_source_name_get(log_msg_get_domain(&message->log), log_const_source_id(source));

    if (name != NULL && strcmp(name, "crux_update_agent_boot") == 0) {
        lines++;
        zassert_equal(log_msg_get_level(&message->log), LOG_LEVEL_ERR);
        log_output_msg_process(&output, &message->log, 0U);
        log_output_flush(&output);
    }
}

static void ignore_panic(const struct log_backend *const backend)
{
    ARG_UNUSED(backend);
}

static const struct log_backend_api collecting_api = {.process = process, .panic = ignore_panic};
LOG_BACKEND_DEFINE(collecting_backend, collecting_api, true);

ZTEST(update_agent_boot_protection, test_a_missing_protection_is_reported_once_per_boot)
{
    static const crux_update_config_t config = {.header_size = 0x200U, .load_address = 0x80000000U};
    struct emmc_sim_stats before;
    struct emmc_sim_stats after;

    zassert_equal(lines, 0U, "a report before the agent starts");
    emmc_sim_get_stats(&before);
    crux_update_result_t first = crux_update_start(&config);

    emmc_sim_get_stats(&after);
    zassert_equal(after.ext_csd_reads, before.ext_csd_reads, "the start reads the register");
    zassert_equal(crux_update_start(&config), first, "the second start differs");

    switch (CONFIG_TEST_BOOT_WP_STATUS) {
    case 0x05:
        zassert_equal(lines, 0U, "reported: %s", text);
        break;
    case 0x01:
        zassert_equal(lines, 1U, "%u lines: %s", lines, text);
        zassert_not_null(strstr(text, "not protected"), "%s", text);
        break;
    default:
        zassert_equal(lines, 1U, "%u lines: %s", lines, text);
        zassert_not_null(strstr(text, "cannot be read"), "%s", text);
        break;
    }
}

ZTEST_SUITE(update_agent_boot_protection, NULL, NULL, NULL, NULL, NULL);
