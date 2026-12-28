# SPDX-License-Identifier: Apache-2.0
# Build-local i.MX RT TRNG driver whose callers are serialised by a mutex; never modify the pinned Zephyr
# checkout. See patches/zephyr/README.md. It replaces exactly one entropy_mcux_trng.c in the entropy
# drivers' library.
get_filename_component(crux_trng_repo "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(crux_trng_original "${ZEPHYR_BASE}/drivers/entropy/entropy_mcux_trng.c")
set(crux_trng_generated "${CMAKE_CURRENT_BINARY_DIR}/crux-entropy-mcux-trng/entropy_mcux_trng.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${crux_trng_original}"
    "${crux_trng_repo}/patches/zephyr/entropy-mcux-trng-lock.patch"
    "${crux_trng_repo}/patches/zephyr/entropy-mcux-trng-lock-v4.4.2.patch"
    "${crux_trng_repo}/zephyr/prepare_entropy_mcux_trng.py")
execute_process(COMMAND ${PYTHON_EXECUTABLE}
    "${crux_trng_repo}/zephyr/prepare_entropy_mcux_trng.py"
    "${ZEPHYR_BASE}" "${crux_trng_generated}"
    COMMAND_ERROR_IS_FATAL ANY)
if(NOT TARGET drivers__entropy)
    message(FATAL_ERROR "Pinned entropy driver library is unavailable")
endif()
get_target_property(crux_trng_sources drivers__entropy SOURCES)
get_target_property(crux_trng_source_dir drivers__entropy SOURCE_DIR)
set(crux_trng_remaining "")
set(crux_trng_replaced 0)
foreach(crux_trng_source IN LISTS crux_trng_sources)
    get_filename_component(crux_trng_absolute "${crux_trng_source}" ABSOLUTE
        BASE_DIR "${crux_trng_source_dir}")
    if(crux_trng_absolute STREQUAL crux_trng_original)
        math(EXPR crux_trng_replaced "${crux_trng_replaced} + 1")
    else()
        list(APPEND crux_trng_remaining "${crux_trng_source}")
    endif()
endforeach()
if(NOT crux_trng_replaced EQUAL 1)
    message(FATAL_ERROR "Expected exactly one pinned TRNG driver source, found ${crux_trng_replaced}")
endif()
set_property(TARGET drivers__entropy PROPERTY SOURCES "${crux_trng_remaining}")
target_sources(drivers__entropy PRIVATE "${crux_trng_generated}")
# The copy includes no header from drivers/entropy, so it needs no extra include directory.
