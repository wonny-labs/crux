/* SPDX-License-Identifier: Apache-2.0 */
/* The check macro of the file log's Host suites. */
#ifndef CRUX_LOG_FILE_TEST_CHECK_H
#define CRUX_LOG_FILE_TEST_CHECK_H

#include <stdio.h>

static unsigned checks, failures;

#define CHECK(expression)                                                                          \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(expression)) {                                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expression);                           \
            ++failures;                                                                            \
        }                                                                                          \
    } while (0)

#endif
