/* SPDX-License-Identifier: Apache-2.0 */

/* The base image starts the controller framework with no application. The minimal image checks the
 * Crux Time clock through composition.c. */

#ifdef CONFIG_CRUX_FWK
#include <crux/fwk/framework.h>
#endif

#include "composition.h"

int main(void)
{
#ifdef CONFIG_CRUX_FWK
    return crux_fwk_start(NULL) == CRUX_FWK_OK ? 0 : -1;
#else
    return composition_start() == 0 ? 0 : -1;
#endif
}
