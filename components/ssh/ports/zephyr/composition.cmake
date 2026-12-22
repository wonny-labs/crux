# SPDX-License-Identifier: Apache-2.0
# The composition interface of the SSH start (ADR-0004 C8, Experimental): the header <crux/ssh_zephyr.h>, under
# ports/zephyr/include/crux/, and crux::base for <crux/status.h>. SSH has no portable target, so the target links
# Base, as crux::service_priority_zephyr does: a departure from rule 2 of docs/composition-interfaces.md. It does
# not link the server, which CONFIG_CRUX_SSH builds into the application (wolf_ssh_settings.cmake). A native-free
# consumer check rejects it by name and by path (rule 3), and tests/build/test_ssh_zephyr_boundary.py shows that.
# The function returns at once when the target exists, so the module and a composition can both call it.
function(crux_ssh_zephyr_composition)
  if(TARGET crux_ssh_zephyr_composition)
    return()
  endif()
  add_library(crux_ssh_zephyr_composition INTERFACE)
  add_library(crux::ssh_zephyr ALIAS crux_ssh_zephyr_composition)
  target_include_directories(crux_ssh_zephyr_composition INTERFACE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include")
  target_link_libraries(crux_ssh_zephyr_composition INTERFACE crux::base)
endfunction()

# The module defers this to the end of the application's directory, when every module, wolfSSH among them, and
# the application have added their sources: it builds the server, the provider and the entry points once. An
# image that called crux_ssh_wolf_settings() itself already has them, and the call returns at once.
function(crux_ssh_zephyr_compose)
  include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/wolf_ssh_settings.cmake")
  crux_ssh_wolf_settings()
endfunction()
