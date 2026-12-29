# SPDX-License-Identifier: Apache-2.0

# What an image with CONFIG_CRUX_NETIF_RECEIVE_LIMIT must set, checked at configuration time. The limit holds
# while the network receive thread, which gives the packets back to the driver, waits for the threads above it.
# zephyr/Kconfig has the values as defaults. With others the option would protect nothing and not say so.
function(crux_netif_receive_limit_check)
  foreach(option NET_TC_THREAD_PREEMPTIVE NET_TC_THREAD_PRIO_CUSTOM)
    if(NOT CONFIG_${option})
      message(FATAL_ERROR "The network receive thread must run below the threads that go on during a flood: set "
                          "CONFIG_${option}=y, or CONFIG_CRUX_NETIF_RECEIVE_LIMIT=n")
    endif()
  endforeach()
  # Without a receive thread the driver's thread runs the network stack. With several, or with the shortcut for
  # high priority, the driver's thread drops or handles frames and gets their packets back at once.
  if(NOT CONFIG_NET_TC_RX_COUNT EQUAL 1)
    message(FATAL_ERROR "The receive limit needs one network receive thread: set CONFIG_NET_TC_RX_COUNT=1")
  endif()
  if(CONFIG_NET_TC_RX_SKIP_FOR_HIGH_PRIO)
    message(FATAL_ERROR "The receive limit needs every frame on the network receive thread: set "
                        "CONFIG_NET_TC_RX_SKIP_FOR_HIGH_PRIO=n")
  endif()
  # Zephyr uses the number as it is, and a negative one makes a cooperative thread.
  if(CONFIG_NET_TC_RX_THREAD_BASE_PRIO LESS 0)
    message(FATAL_ERROR "CONFIG_NET_TC_RX_THREAD_BASE_PRIO must be 0 or more: a thread with a negative priority runs "
                        "before the threads that go on during a flood")
  endif()
  if(NOT CONFIG_NET_TC_RX_THREAD_BASE_PRIO LESS CONFIG_NUM_PREEMPT_PRIORITIES)
    message(FATAL_ERROR "CONFIG_NET_TC_RX_THREAD_BASE_PRIO must be below CONFIG_NUM_PREEMPT_PRIORITIES, which is "
                        "the priority of the idle thread")
  endif()
  # The custom priority that the limit needs also applies to Zephyr's transmit threads. The first has the base
  # priority and each further one is a spread above it. Below 0 an assertion in Zephyr's net_tc.c fails, which
  # does not name these options.
  math(EXPR transmit_span "${CONFIG_NET_TC_TX_THREAD_PRIO_SPREAD} * (${CONFIG_NET_TC_TX_COUNT} - 1)")
  if(CONFIG_NET_TC_TX_COUNT GREATER 0 AND CONFIG_NET_TC_TX_THREAD_BASE_PRIO LESS transmit_span)
    message(FATAL_ERROR "${CONFIG_NET_TC_TX_COUNT} network transmit threads need a priority each: set "
                        "CONFIG_NET_TC_TX_THREAD_BASE_PRIO to ${transmit_span} or more, or CONFIG_NET_TC_TX_COUNT=1")
  endif()
  # A supervisor may reset the device when one of these workers makes no progress.
  foreach(worker SECURITY_EVENT_DRAIN REBOOT_WORKER NETWORK_SETTINGS_WORKER WEB_SESSION_WORKER
                 WEB_MANAGEMENT_WORKER CLI_CONSOLE)
    set(option CONFIG_CRUX_${worker}_PRIORITY)
    if(DEFINED ${option} AND NOT ${option} LESS CONFIG_NET_TC_RX_THREAD_BASE_PRIO)
      message(FATAL_ERROR "A flood would stop a Crux service worker: set ${option} to a smaller number than "
                          "CONFIG_NET_TC_RX_THREAD_BASE_PRIO")
    endif()
  endforeach()
endfunction()
