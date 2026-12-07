/* GET /api/v1/events. Placeholder for the red run of the test-first cycle: every request that
 * reaches the handler is answered 503 not_ready. */
#include "crux_web_adapter.h"

#include <crux/security_event.h>
#include <crux/web.h>

static crux_web_result_t on_events_get(crux_web_request_t *request, crux_access_session_t session,
                                       void *context)
{
    (void)session;
    (void)context;
    return crux_web_respond_error(request, 503, "not_ready");
}

CRUX_WEB_ROUTE(mgmt_events_get, "/api/v1/events", CRUX_WEB_GET, "events.read", on_events_get, NULL);
