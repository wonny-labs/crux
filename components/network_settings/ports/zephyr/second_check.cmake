# SPDX-License-Identifier: Apache-2.0

# What an image with CONFIG_CRUX_NETWORK_SETTINGS_SECOND needs, checked at configuration time. Zephyr gives an
# IPv4 configuration to so many interfaces only, and one without it takes no address and says so nowhere. It uses the
# default router to pick an interface only with its route table. The first interface is Zephyr's default one, which has
# to stay the same while the device runs.
function(crux_network_settings_second_check)
  if(CONFIG_NET_IF_MAX_IPV4_COUNT LESS 2)
    message(FATAL_ERROR "Two interfaces with an address of their own: set CONFIG_NET_IF_MAX_IPV4_COUNT to 2 or "
                        "more, or CONFIG_CRUX_NETWORK_SETTINGS_SECOND=n")
  endif()
  if(CONFIG_NET_DEFAULT_IF_UP)
    message(FATAL_ERROR "Two interfaces with an address of their own: CONFIG_NET_DEFAULT_IF_UP=y makes the first "
                        "interface the one whose link is up, so it can change while the device runs. Choose another "
                        "CONFIG_NET_DEFAULT_IF_* option, or CONFIG_CRUX_NETWORK_SETTINGS_SECOND=n")
  endif()
  if(NOT CONFIG_NET_IPV4_ROUTE)
    message(FATAL_ERROR "Two interfaces with an address of their own: set CONFIG_NET_IPV4_NBR_CACHE=y "
                        "and CONFIG_NET_IPV4_ROUTE=y, so that a host outside both networks is reached through the "
                        "gateway, or CONFIG_CRUX_NETWORK_SETTINGS_SECOND=n")
  endif()
endfunction()
