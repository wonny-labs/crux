/* SPDX-License-Identifier: Apache-2.0 */
/* SSH start for the RT1060-EVKB bench image: see ../CMakeLists.txt. */
#ifndef CRUX_MGMT_RT1060_SSH_TARGET_H
#define CRUX_MGMT_RT1060_SSH_TARGET_H

#include <stdbool.h>

/* Starts SSH through crux_ssh_start() and prints the host key's fingerprint. The host key is in
 * TEST FORM (D5): the store generates it from the bench's entropy, allowed only under the bench
 * declaration; the start wipes its copy once the provider holds its own. Returns false, after
 * printing the status, when the start or the fingerprint read failed. */
bool crux_mgmt_rt1060_ssh_start(void);

#endif
