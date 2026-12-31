# SPDX-License-Identifier: Apache-2.0
# The update agent on Zephyr: the portable core with the flash-area slot provider, a record
# provider (NVS, or record slots on a flash area), the PSA Crypto verify provider and the progress
# port over the progress reports of the service threads. The product supplies the active and standby
# public keys (<crux/update_agent_key_port.h>). The image state contract comes from its own Zephyr
# port.
# With CONFIG_CRUX_UPDATE_AGENT_COUNTER the core has the security counter check, the flash-area
# provider adds the running-image read, and a counter store provider supplies the rest: the
# flash-area store below (CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH) or the composition's own.
# The report of a damaged store is a security event in an image that has them, and otherwise a line
# in the Zephyr log.
if(NOT TARGET crux_image_state_zephyr)
    message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT needs CONFIG_CRUX_IMAGE_STATE")
endif()

get_filename_component(CRUX_UPDATE_AGENT_COMPONENT_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_library(crux_update_agent_api INTERFACE)
target_include_directories(crux_update_agent_api INTERFACE "${CRUX_UPDATE_AGENT_COMPONENT_DIR}/include")
target_link_libraries(crux_update_agent_api INTERFACE crux_image_state_api)

add_library(crux_update_agent_zephyr STATIC
    ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent.c
    ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_image.c
    ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_record_codec.c
    ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_der.c
    ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_keys.c
    ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_counter_store.c
    update_agent_flash.c
    update_agent_psa.c)
# The attempt record: NVS, or record slots for a write block that NVS refuses (an eMMC sector).
if(CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH)
    target_sources(crux_update_agent_zephyr PRIVATE
        ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_attempt_store.c
        update_agent_record_flash.c)
elseif(CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS)
    target_sources(crux_update_agent_zephyr PRIVATE update_agent_nvs.c)
else()
    message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT needs an attempt record provider: "
        "CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS or CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH")
endif()
# The two-copy security counter store on crux_update_counter_partition.
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH)
    target_sources(crux_update_agent_zephyr PRIVATE update_agent_counter_flash.c)
endif()
# The progress port. The update commands bring their own, which also reports the console thread.
if(NOT CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT)
    target_sources(crux_update_agent_zephyr PRIVATE update_agent_progress.c)
endif()
# The reports of a counter store that is damaged or cannot be read. Only a test application can turn
# the option off, to supply its own.
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER_REPORT)
    if(CONFIG_CRUX_SECURITY_EVENT)
        target_sources(crux_update_agent_zephyr PRIVATE
            ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_security_events.c)
        target_link_libraries(crux_update_agent_zephyr PRIVATE crux::security_event)
    else()
        target_sources(crux_update_agent_zephyr PRIVATE update_agent_counter_log.c)
    endif()
endif()
# The write protection of the eMMC boot partitions, read by the crux,flash-disk driver at its init and
# reported at the start of the agent: as a security event in an image that has them, and otherwise as a
# line in the Zephyr log.
if(CONFIG_CRUX_UPDATE_AGENT_BOOT_PROTECTION)
    target_sources(crux_update_agent_zephyr PRIVATE update_agent_boot_protection.c)
    target_include_directories(crux_update_agent_zephyr PRIVATE
        "${CRUX_UPDATE_AGENT_COMPONENT_DIR}/../../zephyr/drivers/flash")
    target_compile_definitions(crux_update_agent_zephyr PRIVATE CRUX_UPDATE_AGENT_BOOT_PROTECTION=1)
    if(CONFIG_CRUX_SECURITY_EVENT)
        target_sources(crux_update_agent_zephyr PRIVATE
            ${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src/update_agent_boot_protection_event.c)
        target_link_libraries(crux_update_agent_zephyr PRIVATE crux::security_event)
    else()
        target_sources(crux_update_agent_zephyr PRIVATE update_agent_boot_protection_log.c)
    endif()
endif()
# The private ports and update_agent_zephyr.h stay private: a test names these directories.
target_include_directories(crux_update_agent_zephyr PRIVATE
    "${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src" "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_CURRENT_LIST_DIR}/include")
target_link_libraries(crux_update_agent_zephyr PUBLIC crux_update_agent_api PRIVATE
    crux_image_state_zephyr crux_service_priority_placement zephyr_interface MCUBOOT_BOOTUTIL)
target_compile_options(crux_update_agent_zephyr PRIVATE -Wall -Wextra -Werror)
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
    target_compile_definitions(crux_update_agent_zephyr PRIVATE CRUX_UPDATE_AGENT_COUNTER=1)
endif()
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER_PROVISIONED)
    target_compile_definitions(crux_update_agent_zephyr PRIVATE
        CRUX_UPDATE_AGENT_COUNTER_PROVISIONED=1)
endif()
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING)
    target_compile_definitions(crux_update_agent_zephyr PRIVATE
        CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING=1)
endif()
if(CONFIG_CRUX_UPDATE_AGENT_SERVICE)
    target_compile_definitions(crux_update_agent_zephyr PRIVATE CRUX_UPDATE_AGENT_SERVICE=1)
endif()
zephyr_append_cmake_library(crux_update_agent_zephyr)

add_library(crux_update_agent INTERFACE)
add_library(crux::update_agent ALIAS crux_update_agent)
target_link_libraries(crux_update_agent INTERFACE crux_update_agent_api crux::image_state)

# The key port, which the product implements (<crux/update_agent_key_port.h>, Experimental). A target
# of its own, so that a product's key source does not get the agent's own interface with it.
add_library(crux_update_agent_key_port INTERFACE)
add_library(crux::update_agent_key_port ALIAS crux_update_agent_key_port)
target_include_directories(crux_update_agent_key_port INTERFACE "${CMAKE_CURRENT_LIST_DIR}/include")

# The service interface, only with its option. The header refuses to compile without the definition,
# which only this target gives, so a consumer reaches it by naming the target and not by accident.
if(CONFIG_CRUX_UPDATE_AGENT_SERVICE)
    add_library(crux_update_agent_service INTERFACE)
    add_library(crux::update_agent_service ALIAS crux_update_agent_service)
    target_link_libraries(crux_update_agent_service INTERFACE crux_update_agent)
    target_compile_definitions(crux_update_agent_service INTERFACE CRUX_UPDATE_AGENT_SERVICE=1)
endif()
