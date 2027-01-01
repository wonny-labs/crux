# SPDX-License-Identifier: Apache-2.0

# An image without Crux Logging, such as a driver test, has no target crux::logging_zephyr.
if(NOT CONFIG_CRUX_LOGGING)
  return()
endif()

# A library of this module, not a plain CMake library: Zephyr links it whole, so the linker keeps
# the records that nothing refers to.
zephyr_library_named(product_log_sources)
zephyr_library_sources(log_sources.c)
zephyr_library_link_libraries(crux::logging_zephyr)
zephyr_library_compile_options(-Wall -Wextra -Werror)
