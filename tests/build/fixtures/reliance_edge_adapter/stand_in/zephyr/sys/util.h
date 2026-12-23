/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name. */
#ifndef STAND_IN_UTIL_H
#define STAND_IN_UTIL_H

#define ARG_UNUSED(x) (void)(x)
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#define BUILD_ASSERT(condition, text) _Static_assert(condition, text)
#define STAND_IN_BARE(...) __VA_ARGS__
#define COND_CODE_1(flag, yes, no) STAND_IN_BARE yes

#endif
