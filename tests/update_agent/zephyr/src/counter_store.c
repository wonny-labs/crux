/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A fake security counter store, two copies, and the corrupt-store report for the configuration
 * with CONFIG_CRUX_UPDATE_AGENT_COUNTER, which turns Crux's own report off
 * (CONFIG_CRUX_UPDATE_AGENT_COUNTER_REPORT) so that the suite counts the calls. RAM only: it keeps
 * its copies across the suite's simulated boots, as a non-volatile store would. It is not a
 * provider for a product; Crux has none yet.
 */
#include "suite.h"
#include "update_agent_port.h"

#include <zephyr/ztest.h>

static counter_store_state_t state[CRUX_UPDATE_PORT_COUNTER_COPIES];
static uint32_t value[CRUX_UPDATE_PORT_COUNTER_COPIES];
static size_t store_calls;
static size_t corrupt_calls;
static bool corrupt_recovered;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in suite.h
void counter_store_set(counter_store_state_t new_state, uint32_t new_value)
{
    for (uint32_t c = 0; c < CRUX_UPDATE_PORT_COUNTER_COPIES; c++) {
        state[c] = new_state;
        value[c] = new_value;
    }
    store_calls = 0;
    corrupt_calls = 0;
    corrupt_recovered = false;
}

counter_store_state_t counter_store_get(uint32_t *out)
{
    for (uint32_t c = 1; c < CRUX_UPDATE_PORT_COUNTER_COPIES; c++) {
        if (state[c] != state[0] || (state[0] == COUNTER_STORE_OK && value[c] != value[0])) {
            return COUNTER_STORE_MIXED;
        }
    }
    *out = value[0];
    return state[0];
}

size_t counter_store_calls(void)
{
    return store_calls;
}

size_t counter_store_corrupt_calls(void)
{
    return corrupt_calls;
}

bool counter_store_corrupt_recovered(void)
{
    return corrupt_recovered;
}

crux_update_port_counter_result_t crux_update_port_counter_load(uint32_t copy, uint32_t *out)
{
    if (copy >= CRUX_UPDATE_PORT_COUNTER_COPIES) {
        return CRUX_UPDATE_PORT_COUNTER_IO;
    }
    switch (state[copy]) {
    case COUNTER_STORE_OK:
        *out = value[copy];
        return CRUX_UPDATE_PORT_COUNTER_OK;
    case COUNTER_STORE_EMPTY:
        return CRUX_UPDATE_PORT_COUNTER_EMPTY;
    default:
        return CRUX_UPDATE_PORT_COUNTER_CORRUPT;
    }
}

bool crux_update_port_counter_store(uint32_t copy, uint32_t new_value)
{
    store_calls++;
    if (copy >= CRUX_UPDATE_PORT_COUNTER_COPIES ||
        (state[copy] == COUNTER_STORE_OK && new_value < value[copy])) {
        return false;
    }
    state[copy] = COUNTER_STORE_OK;
    value[copy] = new_value;
    return true;
}

void crux_update_port_counter_corrupt(bool recovered, uint32_t fallback)
{
    (void)fallback;
    corrupt_calls++;
    corrupt_recovered = recovered;
}

void crux_update_port_counter_unreadable(void)
{
    zassert_unreachable("no case of this suite has a copy that cannot be read");
}
