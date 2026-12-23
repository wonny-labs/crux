/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The two progress ports that Crux supplies on Zephyr, over the real registration of the service
 * threads' progress. Every call reports the update. In an image with the update commands
 * (PROGRESS_WITH_COMMANDS) it also reports the console thread while a serial command is inside the
 * agent; the commands' answer is faked here.
 */
#include "harness.h"
#include "service_priority.h"
#include "update_agent_port.h"

#if defined(PROGRESS_WITH_COMMANDS)
#include "update_agent_management_port.h"

static bool on_console;

bool crux_update_management_on_console(void)
{
    return on_console;
}
#endif

static unsigned reports[CRUX_SERVICE_THREAD_COUNT];

static void record(crux_service_thread_t thread, void *context)
{
    (void)context;
    ++reports[thread];
}

/* The reports so far: @p update of the update, @p console of the console, none of another. */
static void expect_reports(unsigned update, unsigned console)
{
    for (unsigned i = 0; i < CRUX_SERVICE_THREAD_COUNT; ++i) {
        unsigned expected = i == CRUX_SERVICE_THREAD_UPDATE        ? update
                            : i == CRUX_SERVICE_THREAD_CLI_CONSOLE ? console
                                                                   : 0u;
        CHECK_INT(expected, reports[i]);
    }
}

int main(void)
{
    CASE("before a registration");
    crux_update_port_progress(CRUX_UPDATE_STATE_IDLE, 0u, 0u);
    expect_reports(0u, 0u);

    CASE("every call reports the update");
    CHECK_INT(CRUX_OK, crux_service_progress_register(record, NULL));
    crux_update_port_progress(CRUX_UPDATE_STATE_ERASED, 4096u, 65536u);
    expect_reports(1u, 0u);
    crux_update_port_progress(CRUX_UPDATE_STATE_TESTING, 0u, 0u);
    expect_reports(2u, 0u);

#if defined(PROGRESS_WITH_COMMANDS)
    CASE("a serial command also reports the console");
    on_console = true;
    crux_update_port_progress(CRUX_UPDATE_STATE_ERASED, 8192u, 65536u);
    expect_reports(3u, 1u);
    on_console = false;
    crux_update_port_progress(CRUX_UPDATE_STATE_ERASED, 12288u, 65536u);
    expect_reports(4u, 1u);
#endif
    return harness_finish("update_agent_progress");
}
