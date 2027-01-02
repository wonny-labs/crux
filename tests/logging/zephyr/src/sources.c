/* SPDX-License-Identifier: Apache-2.0 */
/* What a product's composition does: it declares the tags of its own lines. */
#include <crux/logging_zephyr.h>

/* A common module name in products. It must not clash with the source app.other of Crux. */
LOG_MODULE_REGISTER(app, LOG_LEVEL_INF);

CRUX_LOG_SOURCE_DEFINE(valve);
/* The longest tag. */
CRUX_LOG_SOURCE_DEFINE(abcdefghijklmnopqrstuvwx);
