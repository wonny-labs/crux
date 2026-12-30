/* SPDX-License-Identifier: Apache-2.0 */
/* Host stand-in for Zephyr's log: the suite records each warning. */
#ifndef CRUX_TEST_ZEPHYR_LOG_H
#define CRUX_TEST_ZEPHYR_LOG_H

#define LOG_LEVEL_WRN 2
#define LOG_MODULE_REGISTER(name, level) _Static_assert((level) == LOG_LEVEL_WRN, #name)

void log_warning(const char *format, ...) __attribute__((format(printf, 1, 2)));

#define LOG_WRN(...) log_warning(__VA_ARGS__)

#endif /* CRUX_TEST_ZEPHYR_LOG_H */
