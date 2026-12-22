/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for the host tests only: what <crux/cli_zephyr.h>
 * needs to compile. No linker section is made, so a test gives the records itself. */
#ifndef STAND_IN_ITERABLE_SECTIONS_H
#define STAND_IN_ITERABLE_SECTIONS_H

#define TYPE_SECTION_ITERABLE(type, name, section, postfix) type name

#endif
