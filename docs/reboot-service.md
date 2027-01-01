# Reboot service

This page is the contract of the service that restarts a device when an authorised user asks for it.
It is for the developer who puts the service into a product and for the contributor who changes it.

`crux_system_reset()` does not flush storage or perform safe-state actions: its contract says so, and a native failure may hang.
A restart that a person asks for therefore goes through this service.
It checks who asks, lets the application refuse, records the request, gives events and saves a bounded time, asks the application again, and only then resets.

The interface is Experimental, and a composition may leave the service out.
Physical verification: no published board record exists for the reboot routes or for a reset through this service ([readiness](component-readiness.md#readiness-table)).

| To do this | Read |
| --- | --- |
| Put the service into a product | [What a composition needs](#what-a-composition-needs), then the [limits](#limits) |
| Decide when a restart is allowed | [The policy](#the-policy) |
| Choose what the restart waits for | [What "pending saves" means](#what-pending-saves-means) |
| Act just before the reset | [A final check before the reset](#a-final-check-before-the-reset) |
| Write a client | [One request](#one-request-from-the-browser-to-the-reset), [State](#state), [Routes](#routes) |

| Part | Where |
| --- | --- |
| Component and usage target | `components/reboot`, `crux::reboot` |
| Public header | `<crux/reboot.h>` |
| Routes | `components/web/management/web_management_reboot.c`, specified in [`web/api/openapi.yaml`](../web/api/openapi.yaml) |
| Kconfig options | [Secure management in a product](management-in-a-product.md#kconfig) |

## Structure

```mermaid
flowchart TB
    browser["Browser"] --> core["Web core: path, body limit, session, Origin, token, access class system.reboot"]
    core --> routes["web_management_reboot.c"]
    routes --> service["crux::reboot"]
    service -->|"crux_access_check"| access["crux::access"]
    service -->|"policy callback, or always-allow"| app["The composition's policy"]
    service -->|"private port"| events["security events, pending events"]
    service -->|"signal"| worker["Worker thread, low priority"]
    worker -->|"private port"| sleep["sleep"]
    worker -->|"wait sources the composition names"| sources["network settings, web save, the application's own"]
    worker -->|"private port"| reset["crux_system_reset"]
```

The ports are `components/reboot/src/reboot_port.h`, which no consumer includes. A provider of each is an object target that a
composition links by name.

| Port | Provider |
| --- | --- |
| `crux_reboot_port_reset` | `crux_reboot_system_reset`, over `crux_system_reset()` |
| `crux_reboot_port_sleep` | `crux_reboot_sleep`, on a Sync semaphore that is never given |
| `crux_reboot_port_events_pending` | `crux_reboot_security_events`, from the counts of `crux_security_event_get_stats()` |
| `crux_reboot_port_event` | `crux_reboot_security_events` |

## The policy

A composition that includes the service states its policy in the configuration that it gives `crux_reboot_start()`.

| `policy_kind` | Needs | Result of the start |
| --- | --- | --- |
| `CRUX_REBOOT_POLICY_UNSET`, which is zero, so a zeroed configuration | | `CRUX_REBOOT_ERR_NO_POLICY`. The service does not run. |
| `CRUX_REBOOT_POLICY_CALLBACK` | `policy` set | Starts. With `policy` NULL: `ERR_NO_POLICY`. |
| `CRUX_REBOOT_POLICY_ALWAYS_ALLOW` | `policy` NULL | Starts. With a callback beside it: `ERR_INVALID_ARGUMENT`, because it is two statements. |
| Any other value | | `ERR_NO_POLICY` |

A refused start leaves a service that is not there: a request, a read and the worker all answer not ready, which the routes show
as `503` `not_ready`. The failure is at start and not at build, because the build cannot see a value that a composition computes.

The callback `bool (*)(void *context, crux_reboot_refusal_t *refusal)` returns true to allow. To refuse it returns false and may
write a reason. It runs on the server thread for a request and on the worker thread for the second check, so it must be thread-safe
and quick, and must not call the service. It is not told which check it is: see [a final check before the
reset](#a-final-check-before-the-reset). It is not given the session: whether a machine may restart does not depend on who asks,
and the permission already decided that.

The reason is shown to a client in the `423` and in `GET`, so it is held to the same rule as a status text value: one to 63 bytes
of well-formed UTF-8 with no control character, ended inside the 64-byte buffer. Anything else, including empty text and text with
no terminator, is replaced by `Refused by the application`, so that a refusal never shows nothing and a callback's mistake never
reaches a client.

## One request, from the browser to the reset

```mermaid
sequenceDiagram
    participant B as Browser
    participant R as POST handler, server thread
    participant S as Service
    participant A as Policy
    participant W as Worker
    B->>R: POST /api/v1/system/reboot, cookie, token, Origin, no body
    R->>S: request(session)
    S->>S: system.reboot? Access records a denial
    alt another request is pending
        S->>S: event requested, nothing new starts, no policy
        S-->>R: OK
    else none is pending
        S->>A: first check
        alt refused
            S->>S: state refused, event refused
            S-->>R: REFUSED with the reason
            R-->>B: 423 reboot_refused, reason, closed
        else allowed
            S->>S: state pending, event requested, then the job can be taken
            S->>W: signal
            S-->>R: OK
        end
    end
    R-->>B: 202 pending, closed
    W->>W: sleep 1 s, so that the 202 has left
    loop every 50 ms, for at most 15 s
        W->>W: events pending? each wait source busy?
    end
    alt a blocking source is still busy
        W->>S: event failed, state failed
    else
        W->>A: second check
        alt refused
            W->>S: event refused, state refused with the reason
        else allowed
            W->>W: crux_system_reset
            Note over W: On a target it does not return. If it returns:
            W->>S: event failed, state failed
        end
    end
```

The answers of `POST`, in the order they are decided:

| Order | Condition | Answer |
| --- | --- | --- |
| 1 | The request has any body | `413` `payload_too_large`, from the core, before any session lookup. The route takes none. |
| 2 | No valid session | `401` `unauthorized` |
| 3 | The forgery checks fail | `403` `csrf_rejected` or `origin_rejected`, from the core |
| 4 | The session lacks `system.reboot`, or is under a forced password change | `403` `permission_denied`. The core records the denial, and nothing else runs. |
| 5 | The service is not started | `503` `not_ready`, with `Retry-After` |
| 6 | Another request is pending | `202` `{"state":"pending"}`. No policy runs, and nothing new starts. |
| 7 | The policy refuses | `423` `{"code":"reboot_refused","reason":"..."}` |
| 8 | A lock did not come in 20 ms | `503` `busy`, with `Retry-After`, and nothing changed |
| 9 | None of these | `202` `{"state":"pending"}` |

The connection closes after every answer to a `POST`, as after every update of the other management routes. The `423` is not a
`409`, so that a client that retries a bare `409` as busy cannot mistake a refusal for it.

## State

`GET` needs `system.reboot` as well, because the reset can return an error after the `202`. A `200` means that the device is still
running, so an answer alone is never success: success is a session that has become invalid, because sessions do not survive a reset.

```mermaid
stateDiagram-v2
    [*] --> None: boot
    None --> Pending: POST accepted
    Refused --> Pending: POST accepted
    Failed --> Pending: POST accepted
    None --> Refused: POST refused by the policy
    Refused --> Refused: POST refused by the policy
    Failed --> Refused: POST refused by the policy
    Pending --> Pending: POST accepted again, nothing new starts
    Pending --> Refused: the second check refuses
    Pending --> Failed: a blocking save stays in flight, a sleep cannot sleep, or the reset returns
    Pending --> [*]: the reset works, and the device restarts
```

| State | `GET` body | Meaning |
| --- | --- | --- |
| None | `{"state":"none"}` | No request since this boot |
| Pending | `{"state":"pending"}` | Accepted, and the reset has not happened. Also while the worker waits. |
| Refused | `{"state":"refused","reason":"..."}` | The policy refused, at either check. The state stays until the next accepted request. |
| Failed | `{"state":"failed"}` | The restart did not happen. No text: the operator's detail stays on the device. |

A refusal never cancels a request that was accepted meanwhile: a policy that changes its mind between two requests leaves the
earlier one to its own second check. The state of a finished request stays until the next accepted request replaces it.

## The worker, and the bounded wait

The order is a rule.

| Step | What the worker does | Bound |
| --- | --- | --- |
| 1 | Sleeps `CRUX_REBOOT_DELAY_MS`, so that the `202` has left the device. A sleep that cannot sleep ends the request as failed, with no reset. | 1,000 ms |
| 2 | Polls events and every wait source, then sleeps `CRUX_REBOOT_POLL_MS`, until none is pending | At most `CRUX_REBOOT_SETTLE_WAIT_MS`, 15,000 ms **of sleep**, in steps of 50 ms: 301 polls. The bound counts sleep time and not the time of the polls: [Wall time](#limits). A sleep that cannot sleep ends the request as failed, with no reset. |
| 3 | If a source that blocks the reset is still pending, ends the request as failed. The reset is not called, and the work is left alone. | |
| 4 | Asks the policy again, and ends the request as refused if it refuses | |
| 5 | Calls the reset. Whatever it returns is a restart that did not happen, and ends the request as failed. | |

The worker holds no lock while it sleeps, polls, asks the policy, or calls the reset. A request and a read made during any of these
get an answer at once.

| Constant | Value | Why |
| --- | --- | --- |
| `CRUX_REBOOT_DELAY_MS` | 1,000 | The answer of the request has to leave the device, on a server that answers one request at a time |
| `CRUX_REBOOT_SETTLE_WAIT_MS` | 15,000 | Longer than one Configuration save, which waits up to 5 s for its own lock and then writes. A network save is four of those in a row, and a failed one can add a fifth, so a slow one can be cut: it then stops the reset. |
| `CRUX_REBOOT_POLL_MS` | 50 | A save ends in milliseconds, and a poll is a few lock reads |
| `CRUX_REBOOT_LOCK_WAIT_MS` | 20 | The longest a server-thread call waits for the state's lock, which is held only to copy. The same as the other management routes. |
| `CRUX_REBOOT_WORKER_WAIT_MS` | 1,000 | The worker's wait for its signal. A request also signals, so this is only a missed-signal bound. |

The values are estimates and not figures from a target. A composition can override each at build time.
A change to one of the first three defaults also changes the suites, which pin them, and this page.

### What "pending saves" means

The service cannot see saves by itself, so the composition names what to wait for. Events need no entry: the service records them,
and it always asks the event port.

| Source | Pending while | Provided by | Blocks the reset at the bound |
| --- | --- | --- | --- |
| Security events | Recorded events have not been handed to Logging, by the counts of `crux_security_event_get_stats()` | The event port | No. The ring is RAM and a reset loses it anyway. This waits so that the lines of the request are written, which is not guaranteed. |
| A network settings save or recovery | Queued or running | `crux_network_settings_save_pending()` | Chosen by the composition, in `crux_reboot_wait_source_t.blocks_reset`. Recommended: yes. |
| A configuration save from the web routes | Queued or running | `crux_web_management_save_pending()` | Chosen by the composition. Recommended: yes. |
| The application's own save, or anything else | Whatever the composition's function says | The composition | Chosen by the composition |

These are **not** wait sources, and the service does not see them. A composition that wants the reset to wait for one writes a source
for it, and a reset that comes while one runs can cut it.

| Writer | Why it is not seen |
| --- | --- |
| The credential store's saves, with the accounts, keys and certificates | It holds its own lock across storage, and nothing here asks it |
| The TLS certificate's install and regeneration | Its lock is held across the save of the store, and nothing here asks it |
| The file service's writes and managed uploads | A file write in progress has no probe |
| A configuration save that a CLI session or the application starts, rather than the web route | Only the web routes' queue is asked. A save that is running holds the Configuration service's lock, which no probe polls, and one that is not queued by a route is not queued at all. |

```mermaid
flowchart TD
    start["Poll: events pending? each source busy?"] --> any{"Anything pending?"}
    any -->|"no"| go["Second check, then reset"]
    any -->|"yes"| bound{"15 s used?"}
    bound -->|"no"| sleep["Sleep 50 ms"] --> start
    bound -->|"yes"| block{"A source that blocks the reset is still pending?"}
    block -->|"no: events, or sources that do not block"| go
    block -->|"yes"| fail["Failed: event reboot_failed, no reset, the save left to finish"]
```

**Never lose a save in flight without saying so.** A save that ends during the wait is whole when the reset is called, also one that is accepted while the wait is running. A save that
does not end stops the reset, and `GET` and the event say so: the restart did not happen. The save is only asked about, so it is
still queued and still completes whole. What this does not cover is said in the [limits](#limits),
and the first of them is a save that is accepted after the last poll.

## A final check before the reset

A product may have to act only when the restart is about to happen, for example to write a retained marker that tells the next
boot that the restart was requested. Counting policy calls cannot find that moment: a job can end without the second check, and
a request made while another is pending usually adds no call. The calling thread can, so the product runs the worker on a thread
of its own:

1. State the policy with `CRUX_REBOOT_POLICY_CALLBACK`. Always-allow calls nothing, so a product that never refuses registers a
   callback that returns true.
2. Do not call `crux_reboot_start_worker()`: the Crux worker could then take the job. After `crux_reboot_start()`, one product
   thread calls `crux_reboot_work_once()` in a loop with a pause of about 1 s, which adds up to that much to the restart. The
   product chooses the thread's priority and stack (`CONFIG_CRUX_REBOOT_WORKER_PRIORITY` does not apply to it, and no stack
   figure has been measured). Where this page says worker, it is this thread.
3. That thread never calls `crux_reboot_request()`, so that every policy call on it is the second check. The callback compares
   the current thread with it (`k_current_get()` on Zephyr).
4. On that thread, a callback that allows writes the marker as its last action. The service's next step is the reset. Calls on
   other threads write nothing: a request that raced the accepted one can call the policy even after the second check, and it
   does not cancel the reset.
5. When `crux_reboot_work_once()` returns and the marker was written, the reset did not happen: clear the marker, and undo
   whatever else the callback did.

| What happens | Second check | `crux_reboot_work_once()` | The marker |
| --- | --- | --- | --- |
| No job to take: not started, none pending and announced, another caller has it, or the state's lock is late | Not made | False | Not written |
| The delay or a step of the wait cannot sleep (`NO_TIMER`) | Not made | True | Not written |
| A blocking source is still busy at the bound (`SAVE_IN_FLIGHT`) | Not made | True | Not written |
| The second check refuses | Made | True | Not written |
| Allowed, and the reset returns (`RESET_RETURNED`) | Made | True | Written: clear it |
| Allowed, and the reset works | Made | Does not return | The next boot reads it, then clears it |
| Allowed, and the reset hangs | Made | Does not return | Written. A later watchdog or operator reset may keep it: read it with the reset cause |

A request that finds a job pending calls no policy, and that job's second check decides. A request that finds it ended asks the
policy before it can start a new one. A refusal at the request starts no job. The marker write follows the callback's rules,
quick and with no call into the service, which a write to retained memory meets. The callback must also keep what it judged from
changing after it allows, because nothing asks again.

**Supervision on Zephyr.** The product thread reports no passes to
[the progress function](composition-interfaces.md#the-service-thread-progress), but each step of the settle wait inside
`crux_reboot_work_once()` reports `CRUX_SERVICE_THREAD_REBOOT_WORKER` on it. Supervise the thread with a channel of the
product's own, fed from its loop and, on that identifier, from the progress function, because the wait can outlast a short
channel period. Before the wait, a call can spend up to 1 s on the state's lock and then sleeps for 1 s with no report, so the
period must exceed the loop's pause plus those 2 s, with a margin.

## Routes

| Route | Access class | Success | Refusals |
| --- | --- | --- | --- |
| `GET /api/v1/system/reboot` | `system.reboot` | `200`, the state | `401`, `403`, `503` |
| `POST /api/v1/system/reboot` | `system.reboot` | `202` `{"state":"pending"}` | `401`, `403`, `413`, `423`, `503` |

The access class is a permission, so the core enforces it before the handler and records a denial, and the service checks it again.
Neither route is on `components/web/reviewed-routes.txt`, which lists session-only and public routes. A session under a forced
password change holds no permission, so it gets `403`. An unknown path under the route is `404`, and another method is the server's
plain `405`. `GET` is not closed after its answer.

A composition that includes the service names `CRUX_WEB_MANAGEMENT_REBOOT_ROUTES` to `crux_web_routes(... SOURCES ...)`. A
composition that does not has **no reboot route at all**, also when it starts the service.

## Security events

| Event | Class | When | Result | Fields |
| --- | --- | --- | --- | --- |
| `system.reboot_requested` (0x0900) | Change | An accepted request, including one made while another was pending. Recorded before the answer and before the job can be taken. | OK | User and channel from the session that asked |
| `system.reboot_refused` (0x0901) | Routine | The policy refused, at the request or at the check before the reset | DENIED | The same |
| `system.reboot_failed` (0x0902) | Change | The restart did not happen: the reset returned, a blocking save stayed in flight, or a sleep could not sleep | FAILED | The same |

The classes are those of the [security event contract](security-event-contract.md#identifiers). A request that can restart the machine is a change, so it is
still admitted when the ring is nearly full. A refusal changes nothing, so a flood of them must not push a change out. A failure is a
change because a reset that was dispatched may have partly acted, and an operator needs the record. An event carries no subject and
no reason: the reason is the application's text and stays in `GET` and the `423`. A denial of `system.reboot` is Access's
`access.permission_denied` and nothing here. The state of a request is set after its event is recorded, so a state that a client
reads has its record behind it. A session that ended before the worker ran leaves the event with no origin and no user.

## Concurrency and ordering

| Case | Result |
| --- | --- |
| Two `POST`s at the same time | Both `202`, one job, one reset, two `requested` events |
| A `POST` while the worker sleeps or polls | `202`, no policy call, no new job, one event, one reset in all |
| A `GET` while the worker sleeps or polls | `200` `pending`, at once |
| A `POST` that the policy would now refuse, while one is pending | `202`: the pending request's own second check decides |
| A job that ends while a `POST` is being handled | A `POST` that finds the job pending joins it in the same lock section. One that finds it ended asks the policy. Neither starts a job without a first check. |
| Several requesters and readers beside the worker | A reader sees only the states of [State](#state), and a reason only with `refused`. One worker carries out a job at a time. Every accepted request is recorded once, and every job that does not restart the device ends in one event. |
| A worker that comes by while the `requested` event is being recorded | Finds nothing: the job is taken only after its event |
| A session that ends, or loses its role, before the worker runs | The request is **not** cancelled: [design choices](#design-choices) |

## Limits

| Limit | Consequence |
| --- | --- |
| A save that is accepted after the last poll is not waited for | The second policy check, a callback, runs after the last poll, and the reset follows at once. A save queued in that gap is cut, or stays queued and is lost with the RAM. Nothing blocks new saves while a reboot is pending. |
| The wait is a bound and not a guarantee about events | The counts say that Logging was handed the lines, not that a backend wrote them. A lost-records report counts as a line and can make the count read low. On Zephyr the reset itself then calls `log_panic()` when logging is enabled and not in minimal mode, which writes out the records that still wait for the deferred logging thread before `sys_reboot`. A record that the native queue dropped is not brought back, and a backend that keeps its own buffer past its panic handler is not seen. |
| A save that outlives 15 s stops the reset | A slow Configuration save can be waited out and a slower one cannot. The request fails, says so, and can be made again. Crux gives no timing for a target. **A save that hangs for ever leaves only a power cycle or the watchdog.** There is no override: the framework's serial `reboot` command goes through this same service, so every later request fails the same way. [Design choices](#design-choices) has the reason. |
| A source that does not block lets the reset cut its work | The composition's choice, in `blocks_reset`. The application's own save needs its own entry, or it is not seen. |
| `crux_system_reset()` does not flush storage or run safe-state actions | Besides releasing its own metadata, it only writes out pending deferred log records on Zephyr (`log_panic()`); panic mode makes the remaining output blocking, so a large backlog on a slow UART lengthens the time to the reset. This service only gives events and the named saves a bounded time. Anything else is the application's, in its policy callback. |
| A `POST` can join a job whose outcome is already decided | The state stays `pending` until after the end event is recorded. A `POST` in that time gets `202` and records `system.reboot_requested`, possibly after the end event, but starts nothing. A refused or failed job then shows as such in `GET`, and the restart has to be requested again. |
| A native reset failure may hang | Only a watchdog or an operator recovers it. No state can be reported. |
| The policy callback runs on the server thread | A slow callback stalls every other client. It must be quick. |
| A reason is shown to anyone with `system.reboot` | It is the application's text, held to a character rule and a length and not to a meaning. |
| Saved network values apply at any later reset | A reboot applies them, which is what the network screen warns about: [network settings service](network-settings-service.md#limits). |
| The worker has no stop or join | A started worker runs until the reset. A second `crux_reboot_start()` after a success changes nothing and returns OK, so the policy and the wait sources cannot be changed. |
| Wall time from the request to the reset is 1 s plus up to 15 s of sleep, and more | The bound counts the time that the service sleeps, not the time of the polls. Each probe may wait up to 20 ms for its lock, so with two wait sources 301 polls can add 301 x 2 x 20 ms, about 12 s, and a sleep may return late. On a machine that must restart within a deadline, the policy decides, not this service. |
| A holder of `system.reboot` can fill the event ring with `system.reboot_requested` | Each accepted request is recorded, a duplicate while another is pending included, and the event is of the change class, so it is admitted into the ring's reserve. A flood of them can push other change events out, `system.reboot_failed` included, and they then show as `event.lost`. It is limited by one TLS handshake per `POST`, because the connection closes after every answer, and by the need for a valid session, the token and the permission: an unauthenticated flood never reaches the handler and records only what the core records. [Design choices](#design-choices) has the reason. |
| The service adds two semaphores, a mutex and a thread | The state's mutex, the worker's signal and the sleep provider's semaphore, and one worker thread at low priority. Crux gives no figure for the worker's stack or time, or for the time of the handlers on the server thread. |
| The `409` the server sends for a busy registered path | The server's own, with no body. No code here produces it. |
| The suites call the route handlers directly, without the HTTP server | No evidence exists for an image that serves the routes, for a browser against them or for a board. |
| The wait for saves is shown with a fake provider | No evidence exists for a real Configuration provider, or that a security event reaches a log before the reset. |

## Differences from the specification and the mock

- `413`: the specification does not list it for this operation, because its table of common forms covers it.
- `web/mock/server.ts`: the states of the mock follow the client's polls, and those of the device follow the worker. The device never shows a `reason` outside `refused`.

## What a composition needs

The start of the service, with a policy that can refuse and a save that blocks the reset:

```c
#include <crux/network_settings.h>
#include <crux/reboot.h>

#include <stdio.h>

extern bool machine_is_idle(void); /* The application's own judgement: thread-safe and quick. */

static bool restart_allowed(void *context, crux_reboot_refusal_t *refusal)
{
    (void)context;
    if (machine_is_idle()) {
        return true;
    }
    (void)snprintf(refusal->reason, sizeof refusal->reason, "The machine is running");
    return false;
}

static bool network_save_pending(void *context)
{
    (void)context;
    return crux_network_settings_save_pending();
}

/* Access and the security events have started. */
bool reboot_start(void)
{
    static const crux_reboot_wait_source_t sources[] = {
        {.busy = network_save_pending, .context = NULL, .blocks_reset = true},
    };
    static const crux_reboot_config_t config = {
        .policy_kind = CRUX_REBOOT_POLICY_CALLBACK,
        .policy = restart_allowed,
        .wait_sources = sources,
        .wait_source_count = sizeof sources / sizeof sources[0],
    };

    return crux_reboot_start(&config) == CRUX_REBOOT_OK &&
           crux_reboot_start_worker() == CRUX_REBOOT_OK;
}
```

| Item | Where |
| --- | --- |
| A statement of the policy: a callback that can refuse, or `CRUX_REBOOT_POLICY_ALWAYS_ALLOW`. Nothing else starts the service. | `crux/reboot.h`, [the policy](#the-policy) |
| Boot order: Access, the security events, `crux_reboot_start()`, then `crux_reboot_start_worker()` or the product's own thread | `crux/reboot.h`, [a final check before the reset](#a-final-check-before-the-reset) |
| The wait sources: the network settings and web save probes where those services run, the application's own save, and whether each blocks the reset | [What pending saves means](#what-pending-saves-means) |
| A provider of the reset: `crux_reboot_system_reset`. On a build that must never reset, the Host provider of `crux_system_reset()` returns not supported, so the same provider is a no-op that reports `failed`. | `components/reboot/CMakeLists.txt` |
| A provider of the sleep: `crux_reboot_sleep`. A provider of the event port and of the pending-events question: `crux_reboot_security_events`. | The same |
| `system.reboot` in the roles that may restart the device, and no other role | The product's policy |
| `CRUX_WEB_MANAGEMENT_REBOOT_ROUTES` named to `crux_web_routes(... SOURCES ...)`, and `crux::reboot` linked. Leave both out for no reboot route. | `components/web/management/sources.cmake` |

A composition that wants the web flow to run without restarting a simulator links the
Host reset provider, and then every request ends in `failed`, which is the documented no-op.

## Design choices

| Choice | Reason | Rejected alternative |
| --- | --- | --- |
| The service is a component of its own | It has its own policy, worker and ports | Put it in `components/system`, which `mgmt_status` links and which does not depend on Access |
| An unset policy fails `crux_reboot_start()`, not the build | The build cannot see a value that a composition computes. A refused start leaves nothing that answers. | A macro that a composition must define |
| The callback is not given the session | Whether a machine may restart does not depend on who asks | Pass the session, so that a policy can name a user |
| A request made while another is pending runs no policy, and is recorded | The log keeps who asked. The cost is that a holder of the permission can flood the event ring: [limits](#limits). | Record only the first request, or one event with a count, which changes what the log says |
| The composition names the wait sources, each with `blocks_reset` | The service cannot see saves, and Crux wants no generic registry | The service reads the Configuration and web components itself |
| At the bound, a blocking save that is still in flight stops the reset | A reset that cuts a save is the one outcome that loses data without saying so. A failed request can be made again. The cost is that a save that hangs for ever leaves only a power cycle or the watchdog. | Reset anyway at the bound, and say so in the event |
| A session that ends or loses its role before the worker runs does not cancel the request | To a browser, a lost session reads as a restart, so nobody would learn that the request was cancelled. The policy is the second check. | Check the permission again on the worker |
| The state is set after the event is recorded, and the job is taken only after its `requested` event | A state that a client reads has its record behind it | State first, as the network settings service does |
| A reset that returns is a failure, whatever it returns | A device that still runs did not restart | Trust a returned success |
| A reason that breaks the rule is replaced by a fixed text | The application's mistake must not become a `5xx` for a client | Fail the request |
| The routes have a small JSON writer of their own | A composition then needs no Configuration service for the reboot route | Link the management writer |
| A save probe whose lock does not come in time reads as pending | Without the two probes the wait could not see a queued save | Wait on the Configuration service's lock, which does not show a queued save |
| A sleep that cannot sleep fails the request | Otherwise the delay and the wait would return at once, and the reset would follow with nothing waited for | Create the semaphore at start, which needs one more port |
| The result of `crux_reboot_start()` must be used (`warn_unused_result`) | A composition that ignores it ignores an unset policy | Leave it to the reader of the header |

## Verification

The [test guide](../tests/suites.md) has the suites and their commands.
The [validation record](reboot-validation.md) has what each suite covers, the mutations, the results of the runs and the full list of decisions.
