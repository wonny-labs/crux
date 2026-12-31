/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_FRAMEWORK_H
#define CRUX_FRAMEWORK_H

/*
 * The framework: the start function that composes the Crux services of a device. The
 * application interface of specification section 3 is in <crux/app.h>. A product's main() calls the
 * start function once, from the main thread, after the Zephyr network configuration has brought the
 * interface up; the base image of this repository does the same with no application.
 *
 * The start function starts the services that the build turns on
 * (CONFIG_CRUX_FRAMEWORK_*) in the order of framework/src/framework.c, logs the name and
 * result of each step through Crux Logging under the tag "framework", and returns. A service that
 * fails is reported and the device runs without it; only a clock that does not answer stops
 * startup. With health supervision (CONFIG_CRUX_FRAMEWORK_SUPERVISION) the function also
 * decides normal boot or safe mode, arms the watchdog and supervises its steps, and the framework
 * owns k_sys_fatal_error_handler(). Call it from a thread below the supervisor's priority (7), for
 * example the main thread with CONFIG_MAIN_THREAD_PRIORITY=8.
 *
 * The application interface needs health supervision. The framework runs no execution thread for
 * the application: init, start and stop are called from one framework thread ("application"), in
 * that order and never at the same time, and each returns within its deadline (Kconfig
 * CONFIG_CRUX_FRAMEWORK_DEADLINE_*); a deadline that passes resets the device. The application
 * creates its own threads with Zephyr and calls Crux's public interfaces directly for logging,
 * time, sockets, files under its data root and configuration reads; the framework wraps none of
 * them. The application may not block a framework thread, take a framework lock or call device
 * management. Status items and the parameter table are registered through
 * <crux/app_management.h>.
 *
 * Stability: the lowest tier (specification section 3.4). The interface changes until a first real
 * runtime consumer has validated it.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CRUX_FRAMEWORK_OK = 0,                   /* Startup ran; failed services were reported. */
    CRUX_FRAMEWORK_ERR_ALREADY_STARTED = -1, /* A second call; nothing ran. */
    CRUX_FRAMEWORK_ERR_STARTUP = -2,         /* A required phase failed and startup stopped. */
    /* A descriptor without a mandatory entry, or an application in a build without health
     * supervision; nothing ran. */
    CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR = -3,
} crux_framework_status_t;

/* The application descriptor, completed in <crux/app.h>. */
struct crux_app;

/*
 * Start the framework once. app is the product's descriptor, or NULL for no application (the base
 * image). A second call, and a descriptor without a mandatory entry, are refused.
 */
crux_framework_status_t crux_framework_start(const struct crux_app *app);

/*
 * The reset input: a physical input of the product that starts a factory reset, for an operator who
 * has lost the password of the last administrator (specification section 5.3). Experimental. It is
 * only in an image with CONFIG_CRUX_FRAMEWORK_RESET_INPUT, which is off by default.
 *
 * The framework reads the input while the device starts and never later. The person holds the input
 * active for CONFIG_CRUX_FRAMEWORK_RESET_INPUT_HOLD_S seconds and then releases it within 5
 * seconds. Whoever can reach the input and the power supply can erase the device, so the product
 * decides where the input is. The product owns the pin, the indicator and their drivers.
 */
typedef enum {
    CRUX_FRAMEWORK_RESET_INPUT_HOLDING = 0, /* active, not long enough yet */
    CRUX_FRAMEWORK_RESET_INPUT_RELEASE,     /* held long enough: release now */
    CRUX_FRAMEWORK_RESET_INPUT_CANCELLED,   /* released too early or too late; nothing changed */
    CRUX_FRAMEWORK_RESET_INPUT_ERASING,     /* do not remove the power */
    CRUX_FRAMEWORK_RESET_INPUT_DONE,        /* the device restarts */
    CRUX_FRAMEWORK_RESET_INPUT_FAILED,      /* repeat it, or prepare the device */
} crux_framework_reset_input_stage_t;

typedef struct {
    /* The level now. It must not block: a read that takes longer than 200 ms cancels the hold, and
     * one that does not return ends in a watchdog reset. */
    bool (*active)(void *user_data);
    /* A new stage, for the indicator. It must not block. */
    void (*show)(crux_framework_reset_input_stage_t stage, void *user_data);
    void *user_data; /* for both; may be NULL */
} crux_framework_reset_input_t;

/*
 * Give the input, once, before crux_framework_start(). The structure is copied; the functions and
 * user_data stay in use while the start function runs, on its thread. CRUX_FRAMEWORK_OK, or
 * CRUX_FRAMEWORK_ERR_INVALID_DESCRIPTOR without one of the two functions, or
 * CRUX_FRAMEWORK_ERR_ALREADY_STARTED on a second call or once the device starts; nothing changed.
 * An image with the option that never calls this logs an error and starts normally.
 */
crux_framework_status_t crux_framework_reset_input_set(const crux_framework_reset_input_t *input);

typedef enum {
    CRUX_FRAMEWORK_STATE_STARTING = 0,
    CRUX_FRAMEWORK_STATE_OPERATIONAL,
    CRUX_FRAMEWORK_STATE_DEGRADED,
    CRUX_FRAMEWORK_STATE_RECOVERY,
} crux_framework_state_t;

typedef enum {
    CRUX_FRAMEWORK_SERVICE_NETWORK = 0,
    CRUX_FRAMEWORK_SERVICE_STORAGE,
    CRUX_FRAMEWORK_SERVICE_ACCESS,
    CRUX_FRAMEWORK_SERVICE_CONFIGURATION,
    CRUX_FRAMEWORK_SERVICE_STATUS,
    CRUX_FRAMEWORK_SERVICE_TIME,
    CRUX_FRAMEWORK_SERVICE_WEB,
    CRUX_FRAMEWORK_SERVICE_CLI,
    CRUX_FRAMEWORK_SERVICE_COUNT,
} crux_framework_service_t;

typedef enum {
    CRUX_FRAMEWORK_HEALTH_ABSENT = 0, /* left out at build time */
    CRUX_FRAMEWORK_HEALTH_HEALTHY,
    CRUX_FRAMEWORK_HEALTH_DEGRADED, /* running with a reported failure */
    CRUX_FRAMEWORK_HEALTH_FAILED,   /* start failed or stopped */
} crux_framework_health_t;

#ifdef __cplusplus
}
#endif

#endif
