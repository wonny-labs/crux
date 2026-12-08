/* A composition that does not name the events source has no events route, though the event core
 * runs and the session holds events.read. This core is built from the same sources as the route
 * suite's, except that its route table does not name web_management_events.c. */
#include "events_web.h"

#include <crux/web.h>

extern const crux_web_route_t *const crux_web_route_table[];
extern const size_t crux_web_route_count;

static void the_route_table_has_no_events_route(void)
{
    CHECK(crux_web_route_count > 0u);
    for (size_t index = 0; index < crux_web_route_count; ++index) {
        const crux_web_route_t *route = crux_web_route_table[index];

        if (strstr(route->path, "/events") != NULL ||
            strcmp(route->access, CRUX_SECURITY_EVENT_PERMISSION_READ) == 0) {
            printf("  unexpected route %s\n", route->path);
            CHECK(false);
        }
    }
}

static void a_request_for_it_finds_nothing(void)
{
    const fake_reply_t *reply;

    web_events_setup();
    web_events_emit(CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, CRUX_SECURITY_EVENT_DENIED, NULL,
                    NULL);
    reply = web_events_get(web_events_jar("admin"), NULL);
    CHECK(reply->status == 404);
    CHECK(strstr(reply->body, "seq") == NULL);
}

int main(void)
{
    web_events_run_case("the route table has no events route", the_route_table_has_no_events_route);
    web_events_run_case("a request for it finds nothing", a_request_for_it_finds_nothing);
    return web_events_finish("web_events_no_route");
}
