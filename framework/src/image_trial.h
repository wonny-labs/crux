/* SPDX-License-Identifier: Apache-2.0 */
#ifndef IMAGE_TRIAL_H
#define IMAGE_TRIAL_H

/*
 * The trial of a test image (specification section 6.1, D7): the framework's health verdict, and
 * the confirmation or planned reset that the update component carries out on that verdict through
 * the image state port (image_state_port.h). Plain C with ISO C includes only
 * (tests/framework/host/test_image_trial.c). An image with
 * CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM builds it, and update_trial.h runs it on the reboot
 * thread.
 *
 * Times are milliseconds of the monotonic clock since the start of the boot, which the caller
 * passes, so the trial deadline counts from the start of the boot. The verdict looks at the current
 * boot only: no input names the reset cause or the boot counter, because MCUboot reverts an
 * unconfirmed test image at its first reset.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_state.h"

typedef struct {
    uint64_t deadline_ms;      /* the trial deadline, from the start of the boot (Kconfig) */
    uint64_t stable_period_ms; /* the stable period of section 5.2 (Kconfig) */
} image_trial_config_t;

/* What the verdict reads, at one moment of the boot. */
typedef struct {
    crux_framework_device_state_t device;
    uint32_t prerequisites; /* bit per service_id_t: the product's start prerequisites */
    /* The health of each service. The device management services are web management and the
     * command line; one that the build leaves out is SERVICE_ABSENT. */
    service_health_t health[SERVICE_COUNT];
    app_state_t application; /* APP_ABSENT in the base image */
    /* How often the application was started in this boot. A new number is a new run, also when no
     * poll saw the stop before it. */
    unsigned application_starts;
    bool configuration_compatible; /* the configuration loaded with a compatible version */
    /* A start step of device management that has no health of its own failed: the file area or SSH,
     * through which the next update arrives. */
    bool management_step_failed;
    /* The two states in which the image is about to reset or to stop its application, while the
     * device state and the application's state still look healthy. */
    bool fault_latched;        /* a hang or a failed stop: the reset follows */
    bool application_stopping; /* a stop began, for a reported fault or an operator */
} image_health_inputs_t;

typedef enum {
    IMAGE_TRIAL_NONE = 0,        /* no trial: a confirmed image, or no image state */
    IMAGE_TRIAL_WAITING,         /* a test image whose verdict is not healthy yet */
    IMAGE_TRIAL_CONFIRMED,       /* the verdict was healthy and the image is confirmed */
    IMAGE_TRIAL_RESET_REQUESTED, /* the deadline passed and a planned reset was requested */
} image_trial_phase_t;

typedef struct {
    image_trial_config_t config;
    bool state_read; /* the image state was read in this boot */
    image_trial_phase_t phase;
    bool running;           /* the application was running at the last update */
    unsigned run;           /* application_starts of that run */
    uint64_t running_since; /* when it began to run without interruption */
    bool healthy;           /* the verdict of the last poll */
    bool deadline_missed;   /* the image was not healthy in time, or not since the deadline */
} image_trial_t;

/* A new trial for this boot. False for a NULL argument, with *trial untouched. */
bool crux_framework_image_trial_init(image_trial_t *trial, const image_trial_config_t *config);

/*
 * The health verdict at now_ms. Healthy when all of these hold, not uptime alone:
 * - the device is operational;
 * - every start prerequisite is healthy;
 * - every device management service in the build has started (healthy or degraded), the file area
 *   and SSH included;
 * - the application is absent, or has been running without interruption for the stable period; a
 *   stop, by an operator or otherwise, starts the period again when the application runs again,
 *   also when no poll saw it stopped;
 * - the configuration loaded with a compatible version;
 * - no fault is latched and no stop of the application is in progress.
 * Call it on every poll, so that it sees each stop. False for a NULL argument.
 */
bool crux_framework_image_trial_verdict(image_trial_t *trial, const image_health_inputs_t *inputs,
                                        uint64_t now_ms);

/*
 * The first condition that does not hold at now_ms, for the log: "latched fault", "device state",
 * "start prerequisite", "device management", "configuration", "application stopping" or
 * "application"; NULL when all hold. It
 * changes nothing, so an application whose run no verdict has seen yet is not stable. "device
 * state" for a NULL argument.
 */
const char *crux_framework_image_trial_unmet(const image_trial_t *trial,
                                             const image_health_inputs_t *inputs, uint64_t now_ms);

/*
 * One poll of the trial: reads the image state through the port on the first poll of the boot,
 * then, for a test image, confirms it through the port when the verdict is healthy, or requests a
 * planned reset through the port when the verdict is not healthy at or after the deadline. A
 * verdict that is healthy for the first time after the deadline is too late: it confirms only an
 * image that has no confirmed image to return to. A failed confirmation or reset request is tried
 * again on the next poll; an image that is still not confirmed at the deadline requests the reset,
 * so a test image does not keep running unconfirmed. After a confirmation or an accepted reset
 * request, a poll calls the port no more. Returns the phase after the poll; IMAGE_TRIAL_NONE for a
 * NULL argument.
 */
image_trial_phase_t crux_framework_image_trial_poll(image_trial_t *trial,
                                                    const image_health_inputs_t *inputs,
                                                    uint64_t now_ms);

/* "none", "waiting", "confirmed", "reset-requested"; "unknown" for a value out of range. */
const char *crux_framework_image_trial_phase_name(image_trial_phase_t phase);

#endif
