# SPDX-License-Identifier: Apache-2.0

# The public keys that a product supplies to the update agent (README.md).
if(CONFIG_CRUX_UPDATE_AGENT)
    zephyr_library()
    zephyr_library_sources(src/public_keys.c)
    zephyr_library_link_libraries(crux::update_agent_key_port)
endif()
