# SPDX-License-Identifier: Apache-2.0
# MCUboot's security counter functions over the update agent's counter store. Off by default
# (CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE); docs/update-agent-contract.md, "MCUboot's own check".

# Errors here and not Kconfig dependencies: an unmet dependency only warns, and the build would go
# on with an MCUboot that checks no counter.
if(NOT CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION)
    message(FATAL_ERROR "CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE needs "
        "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION=y: without it MCUboot checks no counter. Set both "
        "in the MCUboot image only.")
endif()
if(CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION_LOCK)
    message(FATAL_ERROR "CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE excludes "
        "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION_LOCK: the update agent raises the stored minimum "
        "while the application runs.")
endif()
if(NOT CONFIG_UPDATEABLE_IMAGE_NUMBER EQUAL 1)
    message(FATAL_ERROR "CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE needs "
        "CONFIG_UPDATEABLE_IMAGE_NUMBER=1: the update agent keeps one stored minimum.")
endif()
if(NOT CONFIG_BOOT_VALIDATE_SLOT0)
    message(FATAL_ERROR "CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE needs "
        "CONFIG_BOOT_VALIDATE_SLOT0=y: without it MCUboot can start the image in slot 0 without "
        "checking its counter.")
endif()
if(NOT CONFIG_MCUBOOT_USE_TLV_ALLOW_LIST)
    message(FATAL_ERROR "CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE needs "
        "CONFIG_MCUBOOT_USE_TLV_ALLOW_LIST=y: without it MCUboot accepts a security counter entry "
        "outside the signed part of the image.")
endif()

set(agent ../../../components/update_agent)
zephyr_library_named(crux_boot_counter)
zephyr_library_sources(security_counter_agent_store.c
    ${agent}/ports/zephyr/update_agent_counter_flash.c
    ${agent}/src/update_agent_counter_store.c
    ${agent}/src/update_agent_record_codec.c)
zephyr_library_include_directories(${agent}/src ${agent}/include ${agent}/ports/zephyr
    ../../../components/image_state/include)
zephyr_library_link_libraries(MCUBOOT_BOOTUTIL)
# MCUboot's hardened return type is a volatile int (CONFIG_BOOT_FIH_PROFILE_MEDIUM and _HIGH).
zephyr_library_compile_options(-Wall -Wextra -Werror -Wno-ignored-qualifiers)
