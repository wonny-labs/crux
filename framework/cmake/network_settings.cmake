# SPDX-License-Identifier: Apache-2.0

# What an image with the framework's network settings (CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS) must not
# set, checked at configuration time. The apply port removes every IPv4 address of the interface but the
# one it applies, so a server that is bound to another fixed address answers nobody, and says so nowhere.
# C cannot compare two strings at build time, and Kconfig would only leave the service out without a word.
function(crux_framework_network_settings_check)
    if("${CONFIG_NET_CONFIG_MY_IPV4_ADDR}" STREQUAL "")
        message(FATAL_ERROR "The network settings need a default address: set "
                            "CONFIG_NET_CONFIG_MY_IPV4_ADDR, or CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS=n")
    endif()
    if(CONFIG_CRUX_SSH AND NOT "${CONFIG_CRUX_SSH_BIND_ADDRESS}" STREQUAL "")
        message(FATAL_ERROR "SSH bound to one address stops answering when network settings change the "
                            "address: leave CONFIG_CRUX_SSH_BIND_ADDRESS empty, or set "
                            "CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS=n")
    endif()
    # Not for time synchronisation as a start prerequisite: its first query comes after the check of the
    # prerequisites, so it holds the application at the start with a static address too.
    if(CONFIG_CRUX_NETWORK_SETTINGS_DHCP AND CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK)
        message(FATAL_ERROR "With DHCP the application would not start until a server gives an address: "
                            "set CONFIG_CRUX_FRAMEWORK_PREREQUISITE_NETWORK=n, or "
                            "CONFIG_CRUX_NETWORK_SETTINGS_DHCP=n")
    endif()
    # The listener follows the applied address, but the certificate names CONFIG_CRUX_WEB_BIND_ADDRESS.
    if(CONFIG_CRUX_FRAMEWORK_MANAGEMENT AND
       NOT "${CONFIG_CRUX_WEB_BIND_ADDRESS}" STREQUAL "${CONFIG_NET_CONFIG_MY_IPV4_ADDR}")
        message(FATAL_ERROR "The certificate of web management names CONFIG_CRUX_WEB_BIND_ADDRESS "
                            "(${CONFIG_CRUX_WEB_BIND_ADDRESS}), which must be the default address of the "
                            "network settings, CONFIG_NET_CONFIG_MY_IPV4_ADDR "
                            "(${CONFIG_NET_CONFIG_MY_IPV4_ADDR})")
    endif()
endfunction()
