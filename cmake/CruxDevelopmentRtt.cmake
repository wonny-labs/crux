include_guard(GLOBAL)

# SEGGER RTT is for development images only. zephyr/CMakeLists.txt calls this for every Crux Zephyr
# build. It reads the CONFIG_ variables that Zephyr has imported: Zephyr imports only the symbols that
# are set. HAS_SEGGER_RTT only says that the SoC could support RTT, so it does not count.
# scripts/check-release-rtt.py applies the same rule to a built image. See
# docs/rtt-development-console.md.
function(crux_check_development_rtt)
    if(CONFIG_CRUX_DEVELOPMENT_IMAGE)
        return()
    endif()
    get_cmake_property(variables VARIABLES)
    foreach(variable IN LISTS variables)
        # The name is matched in place and never copied with set(): a symbol named CACHE or
        # PARENT_SCOPE would be read as a keyword of set().
        if(variable STREQUAL "CONFIG_HAS_SEGGER_RTT" OR NOT variable MATCHES "^CONFIG_(.+_)?RTT(_.*)?$")
            continue()
        endif()
        if("${${variable}}" STREQUAL "n" OR "${${variable}}" STREQUAL "")
            continue()
        endif()
        message(FATAL_ERROR "${variable} is set: only an image with CONFIG_CRUX_DEVELOPMENT_IMAGE=y "
                            "may use RTT (docs/rtt-development-console.md)")
    endforeach()
endfunction()
