# SPDX-License-Identifier: Apache-2.0
# The file log (CONFIG_CRUX_LOG_FILE, Experimental): crux::log_file. It is Zephyr only, because it is a
# backend of Zephyr's logging; its portable part is tested on the Host (tests/logging/file).
#
# Kconfig cannot refuse these: each would make the times in the files wrong or the queue pointless.
if(NOT CONFIG_LOG_MODE_DEFERRED OR NOT CONFIG_LOG_PROCESS_THREAD)
    message(FATAL_ERROR "CONFIG_CRUX_LOG_FILE needs CONFIG_LOG_MODE_DEFERRED=y and CONFIG_LOG_PROCESS_THREAD=y")
endif()
if(CONFIG_LOG_TIMESTAMP_USE_REALTIME)
    message(FATAL_ERROR "CONFIG_CRUX_LOG_FILE refuses CONFIG_LOG_TIMESTAMP_USE_REALTIME=y: it needs the time "
                        "since the start of the system, and adds the wall time itself")
endif()
# The File service keeps three transfers and two listings open, and the file log needs a handle and a
# listing of its own next to the one that Access may take.
if(CONFIG_CRUX_FILE_SERVICE AND (CONFIG_CRUX_FILE_POOL_SIZE LESS 5 OR CONFIG_CRUX_FILE_DIR_POOL_SIZE LESS 3))
    message(FATAL_ERROR "CONFIG_CRUX_LOG_FILE with CONFIG_CRUX_FILE_SERVICE needs CONFIG_CRUX_FILE_POOL_SIZE "
                        "of at least 5 and CONFIG_CRUX_FILE_DIR_POOL_SIZE of at least 3, which are the "
                        "defaults: remove the lower values from the image's configuration")
endif()

add_library(crux_log_file INTERFACE)
add_library(crux::log_file ALIAS crux_log_file)
# <crux/log_file.h> is beside <crux/logging.h>, in the include directory of crux::logging.
target_link_libraries(crux_log_file INTERFACE crux::base crux::logging crux::file)

add_library(crux_log_file_zephyr STATIC ../../src/log_file_core.c ../../src/log_file_ring.c
    log_file_zephyr.c)
# The core uses the types of Crux Time also in an image without CONFIG_CRUX_TIME, which has no crux::time.
target_include_directories(crux_log_file_zephyr PRIVATE ../../src ../../../src ../../../ports/zephyr
    ../../../../file/src ../../../../time/include)
target_link_libraries(crux_log_file_zephyr PRIVATE crux_log_file zephyr_interface)
if(CONFIG_CRUX_TIME)
    target_link_libraries(crux_log_file_zephyr PRIVATE crux::time)
endif()
target_compile_options(crux_log_file_zephyr PRIVATE -Wall -Wextra -Werror)
zephyr_append_cmake_library(crux_log_file_zephyr)
