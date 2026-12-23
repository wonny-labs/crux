/* SPDX-License-Identifier: Apache-2.0 */
/* The command records of the image's modules, which CRUX_CLI_MODULE() puts in one linker section.
 * cli_module.ld and this directory's CMakeLists.txt declare the section. */
#include <crux/cli_zephyr.h>

const crux_cli_module_t *crux_cli_zephyr_modules(size_t *count)
{
    TYPE_SECTION_START_EXTERN(const crux_cli_module_t, crux_cli_module);

    if (count == NULL) {
        return NULL;
    }
    TYPE_SECTION_COUNT(const crux_cli_module_t, crux_cli_module, count);
    return TYPE_SECTION_START(crux_cli_module);
}
