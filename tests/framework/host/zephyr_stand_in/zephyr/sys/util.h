/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for the host tests only: what <crux/cli_zephyr.h>
 * needs to compile. No linker section is made, so a test gives the records itself. */
#ifndef STAND_IN_UTIL_H
#define STAND_IN_UTIL_H

#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))

#endif
