/* SPDX-License-Identifier: Apache-2.0 */
#ifndef IMAGE_STATE_PORT_H
#define IMAGE_STATE_PORT_H

/*
 * The port of the image state (specification section 6.1), implemented by the update component
 * over Crux's image state contract (gap C10). update_trial.c implements it over the update agent;
 * the host test of the trial implements it with a fake (tests/framework/host/test_image_trial.c).
 *
 * The partition layout, the image format and the confirmation call come from Crux's secure boot
 * work; this port names none of them. With MCUboot, a test image that is not confirmed is reverted
 * at the next boot, and confirmation sets the Image OK byte of the image trailer (MCUboot design,
 * "Boot Swap Types" and "Image Trailer"). MCUboot itself has no confirmation timeout, so the trial
 * deadline of image_trial.h requests the reset that lets the boot loader revert.
 */

#include <stdbool.h>

typedef enum {
    IMAGE_STATE_UNKNOWN = 0, /* no provider, or the state could not be read */
    IMAGE_STATE_CONFIRMED,   /* the running image is confirmed */
    IMAGE_STATE_TEST,        /* the running image is a test image that is not confirmed yet */
} image_state_t;

/* Whether the boot loader has an image to return to. */
typedef enum {
    IMAGE_RETURN_UNKNOWN = 0, /* it cannot be found out now: ask again later */
    IMAGE_RETURN_POSSIBLE,    /* a confirmed image whose content was verified in this boot */
    IMAGE_RETURN_IMPOSSIBLE,  /* no such image, or it could not be read or verified */
} image_return_t;

/* The state of the running image. */
image_state_t crux_framework_image_port_read(void);

/* Confirm the running image, so that the boot loader keeps it. False when it failed. */
bool crux_framework_image_port_confirm(void);

/* The first call that finds a confirmed image reads and verifies all of it, so it can block for
 * long, and after a failed check a later call can also block. A reset is requested only when a
 * return is possible. */
image_return_t crux_framework_image_port_can_return(void);

/*
 * Request a planned reset, at which the boot loader reverts the test image. The reset carries no
 * operator reset marker, so it counts as a fault reset (section 5.1). False when the request was
 * not accepted; true when it was accepted, whether or not the reset has happened yet.
 */
bool crux_framework_image_port_request_reset(void);

#endif
