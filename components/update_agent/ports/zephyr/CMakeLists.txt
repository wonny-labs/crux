# SPDX-License-Identifier: Apache-2.0
# The update agent on Zephyr: the portable core with the flash-area slot provider, the NVS or ZMS
# record provider (CONFIG_CRUX_UPDATE_AGENT_RECORD) and the PSA Crypto verify provider. The
# composition supplies the active and standby public keys and the progress hook
# (update_agent_zephyr.h). The image state contract comes from its own Zephyr port. With
# CONFIG_CRUX_UPDATE_AGENT_COUNTER the core has the security counter check, the flash-area provider
# adds the running-image read, and a counter store provider supplies the rest.
if(NOT TARGET crux_image_state_zephyr)
    message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT needs CONFIG_CRUX_IMAGE_STATE")
endif()

if(CONFIG_CRUX_UPDATE_AGENT_RECORD_ZMS)
    set(CRUX_UPDATE_AGENT_RECORD_PROVIDER update_agent_zms.c)
else()
    set(CRUX_UPDATE_AGENT_RECORD_PROVIDER update_agent_nvs.c)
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
    update_agent_flash.c
    ${CRUX_UPDATE_AGENT_RECORD_PROVIDER}
    update_agent_psa.c)
# The private ports and update_agent_zephyr.h stay private: a composition names these directories.
target_include_directories(crux_update_agent_zephyr PRIVATE
    "${CRUX_UPDATE_AGENT_COMPONENT_DIR}/src" "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(crux_update_agent_zephyr PUBLIC crux_update_agent_api PRIVATE
    crux_image_state_zephyr zephyr_interface MCUBOOT_BOOTUTIL)
target_compile_options(crux_update_agent_zephyr PRIVATE -Wall -Wextra -Werror)
if(CONFIG_CRUX_UPDATE_AGENT_COUNTER)
    target_compile_definitions(crux_update_agent_zephyr PRIVATE CRUX_UPDATE_AGENT_COUNTER=1)
endif()
zephyr_append_cmake_library(crux_update_agent_zephyr)

add_library(crux_update_agent INTERFACE)
add_library(crux::update_agent ALIAS crux_update_agent)
target_link_libraries(crux_update_agent INTERFACE crux_update_agent_api crux::image_state)
