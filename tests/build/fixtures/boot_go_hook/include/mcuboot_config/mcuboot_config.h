/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: MCUboot's own mapping from Kconfig to its options. The RAM of the test is found as in
 * MCUboot's simulator (__BOOTSIM__), so the two addresses of the target do not apply.
 */
#pragma once

#include_next <mcuboot_config/mcuboot_config.h>

#undef IMAGE_EXECUTABLE_RAM_START
#undef IMAGE_EXECUTABLE_RAM_SIZE
