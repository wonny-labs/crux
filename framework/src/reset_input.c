/* SPDX-License-Identifier: Apache-2.0 */

#include "reset_input.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <crux/framework.h>
#include <crux/logging.h>

#include "reset_hold.h"
#include "reset_port.h"
#include "reset_record.h"

#define LOG_TAG "framework"

static crux_framework_reset_input_t input;
static bool given;
static bool stepped; /* the step has begun: an input given now would never be read */
static bool wanted;  /* the person asked for the reset, and nothing was done for it yet */

static void say(crux_log_level_t level, const char *text)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

static void show(crux_framework_reset_input_stage_t stage)
{
    input.show(stage, input.user_data);
}

crux_framework_status_t
crux_framework_reset_input_set(const crux_framework_reset_input_t *reset_input)
{
    if (reset_input == NULL || reset_input->active == NULL || reset_input->show == NULL) {
        return CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR;
    }
    if (given || stepped) {
        return CRUX_FRAMEWORK_ERR_ALREADY_STARTED;
    }
    input = *reset_input;
    given = true;
    return CRUX_FRAMEWORK_OK;
}

/* A new state of the hold rule, for the indicator and the console. */
static void show_hold(reset_hold_state_t state)
{
    char text[CRUX_LOG_TEXT_MAX];

    switch (state) {
    case RESET_HOLD_HOLDING:
        show(CRUX_FRAMEWORK_RESET_INPUT_HOLDING);
        (void)snprintf(text, sizeof text,
                       "reset input active: hold it for %u s to erase the device",
                       (unsigned)CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S);
        say(CRUX_LOG_WARN, text);
        break;
    case RESET_HOLD_RELEASE:
        show(CRUX_FRAMEWORK_RESET_INPUT_RELEASE);
        (void)snprintf(text, sizeof text, "release the reset input now, within %u s",
                       (unsigned)(RESET_HOLD_RELEASE_MS / 1000u));
        say(CRUX_LOG_WARN, text);
        break;
    case RESET_HOLD_CANCELLED:
        show(CRUX_FRAMEWORK_RESET_INPUT_CANCELLED);
        say(CRUX_LOG_WARN, "reset input released too early or too late: nothing changed");
        break;
    default:
        break;
    }
}

/* Read the input until the hold rule ends. */
static reset_hold_state_t read_input(void)
{
    reset_hold_t hold;
    reset_hold_state_t state = RESET_HOLD_WAITING;

    crux_framework_reset_hold_init(&hold, (uint32_t)CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S *
                                              1000u);
    while (state < RESET_HOLD_IDLE) {
        const bool active = input.active(input.user_data);
        const reset_hold_state_t next =
            crux_framework_reset_hold_step(&hold, crux_framework_reset_port_uptime(), active);

        if (next != state) {
            state = next;
            show_hold(state);
        }
        if (state < RESET_HOLD_IDLE) {
            crux_framework_reset_port_msleep(RESET_HOLD_SAMPLE_MS);
        }
    }
    return state;
}

int crux_framework_reset_input_step(void)
{
    stepped = true;
    if (!given) {
        say(CRUX_LOG_ERROR, "reset input: the product gave no input "
                            "(crux_framework_reset_input_set)");
        return -1;
    }
    if (crux_framework_reset_verdict() != RESET_VERDICT_CLOSED) {
        /* The volume stays unmounted in this start, so there is nothing that a reset could do. */
        show(CRUX_FRAMEWORK_RESET_INPUT_FAILED);
        say(CRUX_LOG_ERROR, "reset input ignored: the reset record does not allow a reset");
        return 0;
    }
    if (read_input() != RESET_HOLD_REQUESTED) {
        return 0;
    }
    wanted = true;
    show(CRUX_FRAMEWORK_RESET_INPUT_ERASING);
    say(CRUX_LOG_WARN, "factory reset by the reset input: do not remove the power");
    if (!crux_framework_reset_begin(RESET_SOURCE_INPUT)) {
        say(CRUX_LOG_ERROR, "factory reset: its start is not recorded, it goes on");
    }
    return 0;
}

/* The end of a reset, in the record and on the indicator. */
static void end(reset_result_t result, reset_method_t method)
{
    if (!crux_framework_reset_end(result, method)) {
        say(CRUX_LOG_ERROR, "factory reset: its result is not recorded");
    }
    show(result == RESET_RESULT_DONE ? CRUX_FRAMEWORK_RESET_INPUT_DONE
                                     : CRUX_FRAMEWORK_RESET_INPUT_FAILED);
}

bool crux_framework_reset_input_store(const reset_input_port_t *port, bool store_usable)
{
    if (!wanted) {
        return true;
    }
    wanted = false;
    if (!store_usable && port->prepared_identity) {
        end(RESET_RESULT_FAILED, RESET_METHOD_NONE);
        say(CRUX_LOG_ERROR, "factory reset: nothing removed, the credential store is not usable: "
                            "restart, prepare the device if it stays");
        return true;
    }
    const bool ram = port->erase_ram();
    const bool volume = port->erase_volume(!store_usable);
    const bool done = ram && volume;

    end(done ? RESET_RESULT_DONE : RESET_RESULT_FAILED,
        store_usable ? RESET_METHOD_ACCOUNTS : RESET_METHOD_STORE);
    say(done ? CRUX_LOG_WARN : CRUX_LOG_ERROR,
        done ? "factory reset by the reset input done" : "factory reset failed, repeat it");
    port->restart();
    say(CRUX_LOG_ERROR, "factory reset: restart refused, switch the device off and on");
    return false;
}

void crux_framework_reset_input_close(void)
{
    if (wanted) {
        wanted = false;
        end(RESET_RESULT_FAILED, RESET_METHOD_NONE);
        say(CRUX_LOG_ERROR, "factory reset: nothing removed, the volume is not usable: restart, "
                            "prepare the device if it stays");
    }
}
