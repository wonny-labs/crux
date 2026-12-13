# SPDX-License-Identifier: Apache-2.0

# Build helper of the framework image identity (CRUX_FRAMEWORK_IMAGE_ID_TEXT in framework/CMakeLists.txt).
#
# crux_framework_configuration_hash(<out_var> <crux_root> <dotconfig> <west_topdir>) sets <out_var> to the
# configuration_sha256 of crux-firmware-identity-v2 (docs/product-composition.md, "Identity"): the hash of the
# normalised .config, with the west workspace directory written as WEST_TOPDIR in its values. The comments of
# .config and some string values (TF_PSA_CRYPTO_MODULE_DIR) name workspace paths, so without this the image
# would differ at another path. scripts/firmware_identity.py, the one implementation, computes it. An empty
# <west_topdir> maps nothing. A failure stops the configuration.
function(crux_framework_configuration_hash out_var crux_root dotconfig west_topdir)
    set(helper "${crux_root}/scripts/firmware_identity.py")
    execute_process(COMMAND "${PYTHON_EXECUTABLE}" "${helper}" configuration-sha256 "${dotconfig}" "${west_topdir}"
        OUTPUT_VARIABLE hash OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "The image identity needs the hash of the configuration, "
                            "and scripts/firmware_identity.py gave none (${result})")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${helper}")
    set(${out_var} "${hash}" PARENT_SCOPE)
endfunction()
