# SPDX-License-Identifier: Apache-2.0
# The wolfSSH provider's sources. crux_ssh_wolf_settings() builds them as Crux-owned code with the
# wolfSSH settings.
# The wire checks and the rules for admission, progress and waits hold no wolfSSH type, and the Host tests
# them: tests/ssh/wire, tests/ssh/admission, tests/ssh/progress and tests/ssh/wait.
set(CRUX_SSH_PROVIDER_SOURCES "${CMAKE_CURRENT_LIST_DIR}/crux_ssh_wolf_provider.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/crux_ssh_admission.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/crux_ssh_progress.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/crux_ssh_wait.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/crux_ssh_wire.c")
set(CRUX_SSH_PROVIDER_INCLUDES "${CMAKE_CURRENT_LIST_DIR}")

# The Wolf profile, or Mbed TLS as the only TLS stack with wolfCrypt for SSH. An image without CONFIG_CRUX_SSH does
# not reach the same check in zephyr/CMakeLists.txt.
include("${CMAKE_CURRENT_LIST_DIR}/crypto_profile.cmake")
crux_ssh_crypto_profile(crux_ssh_profile)
