/* SPDX-License-Identifier: Apache-2.0 */
/* The security event store: the drain's sink over Crux File. It runs on the drain thread only, so
 * its state needs no lock, and its buffers are static to keep the drain's stack as it was.
 *
 * Files are events-NNNNNNNNNN.log, at most CRUX_SECURITY_EVENT_STORE_FILES of them. The files, the
 * rotation and the closing of a torn line are the shared part, components/file/src/line_files.h. */
#include "line_files.h"

#include <crux/security_event.h>
#include <crux/security_event_store.h>

#ifndef CRUX_SECURITY_EVENT_STORE_FILE_BYTES
#define CRUX_SECURITY_EVENT_STORE_FILE_BYTES 16384
#endif
#ifndef CRUX_SECURITY_EVENT_STORE_FILES
#define CRUX_SECURITY_EVENT_STORE_FILES 4
#endif

_Static_assert(CRUX_SECURITY_EVENT_STORE_FILE_BYTES >= 1024 &&
                   CRUX_SECURITY_EVENT_STORE_FILE_BYTES <= 1048576,
               "a file holds 1 KiB to 1 MiB, so that it holds several of the longest lines");
_Static_assert(CRUX_SECURITY_EVENT_STORE_FILES >= 2 && CRUX_SECURITY_EVENT_STORE_FILES <= 32,
               "a rotation keeps at least the file before the new one");

#define PREFIX "events-"

_Static_assert(sizeof(PREFIX) - 1u <= CRUX_FILE_LINES_PREFIX_MAX, "a file name fits its buffer");

static char text[CRUX_SECURITY_EVENT_LINE_MAX + 1u];
static const crux_file_lines_config_t config = {
    .prefix = PREFIX,
    .file_bytes = CRUX_SECURITY_EVENT_STORE_FILE_BYTES,
    .files = CRUX_SECURITY_EVENT_STORE_FILES,
    .text = text,
    .line_max = CRUX_SECURITY_EVENT_LINE_MAX,
    .sync_each_line = true, /* A line is on the volume before the drain forms the next one. */
};
static crux_file_lines_t store;

static bool store_write(void *context, const char *line, size_t length)
{
    (void)context;
    return crux_file_lines_write(&store, line, length) == CRUX_FILE_OK;
}

static void store_close(void *context)
{
    (void)context;
    (void)crux_file_lines_close(&store); /* Each line was synced, so there is nothing to report. */
}

static const crux_security_event_sink_t store_sink = {store_write, store_close, NULL};

crux_status_t crux_security_event_store_attach(crux_file_root_t root)
{
    crux_status_t status = crux_security_event_set_sink(&store_sink);
    if (status == CRUX_OK) {
        /* The drain has not started, so nothing else uses the store. Each line was synced, so there
         * is nothing to report. */
        (void)crux_file_lines_init(&store, &config, root);
    }
    return status;
}
