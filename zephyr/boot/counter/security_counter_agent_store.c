/* SPDX-License-Identifier: Apache-2.0 */
/*
 * MCUboot's security counter functions (bootutil/security_cnt.h) over the update agent's counter
 * store: MCUboot refuses an image whose counter is below the stored minimum that the agent keeps
 * (docs/update-agent-contract.md, "MCUboot's own check"). For the bootloader image only.
 *
 * - It only reads. MCUboot 2.5.2 with RAM load and revert raises the counter at the first start of
 *   a new image, before the image is confirmed, and the previous image could then not start again.
 *   The agent raises the stored minimum after the confirm, so the raise here does nothing.
 *   Temporary: MCUboot commit 1e2f3408, after 2.5.2, moves its raise behind the confirm.
 * - A damaged or unreadable copy is logged, and so is a store without a valid copy. None of these
 *   stops the start. Whoever can damage the store can also write a valid one, so a stop would add
 *   no protection and one more way to a unit that does not start.
 */
#include "update_agent_port.h"

#include <bootutil/security_cnt.h>

#include <zephyr/logging/log.h>

#include <stdbool.h>
#include <stdint.h>

LOG_MODULE_REGISTER(crux_boot_counter, LOG_LEVEL_WRN);

static const char *state_name(crux_update_port_counter_result_t state)
{
    switch (state) {
    case CRUX_UPDATE_PORT_COUNTER_OK:
        return "valid";
    case CRUX_UPDATE_PORT_COUNTER_EMPTY:
        return "empty";
    case CRUX_UPDATE_PORT_COUNTER_CORRUPT:
        return "damaged";
    default:
        return "unreadable";
    }
}

fih_ret boot_nv_security_counter_init(void)
{
    FIH_RET(FIH_SUCCESS);
}

/* The higher valid copy, or 0, which refuses no image, when no copy is valid. The build allows one
 * image only, so there is one stored minimum. */
fih_ret boot_nv_security_counter_get(uint32_t image_id, fih_int *security_cnt)
{
    (void)image_id;
    crux_update_port_counter_result_t state[CRUX_UPDATE_PORT_COUNTER_COPIES];
    uint32_t minimum = 0;
    bool valid = false;
    bool unusable = false;
    for (uint32_t copy = 0; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
        uint32_t value = 0;
        state[copy] = crux_update_port_counter_load(copy, &value);
        if (state[copy] == CRUX_UPDATE_PORT_COUNTER_OK) {
            valid = true;
            minimum = value > minimum ? value : minimum;
        } else if (state[copy] != CRUX_UPDATE_PORT_COUNTER_EMPTY) {
            unusable = true;
        }
    }
    if (!valid) {
        LOG_WRN("no stored minimum (copy 0 %s, copy 1 %s): no image is refused for its counter",
                state_name(state[0]), state_name(state[1]));
    } else if (unusable) {
        LOG_WRN("only one copy of the stored minimum counts (copy 0 %s, copy 1 %s)",
                state_name(state[0]), state_name(state[1]));
    }
    *security_cnt = fih_int_encode((int)minimum);
    FIH_RET(FIH_SUCCESS);
}

int32_t boot_nv_security_counter_update(uint32_t image_id, uint32_t img_security_cnt)
{
    (void)image_id;
    (void)img_security_cnt;
    return 0;
}

fih_ret boot_nv_security_counter_is_update_possible(uint32_t image_id, uint32_t img_security_cnt)
{
    (void)image_id;
    (void)img_security_cnt;
    FIH_RET(FIH_SUCCESS);
}
