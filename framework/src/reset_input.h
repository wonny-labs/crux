/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RESET_INPUT_H
#define RESET_INPUT_H

/*
 * The factory reset by the physical input of the product (<crux/framework.h>,
 * specification section 5.3): the startup step that reads the input, and what the storage step does
 * for it. Everything runs on the thread of the start function.
 *
 * The step comes after the watchdog has started and after the check of the reset record. It only
 * decides and writes the start to the record. The erase comes in the storage step, after the start
 * of the credential store and before configuration saving, Access and the application, so nothing
 * has to be stopped and nobody has a session. The services of that step can start only once in a
 * boot, so the device restarts after an erase, whatever its result.
 *
 * Over reset_port.h, reset_hold.h and reset_record.h, so that a host test runs it
 * (tests/framework/host/test_reset_input.c).
 */

#include <stdbool.h>

/* What the start function gives. */
typedef struct {
    /* The image refuses a boot without a prepared identity, which only preparation can make again
     * (CONFIG_CRUX_FRAMEWORK_REQUIRE_EXISTING_IDENTITY). */
    bool prepared_identity;
    /* Erase the RAM that a reset keeps. False when a part is left. */
    bool (*erase_ram)(void);
    /* The erase that the command shares (crux_framework_mgmt_port_reset_erase()). */
    bool (*erase_volume)(bool whole_store);
    /* Restart as an operator's reset. Returns only when the restart was refused. */
    void (*restart)(void);
} reset_input_port_t;

/* The startup step: 0, or -1 when the product has given no input. The input is ignored, and the
 * indicator shows a failure, when the check of the record refuses the volume. */
int crux_framework_reset_input_step(void);

/*
 * In the storage step, once the credential store has started or refused to. True: go on with the
 * start; either no reset is wanted, or an unusable store holds an identity that must not be lost,
 * and nothing was removed. False: the volume was erased, completely or in part, and the device did
 * not restart. The core part of the start then fails, and the later steps run as after any other
 * failed core part.
 *
 * The whole store goes when it is unusable, because its accounts cannot be erased apart: clients
 * then see a new device identity.
 */
bool crux_framework_reset_input_store(const reset_input_port_t *port, bool store_usable);

/* After the storage step: a reset that is still wanted met no mounted volume. Nothing was removed;
 * say so. */
void crux_framework_reset_input_close(void);

#endif
