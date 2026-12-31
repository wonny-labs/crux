# SPDX-License-Identifier: Apache-2.0
# The remote syslog output (CONFIG_CRUX_SYSLOG, Experimental): crux::syslog. It is Zephyr only, because it is a
# backend of Zephyr's logging; its portable part is tested on the Host (tests/logging/syslog).
#
# Kconfig cannot refuse these: each would make the times of the messages wrong or the queue pointless.
if(NOT CONFIG_LOG_MODE_DEFERRED OR NOT CONFIG_LOG_PROCESS_THREAD)
    message(FATAL_ERROR "CONFIG_CRUX_SYSLOG needs CONFIG_LOG_MODE_DEFERRED=y and CONFIG_LOG_PROCESS_THREAD=y")
endif()
if(CONFIG_LOG_TIMESTAMP_USE_REALTIME)
    message(FATAL_ERROR "CONFIG_CRUX_SYSLOG refuses CONFIG_LOG_TIMESTAMP_USE_REALTIME=y: it needs the time "
                        "since the start of the system, and adds the wall time itself")
endif()
# No image sends its log in clear text, or nowhere, by mistake. A test brings a transport of its own.
if(NOT CONFIG_CRUX_SYSLOG_TRANSPORT_WOLFSSL AND NOT CONFIG_ZTEST)
    if(CONFIG_WOLFSSL_CRYPTO_ONLY)
        message(FATAL_ERROR "CONFIG_CRUX_SYSLOG needs a TLS transport, and its only one uses the TLS layer of "
                            "wolfSSL, which CONFIG_WOLFSSL_CRYPTO_ONLY=y removes: leave CONFIG_CRUX_SYSLOG off in "
                            "this image")
    endif()
    message(FATAL_ERROR "CONFIG_CRUX_SYSLOG needs a TLS transport: CONFIG_CRUX_SYSLOG_TRANSPORT_WOLFSSL, which "
                        "needs CONFIG_WOLFSSL from the crux-secure-management west group and CONFIG_CRUX_TIME")
endif()

add_library(crux_syslog INTERFACE)
add_library(crux::syslog ALIAS crux_syslog)
# <crux/syslog.h> is beside <crux/logging.h>, in the include directory of crux::logging.
target_link_libraries(crux_syslog INTERFACE crux::base crux::logging)

add_library(crux_syslog_zephyr STATIC ../../src/syslog_core.c ../../src/syslog_format.c syslog_zephyr.c)
if(CONFIG_CRUX_SYSLOG_TRANSPORT_WOLFSSL)
    target_sources(crux_syslog_zephyr PRIVATE syslog_tls_wolfssl.c)
    target_link_libraries(crux_syslog_zephyr PRIVATE wolfSSL)
endif()
# The core uses the types of Crux Time also in an image without CONFIG_CRUX_TIME, which has no crux::time.
target_include_directories(crux_syslog_zephyr PRIVATE ../../src ../../../src ../../../ports/zephyr
    ../../../../time/include)
target_link_libraries(crux_syslog_zephyr PRIVATE crux_syslog zephyr_interface)
if(CONFIG_CRUX_TIME)
    target_link_libraries(crux_syslog_zephyr PRIVATE crux::time)
endif()
target_compile_options(crux_syslog_zephyr PRIVATE -Wall -Wextra -Werror)
zephyr_append_cmake_library(crux_syslog_zephyr)
