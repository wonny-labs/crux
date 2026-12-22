/* SPDX-License-Identifier: Apache-2.0 */
/* Host stand-in for <zephyr/sys/util.h>: MIN only. */
#pragma once

#include <stdint.h>

#define MIN(a, b) (((a) < (b)) ? (a) : (b))
