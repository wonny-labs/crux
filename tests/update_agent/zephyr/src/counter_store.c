/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A fake security counter store and corrupt-store report for the configuration with
 * CONFIG_CRUX_UPDATE_AGENT_COUNTER. RAM only: it keeps its value across the suite's simulated
 * boots, as a non-volatile store would. It is not a provider for a product; Crux has none yet.
 */
#include "suite.h"
#include "update_agent_port.h"

static counter_store_state_t state = COUNTER_STORE_EMPTY;
static uint32_t value;
static size_t store_calls;
static size_t corrupt_calls;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in suite.h
void counter_store_set(counter_store_state_t new_state, uint32_t new_value)
{
    state = new_state;
    value = new_value;
    store_calls = 0;
    corrupt_calls = 0;
}

counter_store_state_t counter_store_get(uint32_t *out)
{
    *out = value;
    return state;
}

size_t counter_store_calls(void)
{
    return store_calls;
}

size_t counter_store_corrupt_calls(void)
{
    return corrupt_calls;
}

crux_update_port_counter_result_t crux_update_port_counter_load(uint32_t *out)
{
    switch (state) {
    case COUNTER_STORE_OK:
        *out = value;
        return CRUX_UPDATE_PORT_COUNTER_OK;
    case COUNTER_STORE_EMPTY:
        return CRUX_UPDATE_PORT_COUNTER_EMPTY;
    default:
        return CRUX_UPDATE_PORT_COUNTER_CORRUPT;
    }
}

bool crux_update_port_counter_store(uint32_t new_value)
{
    store_calls++;
    if (state == COUNTER_STORE_OK && new_value < value) {
        return false;
    }
    state = COUNTER_STORE_OK;
    value = new_value;
    return true;
}

void crux_update_port_counter_corrupt(bool recovered, uint32_t fallback)
{
    (void)recovered;
    (void)fallback;
    corrupt_calls++;
}
