/* SPDX-License-Identifier: Apache-2.0 */
#include "crux_ssh_progress.h"

bool crux_ssh_progress_due(crux_ssh_progress_slot_t *slots, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (slots[i].live && slots[i].passes == slots[i].reported) {
            return false;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        slots[i].reported = slots[i].passes;
    }
    return true;
}
