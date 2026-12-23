# SPDX-License-Identifier: Apache-2.0
# The update agent: the transition table of the update agent design proposal (rows U1 to U6), its
# checks and its staging path. The core is portable C over private ports (src/update_agent_port.h)
# for the staging slot, the attempt record, the digest and signature check and a progress hook, and
# over the public image state contract. No provider is linked here: a composition links one of each.
# The Host fakes live with the tests (tests/update_agent).
if(NOT TARGET crux_image_state_api)
    message(FATAL_ERROR "CRUX_BUILD_UPDATE_AGENT needs CRUX_BUILD_IMAGE_STATE")
endif()

# The security counter check (gate G8) and its ports. Off by default; with it on, a composition
# links the counter store, running-image read and fallback ports. The Host suites build their own
# core with the check on (tests/update_agent).
option(CRUX_UPDATE_AGENT_COUNTER "Experimental: refuse an image whose security counter is below the stored minimum" OFF)
# For provisioned products: a counter store with no valid copy refuses every update. Needs
# CRUX_UPDATE_AGENT_COUNTER. Off by default.
option(CRUX_UPDATE_AGENT_COUNTER_PROVISIONED "Experimental: refuse every update while the counter store has no valid copy" OFF)
if(CRUX_UPDATE_AGENT_COUNTER_PROVISIONED AND NOT CRUX_UPDATE_AGENT_COUNTER)
    message(FATAL_ERROR "CRUX_UPDATE_AGENT_COUNTER_PROVISIONED needs CRUX_UPDATE_AGENT_COUNTER")
endif()
# The manufacturing build of a provisioned product: only it lets provisioning write an empty
# counter store. Never in an image for the field. Off by default.
option(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING "Experimental: manufacturing build, provisioning may write an empty counter store" OFF)
if(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING AND NOT CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
    message(FATAL_ERROR
        "CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING needs CRUX_UPDATE_AGENT_COUNTER_PROVISIONED")
endif()
# The service functions (<crux/update_agent_service.h>): provisioning and recovery of the counter
# store. For a manufacturing or service image; an image for the field leaves it off, and the library
# then has none of them. Off by default. The manufacturing option acts only inside provisioning.
option(CRUX_UPDATE_AGENT_SERVICE "Experimental: build the counter provisioning and recovery functions" OFF)
if(CRUX_UPDATE_AGENT_SERVICE AND NOT CRUX_UPDATE_AGENT_COUNTER)
    message(FATAL_ERROR "CRUX_UPDATE_AGENT_SERVICE needs CRUX_UPDATE_AGENT_COUNTER")
endif()
if(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING AND NOT CRUX_UPDATE_AGENT_SERVICE)
    message(FATAL_ERROR "CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING needs CRUX_UPDATE_AGENT_SERVICE")
endif()

add_library(crux_update_agent_api INTERFACE)
target_include_directories(crux_update_agent_api INTERFACE include)
target_link_libraries(crux_update_agent_api INTERFACE crux_image_state_api)

set(CRUX_UPDATE_AGENT_CORE_SOURCES src/update_agent.c src/update_agent_image.c
    src/update_agent_record_codec.c src/update_agent_der.c src/update_agent_keys.c
    src/update_agent_counter_store.c src/update_agent_attempt_store.c)
list(TRANSFORM CRUX_UPDATE_AGENT_CORE_SOURCES PREPEND "${CMAKE_CURRENT_LIST_DIR}/")
set(CRUX_UPDATE_AGENT_CORE_SOURCES "${CRUX_UPDATE_AGENT_CORE_SOURCES}" CACHE INTERNAL
    "Portable update agent core sources")

add_library(crux_update_agent_core STATIC ${CRUX_UPDATE_AGENT_CORE_SOURCES})
target_include_directories(crux_update_agent_core PRIVATE src)
target_link_libraries(crux_update_agent_core PUBLIC crux_update_agent_api crux_image_state_core)
target_compile_options(crux_update_agent_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
if(CRUX_UPDATE_AGENT_COUNTER)
    target_compile_definitions(crux_update_agent_core PRIVATE CRUX_UPDATE_AGENT_COUNTER=1)
endif()
if(CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
    target_compile_definitions(crux_update_agent_core PRIVATE
        CRUX_UPDATE_AGENT_COUNTER_PROVISIONED=1)
endif()
if(CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING)
    target_compile_definitions(crux_update_agent_core PRIVATE
        CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING=1)
endif()
if(CRUX_UPDATE_AGENT_SERVICE)
    target_compile_definitions(crux_update_agent_core PRIVATE CRUX_UPDATE_AGENT_SERVICE=1)
endif()

add_library(crux_update_agent INTERFACE)
add_library(crux::update_agent ALIAS crux_update_agent)
target_link_libraries(crux_update_agent INTERFACE crux_update_agent_api crux_update_agent_core
    crux::image_state)

# The service interface, only with its option. The header refuses to compile without the definition,
# which only this target gives, so a consumer reaches it by naming the target and not by accident.
if(CRUX_UPDATE_AGENT_SERVICE)
    add_library(crux_update_agent_service INTERFACE)
    add_library(crux::update_agent_service ALIAS crux_update_agent_service)
    target_link_libraries(crux_update_agent_service INTERFACE crux_update_agent)
    target_compile_definitions(crux_update_agent_service INTERFACE CRUX_UPDATE_AGENT_SERVICE=1)
endif()

# The provider of crux_update_port_counter_corrupt over the security event contract, which a
# composition with the counter check links by name. It is an object target, so that a final link
# always takes it, and a second provider of the port is a duplicate symbol.
if(CRUX_BUILD_SECURITY_EVENT)
    add_library(crux_update_agent_security_events OBJECT src/update_agent_security_events.c)
    target_include_directories(crux_update_agent_security_events PRIVATE src)
    target_link_libraries(crux_update_agent_security_events
        PRIVATE crux_update_agent_api crux_security_event_api)
    target_compile_options(crux_update_agent_security_events PRIVATE -Wall -Wextra -Wpedantic
        -Werror)
endif()

add_subdirectory(management)
