/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for the host tests only: what <crux/cli_zephyr.h>
 * needs to compile. No linker section is made, so a test gives the records itself. */
#ifndef STAND_IN_TOOLCHAIN_H
#define STAND_IN_TOOLCHAIN_H

#define BUILD_ASSERT(condition, message) _Static_assert((condition), message)

#endif
