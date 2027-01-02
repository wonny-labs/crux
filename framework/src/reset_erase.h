/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RESET_ERASE_H
#define RESET_ERASE_H

/*
 * What a factory reset removes from the volume and in which order (specification section 5.3), once
 * for the command "factory reset" and for the reset input, so that the two cannot differ. The
 * composition zone gives the calls (framework/compose/access_start.c); a host test gives ones that
 * fail and lose their power (tests/framework/host/test_reset_erase.c).
 *
 * The accounts go last: their erase opens the first-account setup, which must never be open while
 * the files, settings or logs of before are still on the volume.
 */

#include <stdbool.h>

/* Where the erase stopped. */
typedef enum {
    RESET_ERASE_DONE = 0,
    RESET_ERASE_APPLICATION, /* the directory "state", or "app", its old name */
    RESET_ERASE_FILE_AREA,   /* the directory "update", or "sftp", its old name */
    RESET_ERASE_LOGS,        /* the directory "log", or "logs", its old name */
    RESET_ERASE_CRASHES,     /* the directory "crash", or "crashes", its old name */
    RESET_ERASE_SETTINGS,    /* the settings file and its temporary file */
    RESET_ERASE_ACCOUNTS,    /* the accounts, or the whole credential store */
} reset_erase_stop_t;

typedef struct {
    /* crux_framework_root_reset() of root_clear.h. */
    bool (*empty)(int root);
    /* Remove the settings file or its temporary file. True when it is not there afterwards. */
    bool (*remove_settings)(bool temporary);
    /* Erase the accounts and keep the device identity, or erase the whole credential store. */
    bool (*erase_store)(bool whole);
} reset_erase_port_t;

/* Remove everything, and stop at the first call that fails. */
reset_erase_stop_t crux_framework_reset_erase(const reset_erase_port_t *port, bool whole_store);

#endif
