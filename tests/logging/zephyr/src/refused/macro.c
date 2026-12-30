/* SPDX-License-Identifier: Apache-2.0 */
/* A macro of this name would change the printed source to app.1. */
#include <crux/logging_zephyr.h>

#define lamp 1
CRUX_LOG_SOURCE_DEFINE(lamp);
