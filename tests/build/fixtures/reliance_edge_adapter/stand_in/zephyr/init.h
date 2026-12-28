/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name: the test calls the start function itself. */
#ifndef STAND_IN_INIT_H
#define STAND_IN_INIT_H

#define SYS_INIT(function, level, priority) int (*const stand_in_start)(void) = function

extern int (*const stand_in_start)(void);

#endif
