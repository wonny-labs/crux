/* SPDX-License-Identifier: Apache-2.0 */
/* The reader of log_message.h. */
#include "log_message.h"

#include <crux/logging.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/logging/log_output.h>
#include <zephyr/sys/util.h>

/* One is enough: Zephyr's log thread calls the backends one after the other. */
static crux_log_stage_t stage;

static int write_stage(uint8_t *data, size_t length, void *context)
{
    ARG_UNUSED(context);
    crux_log_stage_append(&stage, data, length);
    return (int)length;
}

static uint8_t output_buffer[64];
LOG_OUTPUT_DEFINE(output, write_stage, output_buffer, sizeof(output_buffer));

/* When the message was logged. Zephyr stamps a message with a clock that depends on the system
 * (log_core_init() in subsys/logging/log_core.c), and this reads the same one. A product that calls
 * log_set_timestamp_func() gives messages a clock that this cannot know. */
static uint64_t message_up_ms(struct log_msg *message)
{
    uint32_t stamped = (uint32_t)log_msg_get_timestamp(message);
    uint32_t rate;
    uint32_t ticks;
    unsigned int key = irq_lock(); /* So that both clocks are read at the same moment. */
    int64_t now_ms = k_uptime_get();
    if (sys_clock_hw_cycles_per_sec() > 1000000) {
        rate = MSEC_PER_SEC;
        ticks = (uint32_t)now_ms;
    } else if (IS_ENABLED(CONFIG_LOG_TIMESTAMP_64BIT)) {
        rate = CONFIG_SYS_CLOCK_TICKS_PER_SEC;
        ticks = (uint32_t)sys_clock_tick_get();
    } else {
        rate = (uint32_t)sys_clock_hw_cycles_per_sec();
        ticks = k_cycle_get_32();
    }
    irq_unlock(key);
    return crux_log_record_up_ms((uint64_t)now_ms, ticks, stamped, rate);
}

bool crux_log_message_read(struct log_msg *message, uint8_t maximum_level,
                           crux_log_record_t *record, const char **text, size_t *length)
{
    /* printk text and LOG_RAW text have no level and no source of their own. */
    bool raw = log_msg_get_level(message) == LOG_LEVEL_INTERNAL_RAW_STRING;
    *record = (crux_log_record_t){
        .source = "printk",
        .level = raw ? (uint8_t)CRUX_LOG_INFO : log_msg_get_level(message),
    };
    if (record->level > maximum_level) {
        return false;
    }
    if (!raw) {
        int16_t source = log_msg_get_source_id(message);
        const char *name =
            source >= 0 ? log_source_name_get(log_msg_get_domain(message), (uint32_t)source) : NULL;
        record->source = name != NULL ? name : "unknown";
    }
    crux_log_stage_begin(&stage);
    log_output_msg_process(&output, message,
                           LOG_OUTPUT_FLAG_SKIP_SOURCE | LOG_OUTPUT_FLAG_CRLF_NONE);
    *length = crux_log_stage_finish_line(&stage);
    if (raw && *length == 0u) {
        return false; /* A line end on its own. */
    }
    *text = stage.bytes;
    record->up_ms = message_up_ms(message);
    return true;
}
