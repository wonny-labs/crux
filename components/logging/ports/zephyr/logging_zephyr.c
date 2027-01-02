/* SPDX-License-Identifier: Apache-2.0 */
#include "logging_binding.h"
#include "logging_port.h"
#include <crux/logging_zephyr.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_LEVEL_SET(LOG_LEVEL_DBG);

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

#define CRUX_LOG_SOURCE_REGISTER(tag, area)                                                        \
    CRUX_LOG_SOURCE_RECORD(crux_log_source_##area, tag, crux, area);
CRUX_LOG_SOURCES(CRUX_LOG_SOURCE_REGISTER)

/* A tag without a source of its own prints under this one, app.other, as "tag: text". Its own tag
 * is empty, which crux_log_write() refuses, so no tag finds this record. As a record it also makes
 * the linker refuse a product that declares the tag other. */
CRUX_LOG_SOURCE_RECORD(crux_log_source_other, "", app, other);

/* These sources and those that a product declares are in one section (log_source.ld), and the
 * linker lets no two of them have one name. So a tag has at most one source. */
static const crux_log_source_t *source_of(const char *tag)
{
    TYPE_SECTION_FOREACH(const crux_log_source_t, crux_log_source, source)
    {
        if (strcmp(source->tag, tag) == 0) {
            return source;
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
    const crux_log_source_t *source = source_of(tag);
    /* Native deferred packaging copies these writable strings before return.
     * Its void submission API provides no per-record capacity acknowledgement. */
    switch (level) {
    case CRUX_LOG_ERROR:
        if (source != NULL) {
            LOG_INST_ERR(source->instance, "%s", text);
        } else {
            LOG_INST_ERR(crux_log_source_other.instance, "%s: %s", tag, text);
        }
        break;
    case CRUX_LOG_WARN:
        if (source != NULL) {
            LOG_INST_WRN(source->instance, "%s", text);
        } else {
            LOG_INST_WRN(crux_log_source_other.instance, "%s: %s", tag, text);
        }
        break;
    case CRUX_LOG_INFO:
        if (source != NULL) {
            LOG_INST_INF(source->instance, "%s", text);
        } else {
            LOG_INST_INF(crux_log_source_other.instance, "%s: %s", tag, text);
        }
        break;
    case CRUX_LOG_DEBUG:
        if (source != NULL) {
            LOG_INST_DBG(source->instance, "%s", text);
        } else {
            LOG_INST_DBG(crux_log_source_other.instance, "%s: %s", tag, text);
        }
        break;
    default:
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    return CRUX_OK;
}
