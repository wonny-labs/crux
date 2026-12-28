# SPDX-License-Identifier: Apache-2.0
# The compile-time half of the wolfPSA lock check of CONFIG_CRUX_ACCESS (Experimental). access_psa_profile.cmake
# reads Kconfig values, but SINGLE_THREADED needs none: a compile definition or option of the application, or a header,
# turns wolfPSA's lock into a no-op just as well. So access_psa_lock_check.c becomes a source of the library that
# compiles wolfCrypt's mutex and of the library that compiles wolfPSA's key store, and stops the build there. It sees
# what each library is compiled with, private definitions included. It does not see a definition set on one other
# source file alone (set_source_files_properties).

# Adds the check at the end of the application's CMakeLists.txt: Zephyr may process the wolf modules after Crux.
function(crux_access_psa_lock_check)
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL crux_access_psa_lock_check_add)
endfunction()

function(crux_access_psa_lock_check_add)
    get_property(libraries GLOBAL PROPERTY ZEPHYR_LIBS)
    foreach(source IN ITEMS "wolfcrypt/src/wc_port.c" "src/psa_key_storage.c")
        string(REPLACE "." "\\." pattern "${source}")
        set(found FALSE)
        foreach(library IN LISTS libraries)
            get_target_property(sources ${library} SOURCES)
            if(sources MATCHES "/${pattern}(;|$)")
                target_sources(${library} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/access_psa_lock_check.c")
                set(found TRUE)
            endif()
        endforeach()
        if(NOT found)
            message(FATAL_ERROR "CONFIG_CRUX_ACCESS on wolfPSA cannot check wolfPSA's lock: no library of this "
                                "image compiles ${source}")
        endif()
    endforeach()
endfunction()
