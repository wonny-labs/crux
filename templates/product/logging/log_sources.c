/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The log sources of the product: one line for each tag that its code gives to crux_log_write().
 * A declared tag prints as its own Zephyr log source, "<inf> app.product: init". A tag that is
 * missing here still prints, as "<inf> app.other: pump: text". So does every
 * tag in a build without this Zephyr module (zephyr/module.yml).
 *
 * The header is a composition interface of Crux on Zephyr, so the declarations are here and the
 * sources in app/ stay free of Zephyr. A tag has 1 to 24 letters, digits or '_'.
 */

#include <crux/logging_zephyr.h>

CRUX_LOG_SOURCE_DEFINE(product);
