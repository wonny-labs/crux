/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_LOGGING_ZEPHYR_H
#define CRUX_LOGGING_ZEPHYR_H

/**
 * @file
 * @brief Zephyr log sources for the tags of a product's lines. A composition interface.
 *
 * Status: Experimental (ADR-0001 decision 4). A change is listed in the release notes.
 *
 * A line that crux_log_write() gets with a declared tag prints under the source app.<tag>, without
 * the tag in its text. A product reaches this header by linking crux::logging_zephyr, which a
 * native-free consumer check rejects: only its platform composition declares sources, and the code
 * that logs stays portable. See docs/logging-contract.md and docs/composition-interfaces.md.
 */

#include <crux/logging.h>

#include <zephyr/logging/log.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/sys/util.h>
#include <zephyr/toolchain.h>

/** A tag and its log source. CRUX_LOG_SOURCE_DEFINE() makes it. */
typedef struct {
    const char *tag;                    /**< The tag of crux_log_write(). */
    LOG_INSTANCE_PTR_DECLARE(instance); /**< The Zephyr log source of its lines. */
} crux_log_source_t;

/** @cond INTERNAL_HIDDEN */
#ifdef __cplusplus
#define CRUX_LOG_SOURCE_EXTERN extern "C"
#else
#define CRUX_LOG_SOURCE_EXTERN extern
#endif
/* The record of one tag. Its external linkage lets the linker refuse a second one with its symbol,
 * which the caller pastes from the name before a macro can change it. */
#define CRUX_LOG_SOURCE_RECORD(symbol, text, module, name)                                         \
    LOG_INSTANCE_REGISTER(module, name, LOG_LEVEL_DBG);                                            \
    CRUX_LOG_SOURCE_EXTERN const crux_log_source_t symbol;                                         \
    const TYPE_SECTION_ITERABLE(crux_log_source_t, symbol, crux_log_source,                        \
                                symbol) = {text, LOG_INSTANCE_PTR(module, name)}
/** @endcond */

/**
 * Give a tag the log source app.<tag>. At file scope, once per tag, in a source of the target app
 * or of a library that a Zephyr module declares: from another library the linker can leave the
 * record out, and the tag then prints as if it were not declared.
 *
 * The build fails for a tag that is declared twice, in C or C++, for one that names a source of
 * Crux's own, such as network, and for other: app.other is the source of the undeclared tags. The
 * records are constant, and no call is needed at start.
 *
 * @param name The tag, not quoted: 1 to CRUX_LOG_TAG_MAX characters of [A-Za-z0-9_], and not the
 *        name of a macro.
 */
#define CRUX_LOG_SOURCE_DEFINE(name)                                                               \
    BUILD_ASSERT(sizeof(#name) > 1 && sizeof(#name) <= CRUX_LOG_TAG_MAX + 1,                       \
                 "a log tag has 1 to 24 characters");                                              \
    BUILD_ASSERT(__builtin_strcmp("app." #name, STRINGIFY(app.name)) == 0,                         \
                 "a log tag must not be the name of a macro");                                     \
    CRUX_LOG_SOURCE_RECORD(crux_log_source_##name, #name, app, name)

#endif /* CRUX_LOGGING_ZEPHYR_H */
