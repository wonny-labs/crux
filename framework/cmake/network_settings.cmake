# SPDX-License-Identifier: Apache-2.0

# What an image with the framework's network settings (CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS) must not
# set, checked at configuration time. The apply port removes every IPv4 address of the interface but the
# one it applies, so a server that is bound to another fixed address answers nobody, and says so nowhere.
# C cannot compare two strings at build time, and Kconfig would only leave the service out without a word.

# An IPv4 address in dotted form as a number, or an empty result for another text.
function(crux_framework_ipv4_number text result)
    set(${result} "" PARENT_SCOPE)
    set(byte "(0|[1-9][0-9]?[0-9]?)")
    if("${text}" MATCHES "^${byte}\\.${byte}\\.${byte}\\.${byte}$")
        set(number 0)
        foreach(value IN ITEMS ${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3} ${CMAKE_MATCH_4})
            if(value GREATER 255)
                return()
            endif()
            math(EXPR number "${number} * 256 + ${value}")
        endforeach()
        set(${result} "${number}" PARENT_SCOPE)
    endif()
endfunction()

# The second interface needs a default address in a network of its own.
function(crux_framework_network_second_check)
    set(symbol CONFIG_CRUX_FRAMEWORK_NETWORK_SECOND)
    crux_framework_ipv4_number("${${symbol}_ADDRESS}" second)
    crux_framework_ipv4_number("${${symbol}_NETMASK}" second_mask)
    crux_framework_ipv4_number("${CONFIG_NET_CONFIG_MY_IPV4_ADDR}" first)
    crux_framework_ipv4_number("${CONFIG_NET_CONFIG_MY_IPV4_NETMASK}" first_mask)
    if("${second}" STREQUAL "" OR "${second_mask}" STREQUAL "")
        message(FATAL_ERROR "The second network interface needs a default address: set ${symbol}_ADDRESS and "
                            "${symbol}_NETMASK, or CONFIG_CRUX_NETWORK_SETTINGS_SECOND=n")
    endif()
    if("${first}" STREQUAL "" OR "${first_mask}" STREQUAL "")
        return() # the framework refuses the first interface's default at the start
    endif()
    # Two networks overlap when the addresses agree under both masks.
    math(EXPR differ "(${first} ^ ${second}) & ${first_mask} & ${second_mask}")
    if(differ EQUAL 0)
        message(FATAL_ERROR "The two network interfaces need two networks: ${symbol}_ADDRESS "
                            "(${${symbol}_ADDRESS}) is in the network of CONFIG_NET_CONFIG_MY_IPV4_ADDR "
                            "(${CONFIG_NET_CONFIG_MY_IPV4_ADDR}), or the other way round")
    endif()
endfunction()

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
    if(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)
        crux_framework_network_second_check()
    endif()
endfunction()
