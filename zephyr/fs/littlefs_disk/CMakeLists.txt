# SPDX-License-Identifier: Apache-2.0
# The mount object of a crux,fstab,littlefs-disk entry of the devicetree.
include("${CMAKE_CURRENT_LIST_DIR}/volume_check.cmake")

zephyr_library_named(crux_fs_littlefs_disk)
zephyr_library_sources(fstab.c)
zephyr_library_compile_options(-Wall -Wextra -Werror)
# The header of Zephyr's LittleFS adapter includes the library's lfs.h.
zephyr_library_link_libraries(LITTLEFS)
