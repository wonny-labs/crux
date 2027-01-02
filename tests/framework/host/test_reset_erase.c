/* SPDX-License-Identifier: Apache-2.0 */

/* The order of a factory reset (reset_erase.h) on a volume in RAM: an error at each call, and the
 * power cut before each one. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "reset_erase.h"
#include "storage_port.h"

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

enum { CALLS = 11 };

/* What is on the volume. */
static struct {
    bool app;
    bool files;
    bool logs;
    bool crashes;
    /* Left by an image from before the directories got their names of today. */
    bool old_app;
    bool old_sftp;
    bool old_logs;
    bool old_crashes;
    bool settings;
    bool temporary;
    bool accounts;
    bool identity;
} volume;

static unsigned calls;
static unsigned fails_at; /* the call that fails, from 1, or 0 */
static bool alone;        /* the temporary settings file was seen without the settings file */

/* False for the call that fails, which then changes nothing. A power cut before a call looks the
 * same to the volume, because no call comes after one that failed. */
static bool works(void)
{
    calls++;
    return calls != fails_at;
}

static bool empty(int root)
{
    if (!works()) {
        return false;
    }
    switch (root) {
    case STORAGE_PORT_APP_ROOT:
        volume.app = false;
        break;
    case STORAGE_PORT_FILES_ROOT:
        volume.files = false;
        break;
    case STORAGE_PORT_LOGS_ROOT:
        volume.logs = false;
        break;
    case STORAGE_PORT_CRASHES_ROOT:
        volume.crashes = false;
        break;
    case STORAGE_PORT_OLD_APP:
        volume.old_app = false;
        break;
    case STORAGE_PORT_OLD_SFTP:
        volume.old_sftp = false;
        break;
    case STORAGE_PORT_OLD_LOGS:
        volume.old_logs = false;
        break;
    case STORAGE_PORT_OLD_CRASHES:
        volume.old_crashes = false;
        break;
    default:
        CHECK(false);
        break;
    }
    return true;
}

static bool remove_settings(bool temporary)
{
    if (!works()) {
        return false;
    }
    if (temporary) {
        volume.temporary = false;
    } else {
        volume.settings = false;
    }
    alone = alone || (volume.temporary && !volume.settings);
    return true;
}

static bool erase_store(bool whole)
{
    if (!works()) {
        return false;
    }
    volume.accounts = false;
    volume.identity = volume.identity && !whole;
    return true;
}

static const reset_erase_port_t port = {empty, remove_settings, erase_store};

static reset_erase_stop_t erase(unsigned failing, bool whole)
{
    memset(&volume, 1, sizeof volume);
    calls = 0u;
    alone = false;
    fails_at = failing;
    return crux_framework_reset_erase(&port, whole);
}

static bool data_left(void)
{
    return volume.app || volume.files || volume.logs || volume.crashes || volume.old_app ||
           volume.old_sftp || volume.old_logs || volume.old_crashes || volume.settings ||
           volume.temporary;
}

int main(void)
{
    static const reset_erase_stop_t stops[CALLS + 1] = {
        RESET_ERASE_DONE,      RESET_ERASE_APPLICATION, RESET_ERASE_APPLICATION,
        RESET_ERASE_FILE_AREA, RESET_ERASE_FILE_AREA,   RESET_ERASE_LOGS,
        RESET_ERASE_LOGS,      RESET_ERASE_CRASHES,     RESET_ERASE_CRASHES,
        RESET_ERASE_SETTINGS,  RESET_ERASE_SETTINGS,    RESET_ERASE_ACCOUNTS};

    /* Everything but the identity goes. */
    CHECK(erase(0u, false) == RESET_ERASE_DONE);
    CHECK(calls == CALLS && !data_left() && !volume.accounts && volume.identity);
    /* With the whole store the identity goes too. */
    CHECK(erase(0u, true) == RESET_ERASE_DONE);
    CHECK(calls == CALLS && !data_left() && !volume.accounts && !volume.identity);

    for (unsigned failing = 1; failing <= CALLS; failing++) {
        for (unsigned whole = 0; whole <= 1u; whole++) {
            CHECK(erase(failing, whole != 0u) == stops[failing]);
            CHECK(calls == failing);
            /* The old accounts are valid for as long as anything of before is there. */
            CHECK(volume.accounts && volume.identity);
            CHECK(!alone);
            /* The repeat completes. */
            fails_at = 0u;
            CHECK(crux_framework_reset_erase(&port, whole != 0u) == RESET_ERASE_DONE);
            CHECK(!data_left() && !volume.accounts);
        }
    }
    printf("reset erase: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
