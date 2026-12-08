# GET /api/v1/events of Issue #110, decision S7, on the real Web core, session module and Access core,
# and the instrumented security event core of tests/security_event with its controlled clocks. All of
# these exist only when Crux builds its own tests.
#
# Two cores are built from the same sources, and they differ in one thing: whether the route table names
# the events route. The first does, for the route suites. The second does not, and shows that a
# composition that leaves the source out has no events route.
find_package(Threads REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# The event core's suites reach Time, Logging and the Sync and Thread creators through these wraps.
# Each control passes through to the real function unless a case says otherwise.
set(_web_events_wraps
    crux_monotonic_now crux_realtime_get_snapshot crux_log_write crux_mutex_create
    crux_semaphore_create crux_semaphore_give crux_semaphore_take crux_thread_create
    crux_thread_sleep_for crux_is_in_isr)
list(TRANSFORM _web_events_wraps PREPEND "-Wl,--wrap=" OUTPUT_VARIABLE _web_events_wrap_options)

function(crux_web_events_core target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "ROUTES")
    add_library(${target} STATIC ${CRUX_WEB_SOURCES} ${CRUX_WEB_SESSION_SOURCES}
        ${CRUX_WEB_SESSION_ROUTES} ${ARG_ROUTES}
        ../fake_transport.c ../session/session_test.c ../session/test_routes.c events_web.c)
    target_include_directories(${target} PUBLIC . .. ../session ../../../components/web/src
        ${CRUX_WEB_SESSION_DIR} ${CRUX_WEB_MANAGEMENT_DIR})
    target_compile_definitions(${target} PUBLIC CRUX_WEB_TESTING=1 CRUX_WEB_EXCHANGE_MAX=3
        CRUX_WEB_SESSION_MAX=10 PRIVATE _GNU_SOURCE)
    target_link_libraries(${target} PUBLIC crux_web_adapter crux_web_api security_event_test_core
        crux_interrupt crux_access_test_composition crux::sync crux::thread Threads::Threads)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    crux_web_routes(${target} SOURCES ${CRUX_WEB_SESSION_ROUTES} ${ARG_ROUTES} ../session/test_routes.c
        FAKE_MANIFEST REVIEWED reviewed-routes.txt)
endfunction()

crux_web_events_core(crux_web_events_test_core ROUTES ${CRUX_WEB_MANAGEMENT_EVENTS_ROUTES})
crux_web_events_core(crux_web_no_events_test_core)

function(crux_web_events_suite name core)
    add_executable(web_events_${name} ${name}.c)
    target_link_libraries(web_events_${name} PRIVATE ${core})
    target_compile_options(web_events_${name} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    target_compile_definitions(web_events_${name} PRIVATE _GNU_SOURCE)
    target_link_options(web_events_${name} PRIVATE ${_web_events_wrap_options})
endfunction()

crux_web_events_suite(routes crux_web_events_test_core)
add_test(NAME Web.events_routes COMMAND web_events_routes)
set_tests_properties(Web.events_routes PROPERTIES TIMEOUT 240)

crux_web_events_suite(no_route crux_web_no_events_test_core)
add_test(NAME Web.events_no_route COMMAND web_events_no_route)
set_tests_properties(Web.events_no_route PROPERTIES TIMEOUT 60)

# What the route answers, held to the schemas and statuses of the merged specification, with negative
# controls.
crux_web_events_suite(openapi_fixture crux_web_events_test_core)
add_test(NAME Web.events_openapi
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/check_openapi_events.py
        --fixture $<TARGET_FILE:web_events_openapi_fixture> --root ${PROJECT_SOURCE_DIR})
set_tests_properties(Web.events_openapi PROPERTIES TIMEOUT 120)

# scripts/test-web.sh builds a fixed list of targets and then runs every Web.* test, so a test outside
# the list would be "Not Run". Building web_reboot_routes builds these too, until the list names them,
# as tests/web/session does for its later suites.
if(TARGET web_reboot_routes)
    add_dependencies(web_reboot_routes web_events_routes web_events_no_route
        web_events_openapi_fixture)
endif()
