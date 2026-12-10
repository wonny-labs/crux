/* The two-copy security counter store. See update_agent_counter_store.h. */
#include "update_agent_counter_store.h"

void update_counter_record_encode(uint32_t copy, uint32_t slot, uint32_t sequence,
                                  uint32_t counter, uint8_t out[UPDATE_COUNTER_RECORD_SIZE])
{
    (void)copy;
    (void)slot;
    (void)sequence;
    (void)counter;
    (void)out;
}

bool update_counter_record_decode(const uint8_t bytes[UPDATE_COUNTER_RECORD_SIZE], uint32_t copy,
                                  uint32_t slot, uint32_t *sequence, uint32_t *counter)
{
    (void)bytes;
    (void)copy;
    (void)slot;
    (void)sequence;
    (void)counter;
    return false;
}

bool update_counter_slot_offset(const update_counter_medium_t *medium, uint32_t copy,
                                uint32_t slot, uint32_t *offset)
{
    (void)medium;
    (void)copy;
    (void)slot;
    (void)offset;
    return false;
}

crux_update_port_counter_result_t update_counter_store_load(const update_counter_medium_t *medium,
                                                            uint32_t copy, uint32_t *value)
{
    (void)medium;
    (void)copy;
    (void)value;
    return CRUX_UPDATE_PORT_COUNTER_IO;
}

bool update_counter_store_store(const update_counter_medium_t *medium, uint32_t copy,
                                uint32_t value)
{
    (void)medium;
    (void)copy;
    (void)value;
    return false;
}
