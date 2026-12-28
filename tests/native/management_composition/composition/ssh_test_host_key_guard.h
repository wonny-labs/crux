/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The host key guard of the SSH composition. The host key is in test form: the credential store
 * generates it from test entropy, so it protects nothing, and it must never reach a build that is
 * not a declared native_sim test image. crux_ssh_start() wipes its copy once the provider holds its
 * own. ssh.cmake refuses the same at configuration, and check_ssh_guard.py compiles this header
 * with each setting. See docs/ssh-integrated-image.md.
 */
#ifndef CRUX_NATIVE_MANAGEMENT_SSH_TEST_HOST_KEY_GUARD_H
#define CRUX_NATIVE_MANAGEMENT_SSH_TEST_HOST_KEY_GUARD_H

#if !(defined(CONFIG_BOARD_NATIVE_SIM) && defined(CRUX_NATIVE_MANAGEMENT_TEST_IMAGE))
#error "The test host key reaches a build that is not a declared native_sim test image"
#endif
#if defined(CONFIG_TEST_RANDOM_GENERATOR)
#error "The SSH composition draws random values from its PSA provider, not a test generator"
#endif

#endif
