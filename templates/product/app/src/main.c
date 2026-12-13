/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The product's main(): it passes the product's descriptor (app.c) to the start function of the
 * framework, which starts the framework services and then calls the descriptor's entries on its
 * application thread. A product rarely changes this file; its own work goes into app.c.
 */

#include <crux/framework.h>

#include "app.h"

int main(void)
{
    return crux_framework_start(&product_app) == CRUX_FRAMEWORK_OK ? 0 : -1;
}
