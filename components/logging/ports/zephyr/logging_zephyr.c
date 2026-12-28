/* SPDX-License-Identifier: Apache-2.0 */
#include "logging_binding.h"
#include "logging_port.h"
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

/* Any tag that is not in CRUX_LOG_SOURCES prints under this source as "tag: text". */
LOG_MODULE_REGISTER(crux_logging, LOG_LEVEL_DBG);

/* Crux's own tags, each printed as the instance source crux.<area> (docs/logging-contract.md).
 * tests/build/test_logging_sources.py keeps the list equal to the tags that Crux writes. */
#define CRUX_LOG_SOURCES(SOURCE)                                                                   \
    SOURCE("framework", framework)                                                                 \
    SOURCE("time", time)                                                                           \
    SOURCE("cli", cli)                                                                             \
    SOURCE("mgmt", mgmt)                                                                           \
    SOURCE("network", network)                                                                     \
    SOURCE("recovery", recovery)                                                                   \
    SOURCE("supervisor", supervisor)                                                               \
    SOURCE("ssh", ssh)                                                                             \
    SOURCE("update", update)                                                                       \
    SOURCE("crux.security", security)

#define CRUX_LOG_SOURCE_REGISTER(tag, area) LOG_INSTANCE_REGISTER(crux, area, LOG_LEVEL_DBG);
CRUX_LOG_SOURCES(CRUX_LOG_SOURCE_REGISTER)

struct crux_log_source {
    const char *tag;
    LOG_INSTANCE_PTR_DECLARE(instance);
};

#define CRUX_LOG_SOURCE_ENTRY(text, area)                                                          \
    {.tag = text, LOG_INSTANCE_PTR_INIT(instance, crux, area)},
static const struct crux_log_source sources[] = {CRUX_LOG_SOURCES(CRUX_LOG_SOURCE_ENTRY)};

static const struct crux_log_source *source_of(const char *tag)
{
    for (size_t i = 0; i < ARRAY_SIZE(sources); ++i) {
        if (strcmp(sources[i].tag, tag) == 0) {
            return &sources[i];
        }
    }
    return NULL;
}

bool crux_log_context_allowed(void)
{
    return !k_is_in_isr() && !k_is_pre_kernel();
}

crux_status_t crux_log_impl_write(crux_log_level_t level, const char *tag, const char *text)
{
    if (!device_is_ready(crux_log_zephyr_device())) {
        return CRUX_ERR_NOT_READY;
    }
    const struct crux_log_source *source = source_of(tag);
    /* Native deferred packaging copies these writable strings before return.
     * Its void submission API provides no per-record capacity acknowledgement. */
    switch (level) {
    case CRUX_LOG_ERROR:
        if (source != NULL) {
            LOG_INST_ERR(source->instance, "%s", text);
        } else {
            LOG_ERR("%s: %s", tag, text);
        }
        break;
    case CRUX_LOG_WARN:
        if (source != NULL) {
            LOG_INST_WRN(source->instance, "%s", text);
        } else {
            LOG_WRN("%s: %s", tag, text);
        }
        break;
    case CRUX_LOG_INFO:
        if (source != NULL) {
            LOG_INST_INF(source->instance, "%s", text);
        } else {
            LOG_INF("%s: %s", tag, text);
        }
        break;
    case CRUX_LOG_DEBUG:
        if (source != NULL) {
            LOG_INST_DBG(source->instance, "%s", text);
        } else {
            LOG_DBG("%s: %s", tag, text);
        }
        break;
    default:
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    return CRUX_OK;
}
