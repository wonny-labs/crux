/* SPDX-License-Identifier: Apache-2.0 */
#ifndef UPDATE_TRIAL_H
#define UPDATE_TRIAL_H

/*
 * The health check of a new image (CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM, specification
 * section 6.1): image_trial.h over Crux's update agent. An image that boots on trial is confirmed
 * once the framework's verdict is healthy. One that is not healthy at the trial deadline ends in a
 * planned reset, at which the bootloader returns to the previous image. ISO C and the public Crux
 * headers only (tests/framework/host/test_update_trial.c runs it over the agent's own core).
 *
 *   - Everything runs on the reboot thread. It may block in flash, it has a watchdog channel, and
 *     the restarts of operators run there too, so this confirmation and a restart do not overlap.
 *     The update agent's interlock holds the confirmation of a command. When that one hangs beyond
 *     the stall limit, the reset goes on over it, if the previous image was verified before: if it
 *     still ends, the bootloader keeps the image.
 *   - The command "update confirm" stays: an administrator who confirms the image first ends the
 *     check.
 *   - Before the reset, and before the application stops for it, the previous image is read and
 *     verified (crux_update_previous_verify()). A check that fails is repeated once, at least
 *     UPDATE_TRIAL_RETRY_MS after the start of its pass, so an image is read at most twice in a
 *     boot. Each read of the whole image blocks this thread and holds the update agent: a command
 *     or a restart is refused as busy meanwhile. Its progress reports feed the watchdog channel of
 *     the thread.
 *   - Without a confirmed previous image that verifies there is no reset, because it could leave
 *     nothing to boot. The check goes on, and a later healthy verdict still confirms. With one, an
 *     image that is healthy only after the deadline is not confirmed. While the agent is busy, so
 *     that the previous image cannot be read, or while the second check is awaited, neither
 *     happens.
 *   - When the agent did not start, the state of the image is not known, and nothing is confirmed
 *     or reset.
 *   - A reset for any other reason before the confirmation also returns to the previous image.
 *
 * Label: a confirmation after a self-test is standard (MCUboot design, "Boot swap types"). The
 * conditions of the verdict and the deadline are project-specific: MCUboot has no timeout.
 */

#include "image_trial.h"

#include <stdbool.h>
#include <stdint.h>

/* A failed confirmation, a failed check of the previous image, and a reset that is refused or has
 * no image to return to, is tried again after this time. */
#define UPDATE_TRIAL_RETRY_MS ((uint64_t)10000u)

typedef struct {
    /* What the verdict reads, now. */
    void (*health)(image_health_inputs_t *inputs);
    /* Milliseconds since the start of the boot. */
    uint64_t (*uptime_ms)(void);
    /* The planned reset (crux_framework_reboot_policy_trial_reset()). It returns only when no reset
     * happened, with the reason. */
    const char *(*reset)(void);
} update_trial_port_t;

/* A new check for this boot, before the first pass. Both stay borrowed. */
void crux_framework_update_trial_start(const image_trial_config_t *config,
                                       const update_trial_port_t *image_port);

/* One pass, on the reboot thread, after the start of the update agent was tried. */
void crux_framework_update_trial_pass(void);

/* For the planned reset (reboot_policy.h). wanted: true while the update agent says that the
 * running image is on trial. kept: log that the restart keeps the image. */
bool crux_framework_update_trial_wanted(void);
void crux_framework_update_trial_kept(void);

#endif
