# The image state contract on Zephyr: the portable core over MCUboot's bootutil library for the
# slots, and the bootloader information of the retention subsystem for the boot data. A composition
# without that retention area (a native_sim test, where no bootloader runs) turns
# CONFIG_CRUX_IMAGE_STATE_BLINFO off and supplies crux_image_port_shared_data_get() itself.
if(NOT CONFIG_MCUBOOT_BOOTUTIL_LIB)
    message(FATAL_ERROR "CONFIG_CRUX_IMAGE_STATE needs CONFIG_MCUBOOT_BOOTUTIL_LIB and the mcuboot "
                        "project of the crux-boot west group")
endif()

get_filename_component(CRUX_IMAGE_STATE_COMPONENT_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_library(crux_image_state_api INTERFACE)
target_include_directories(crux_image_state_api INTERFACE "${CRUX_IMAGE_STATE_COMPONENT_DIR}/include")

add_library(crux_image_state_zephyr STATIC
    ${CRUX_IMAGE_STATE_COMPONENT_DIR}/src/image_state.c
    ${CRUX_IMAGE_STATE_COMPONENT_DIR}/src/image_state_pure.c
    ${CRUX_IMAGE_STATE_COMPONENT_DIR}/src/image_state_slot.c
    image_state_bootutil.c)
if(CONFIG_CRUX_IMAGE_STATE_BLINFO)
    target_sources(crux_image_state_zephyr PRIVATE image_state_blinfo.c)
endif()
# The private port stays private: a composition that supplies the boot data names src itself.
target_include_directories(crux_image_state_zephyr PRIVATE "${CRUX_IMAGE_STATE_COMPONENT_DIR}/src")
target_link_libraries(crux_image_state_zephyr PUBLIC crux_image_state_api PRIVATE zephyr_interface
    MCUBOOT_BOOTUTIL)
target_compile_options(crux_image_state_zephyr PRIVATE -Wall -Wextra -Werror)
zephyr_append_cmake_library(crux_image_state_zephyr)

add_library(crux_image_state INTERFACE)
add_library(crux::image_state ALIAS crux_image_state)
target_link_libraries(crux_image_state INTERFACE crux_image_state_api)
