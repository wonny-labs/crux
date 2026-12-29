add_library(crux_netif INTERFACE)
target_include_directories(crux_netif INTERFACE
    "${CMAKE_CURRENT_LIST_DIR}/../../include")
target_link_libraries(crux_netif INTERFACE crux::base)
add_library(crux::netif ALIAS crux_netif)
# Native final-image registration owns provider linkage, independently of
# the portable usage facade (STATIC PRIVATE would export LINK_ONLY).
zephyr_library_named(crux_netif_provider)
zephyr_library_sources(
    "${CMAKE_CURRENT_LIST_DIR}/../../src/netif.c"
    "${CMAKE_CURRENT_LIST_DIR}/netif_zephyr.c")
zephyr_library_include_directories(
    "${CMAKE_CURRENT_LIST_DIR}/../../include"
    "${CMAKE_CURRENT_LIST_DIR}/../../src")
zephyr_library_link_libraries(crux::base)
add_dependencies(crux_netif_provider zephyr_generated_headers)
target_compile_options(crux_netif_provider PRIVATE -Wall -Wextra -Werror)
if(CONFIG_CRUX_NETIF_FLOOD_LOG)
    if(CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S EQUAL 0)
        message(FATAL_ERROR "CONFIG_CRUX_NETIF_FLOOD_LOG needs CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S, a rate "
                            "well above the highest normal traffic of the product")
    endif()
    target_sources(crux_netif_provider PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/../../src/receive_flood.c"
        "${CMAKE_CURRENT_LIST_DIR}/receive_flood_zephyr.c")
    target_link_libraries(crux_netif_provider PRIVATE crux::logging)
endif()
if(CONFIG_CRUX_NETIF_RECEIVE_LIMIT)
    include("${CMAKE_CURRENT_LIST_DIR}/receive_limit_check.cmake")
    crux_netif_receive_limit_check()
endif()
