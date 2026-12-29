# SPDX-License-Identifier: Apache-2.0

# What an image with CONFIG_CRUX_NETWORK_SETTINGS_DHCP must not set, checked at configuration time. DHCP is
# not authenticated (RFC 2131, section 7), so a lease may set the address, the netmask and the gateway, and
# no server that the device then trusts.
function(crux_network_settings_dhcp_check)
  foreach(option NET_DHCPV4_OPTION_NTP_SERVER NET_DHCPV4_OPTION_DNS_ADDRESS LOG_BACKEND_NET_USE_DHCPV4_OPTION)
    if(CONFIG_${option})
      message(FATAL_ERROR "A DHCP server is not authenticated and must not choose a server for the device: set "
                          "CONFIG_${option}=n, or CONFIG_CRUX_NETWORK_SETTINGS_DHCP=n")
    endif()
  endforeach()
  if(CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT LESS 2)
    message(FATAL_ERROR "A connection keeps the place of an address that a new lease replaces: set "
                        "CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT to 2 or more")
  endif()
endfunction()
