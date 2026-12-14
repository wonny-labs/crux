# SPDX-License-Identifier: Apache-2.0

# The measurement report of the base image (README.md): one source, built only when the
# measurement fragment turns CONFIG_CRUX_BASE_MEASUREMENT on.
if(CONFIG_CRUX_BASE_MEASUREMENT)
    zephyr_library()
    zephyr_library_sources(src/base_measurement.c)
endif()
