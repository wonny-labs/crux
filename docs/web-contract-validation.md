# Web contract and HTTP adapter: validation record

Status: record of the `native_sim` and browser results behind the web contract ([PR #266](https://github.com/wonny-labs/crux/pull/266), 5 November 2026), with later results of Issues #268, #529 and #729 up to 9 December 2026.
The current rules and limits are in [Web contract and private HTTP adapter](web-contract.md); this record is not their home.

## What exists

| Part | State | Evidence |
| --- | --- | --- |
| Public contract, access class compile rule | Built | Host, boundary check |
| Route generator and review list | Built | Python tests, Host, `native_sim` |
| Portable core: whole-path comparison, form checks, enforcement, body, deadline | Built | Host on the real Access core |
| Adapter over the Zephyr HTTP server | Built | `native_sim`, plain HTTP on loopback |
| Wildcard resources on RT1060 | Compile and link only | Mbed TLS and wolfSSL profiles, not run |
| Login, sessions, CSRF and `Origin` rules | **Built** in #186: see [web-session.md](web-session.md). This suite still uses stand-ins. | Host, and `native_sim` in `tests/native/web_session` |
| Status, configuration and account routes | **Built** in #187: see [web-management-apis.md](web-management-apis.md). Host, and served over HTTPS by [the services image](native-management-services.md) on `native_sim`. | Host, `native_sim` |
| Network settings routes | **Built** in #213: see [network-settings-service.md](network-settings-service.md). Host, and served by [the services image](native-management-services.md) on `native_sim`, which links no Configuration provider. | Host, `native_sim` |
| Reboot routes | **Built** in #214: see [reboot-service.md](reboot-service.md). Routes: Host only. No `native_sim` image serves them, not even [the services image](native-management-services.md). The [RT1060 Mbed management image](rt1060-mbed-management-image.md) composes them and has not run. A composition that leaves the service out has no reboot route. | Host |
| Access core on Zephyr | **Faked** by a double in this suite. The real core runs on `native_sim` in [the services image](native-management-services.md), and its fake ports on Host | |
| Socket shutdown on `native_sim` | **Shimmed in the test image**, see [below](web-contract.md#limits-of-native_sim) | |
| A send that returns `-EAGAIN` on `native_sim` | **Injected in the test image** by a wrapped send, because the offload rarely produces one | |
| TLS handshake stall | **Measured on both profiles in #185**, and bounded at 2 s: [HTTPS composition](https-composition.md#stalled-handshake) | `native_sim` |
| Streaming upload contract | Not built. A probe in the test image measures it, and #188 chooses the contract | |
| Anything on a board | Not run. Hardware needs separate approval | |

## Measurement conditions

Evidence is `native_sim/native/64`, on the host's TCP stack through the native socket offload, in an emulated container
on a loaded machine, with plain HTTP. **None of this is device evidence**, and each result scales with the settings. The
test image uses shortened settings, in the first row. The revision and raw output are in the pull request.

## Measurements

| Measurement | Level | Result | Bound and declaration |
| --- | --- | --- | --- |
| Whole request deadline, Host | Host | A trickled body stays open up to the deadline, and closes on the first chunk after it, with no handler | |
| Trickled body, one byte every 200 ms | `native_sim` | Closed at 2.02 s with nothing sent, no plain `500`, and the login route free straight after | At most the deadline plus the gap to the next chunk, and that gap is at most the inactivity timer. The deadline returns `-ECONNABORTED`, because `-EAGAIN` would not close. |
| Silent partial body | `native_sim` | Closed at 3.02 s by the inactivity timer | The route is held, and others get the plain `409`, until then. Anyone who can reach the port can do this, including to login, so network login can be kept busy by repeating it, as the frontend design declares. The serial console is not affected. |
| Disconnect mid-request | Host and `native_sim` | Route free within 10 ms of a FIN or a reset, and on Host the body cleared | The registered resources get the server's release, which a fallback resource would not |
| Trickled headers (Slowloris), three clients, one byte per second | `native_sim` | Before the header deadline, all three outlived four inactivity periods, 12.3 s, and a fourth client was served only when they stopped, after 12.0 s. With it, the case expects each closed at the deadline, 2 s in the suite, and the fourth client served; the result is recorded in the pull request that adds the deadline | See [below](web-contract.md#trickled-headers-the-header-phase-deadline). A client that reconnects holds a slot for up to the deadline per connection. |
| Trickled body after the server's plain `404` or `405`, three clients that read the answers, one byte per second | `native_sim` | The cases expect each closed at the header deadline from its first byte, 2 s in the suite, and a fourth client served; the result is recorded in the pull request that adds the bound ([#529](https://github.com/wonny-labs/crux/issues/529)) | See [below](web-contract.md#a-body-after-the-servers-own-answer). A body to a wrong path that ends within the deadline keeps its connection. For a client that never reads, see the next row. |
| A client that never reads, asking only for a path with no resource | `native_sim` | Before the send timeout moved to accept, another client waited past the 2.5 s bound until the case reset the reader, plain and over TLS. With it, plain: another client's largest wait 1.03 s, and the server closed the reader. Over TLS: the case passed, and 0 of 80 repeats failed after the reader's receive buffer was set to 4,096 bytes, as reported by the implementer and not independently verified ([#732](https://github.com/wonny-labs/crux/pull/732)) | One plain answer holds the thread for at most one send timeout, two on the native socket offload. See [below](#a-client-that-never-reads-the-servers-own-answer). |
| Client slots, three idle keep-alive connections | `native_sim` | A fourth request waited 3.0 s | An idle browser connection holds a slot for one inactivity period. A real browser's eight parallel requests all succeeded through three slots. |
| Slow handler, 500 ms | `native_sim` | Another client's largest wait 506 ms, against a median of 48 ms, and the overrun counted | A handler stalls every client for as long as it runs |
| Reader that reads nothing, 8 MB body (slow-read attack) | `native_sim` | Another client's largest wait 2.09 s | See [the slow reader bound](web-contract.md#the-slow-reader-bound) |
| Reader that drains 20 KB/s, 8 MB body | `native_sim` | Another client's largest wait 1.76 s. The response was cut by its deadline, and counted. | By the source, without pieces this would hold the thread for the whole body. That was not run. |
| Silent reader with a full socket, small responses | `native_sim` | Another client's largest wait about 10.2 s, about 20 sends at 0.5 s each, in the attempts that reach it. With no room at all a send fails instead, and the server closes that reader on its next request, so the case tries up to four times. In some runs, as the timer allows, another client's connection was closed meanwhile. | **The worst case.** See below. |
| A send that returns `-EAGAIN`, then more from that client | `native_sim`, injected | Closed within a second, with none of another client's bytes | See [below](web-contract.md#a-response-that-stops-part-way) |
| A send that returns `-EAGAIN`, then silence | `native_sim`, injected | Closed by the inactivity timer at 2.81 s | |
| Stop just after the deadline | `native_sim` | Closed 7 ms after the byte that found it late, well before the inactivity timer | A `-EAGAIN` here would not close, and a mutation control shows this case fails then |
| A reader that stops, then drains | `native_sim` | Released after 1.97 s in this run, by the response deadline. | **Not a stalled reader**, since the case drains. It varies between the response deadline and the inactivity timer, so the case records which. The stalled reader's own figure is the row with the injected `-EAGAIN` above. |
| Flow control probe, see below | `native_sim` | Another client's largest wait 211 ms | The stall is the storage stall |
| Baseline | `native_sim` | Median 50 ms, on an otherwise idle server | See below. This is not on the server thread. |

## Trickled headers and the server's own answers

The owner chose option B of Issue #268 on 2026-11-14: a build-local patch of the Zephyr server,
`patches/zephyr/http-header-deadline.patch`, which the web adapter's build applies to a copy of `http_server_core.c`
([patches README](../patches/zephyr/README.md#http-header-phase-deadline)). From the first byte of a request until its
headers are complete, gated on the server state and the HTTP/1 parser state, received bytes no longer extend the time the
client has: it is closed `CONFIG_CRUX_WEB_HEADER_DEADLINE_MS` after that byte, 10 s by default, one period of the default
inactivity timer. A client idle between requests keeps the inactivity timer, and the deadline starts again with each
request on a kept connection. The rejected options were to declare the limit, or to raise the client limit, which only
raises the number of clients needed and costs RAM per client.

### The server's own answers

The server answers some requests itself, before any callback, for example with a plain `404` for a path with no resource
or a plain `405` for a method outside the mask. It then stays in its request state while the body is incomplete, and every byte
restarts the inactivity timer. No callback runs, so the request deadline cannot bound that body. The owner decided on
2026-12-07 ([Issue #529](https://github.com/wonny-labs/crux/issues/529)) that the header-phase deadline goes on through
such a body: the patched server closes the client `CONFIG_CRUX_WEB_HEADER_DEADLINE_MS` after the request's first byte,
silently, as for trickled headers. A client that finishes the body in time keeps its connection, and the next request
starts a new deadline. The rejected alternative was to close straight after the plain answer: closing with request bytes
still unread can make TCP reset the connection and lose the answer at the client (RFC 9112, section 9.6), and the
server's plain answer carries no `Connection: close`.

#### A client that never reads the server's own answer

The server sends on a blocking socket, and Zephyr sets no send timeout of its own. Until
[Issue #729](https://github.com/wonny-labs/crux/issues/729), the adapter set `SO_SNDTIMEO` only in a route callback, so
the server's plain answers went out with none. A client that asked only for a path with no resource and never read
filled its window and the server's send buffer, and then blocked the server thread in a send, and so every client. In the
`native_sim` case another client waited past the 2.5 s bound, plain and over TLS, until the case reset the reader. By the
source, the inactivity timer does not end it: it calls `shutdown(SHUT_RD)`, which does not wake a blocked send.

## Flow control probe

The server reads whenever a socket is readable and calls back with what it read, and it offers no way to pause one
client. So the only back-pressure a callback has is to wait for room in a queue to a worker, and every other client waits
with it. A bare resource in the test image measures this, with a queue of 2 KiB in 256-byte chunks, and a worker that takes
5 ms per chunk and 200 ms every sixteenth, like a sector write.

| Result, 32 KiB upload | Value |
| --- | --- |
| Time | 3.74 s |
| Longest wait of the callback | 210 ms |
| Another client's median and largest wait | 49.6 ms and 211 ms |
| Data lost | None. The queue never overflowed. |

So flow control works on the single thread as a stall bounded by the slowest storage write, and not by the transfer. #188
should take this form, with a time limit on the wait, and declare the storage stall as the stall of other clients. The
design's fallback of pausing other clients during writes is what this is.

## Header capture checks

| Check | Level | Result |
| --- | --- | --- |
| Chromium 152 in an Electron host, over a loopback forward to the image: cookies set by a response, then `fetch` with the CSRF and poll headers | `native_sim`, by hand | `POST`: Cookie 113, Origin 22, Host 15, X-XSRF-TOKEN 43, X-Crux-Request 1, Content-Type 16, Content-Length 1. `GET` sends no `Origin`. Eight parallel requests all `200`. |
| Firefox 159.0.1 headless, `tests/native/web_http/firefox_capture.py`, in the same container as the image: a page whose own script makes those requests | `native_sim`, by hand | The same lengths in every field. `GET` sends no `Origin`. Eight parallel requests all `200`. |
| The same shape with a browser's other headers, as a fixture, one byte per send | `native_sim` | Every value intact |
| Longest Cookie, 511 bytes, and one more | `native_sim` | Accepted, then `400` |
| A capture overflow across headers | `native_sim` | `400` |
| Other headers of 2,000 bytes | `native_sim` | Ignored |
| Safari | Not run | Header capture was not run in #186 either: Safari cannot run unattended on the machine that did #186. A by-hand observation of a `Secure` cookie on the mock is under the paragraph below |

**Safari has not run** for header capture, because it cannot run unattended here. One observation exists: on 2026-11-08, by hand, on the mock server of the web examples only, a `Secure` cookie set over plain HTTP did not work in Safari ([web session decision 14](web-session.md#decisions-taken-without-an-answer)). Firmware served over HTTPS in Safari was not run. Both browsers above ran over plain HTTP on `localhost`, so a real address, and HTTPS, may
change `Origin` and `Host`, which the reservation above allows for. Other cookies on the device's address are a browser's
own: a device that shares an address with something else that sets many cookies can exceed 511 bytes. That client then
gets `400` on every route, and clearing its cookies fixes it.

## Signatures that the other web components use

The table was written for the issues that followed #184, and each now uses these. `Issue` names the one that introduced the use.

| Issue | What it uses | From |
| --- | --- | --- |
| #186 | `crux_web_authenticate_t`, which returns `crux_web_auth_t` and sets the session | `crux/web.h` |
| #186 | `crux_web_start(const crux_web_config_t *)` | `crux_web_adapter.h`, and for a product `<crux/web_zephyr.h>` (target `crux::web_zephyr`, ADR-0004 phase 1a), with `crux_web_config_t` in `<crux/web.h>` |
| #186 | `crux_web_request_head(request)`, for `Origin` on login and `X-Crux-Request` on the poll | `crux_web_adapter.h` |
| #186 | `crux_web_add_header(request, "Set-Cookie", value)`, up to four headers and 384 bytes | `crux/web.h` |
| Every composition | `crux_web_routes(app SOURCES ... REVIEWED list ZEPHYR_RESOURCES)`, whose list is mandatory with resources, and which fails the build on a public or session-only route that is not on it | `cmake/CruxWebRoutes.cmake` |
| #187, projects | `CRUX_WEB_ROUTE`, `CRUX_WEB_ROUTE_BODY`, `crux_web_path_param`, `crux_web_query`, `crux_web_content_type`, `crux_web_body_length`, `crux_web_read_body`, `crux_web_respond`, `crux_web_respond_error` | `crux/web.h` |
| #189 | `crux_web_respond_static(request, status, headers, count, body, length)`, at most 11 headers, with the packager generating a source of `CRUX_WEB_ROUTE` uses that it names to `crux_web_routes`. **Built:** `crux_web_assets()` does both, see [web assets](web-assets.md). | `crux_web_adapter.h`, `cmake/CruxWebAssets.cmake` |
| #188 | Nothing yet: the probe above is its starting point | |

## Decisions taken without an answer

| Decision | Narrower choice | Alternative |
| --- | --- | --- |
| Session passed by value, zero on a public route | Every `crux_access` call refuses zero, and no pointer can be null | The design's sketch took a pointer |
| Refusal bodies use only existing `ErrorCode` values | No change to the shared specification, so `400` for a dropped header, not `431`, and `503` for a handler's own fault, not `500` | A new code, in one reviewed PR that both tracks rebase onto |
| A mismatch of a fixed path's method gives the server's `405`, and the core answers `404` if one ever reaches it | No `method_not_allowed` code exists | A wider mask, which would let any client hold a `GET` route with a partial `POST` |
| A resource mask holds only that path's methods | A partial `POST` cannot hold a `GET`-only route, so `GET /api/v1/session/x` gets the plain `405` and not the JSON `404` | Every method on every resource, at the price above |
| Whole-request deadline closes with nothing sent | The specification allows a closed connection, and no client but a trickling one sees it | `408`, which has no code |
| Path parameters hold unreserved characters only, with no decoding | Removes encoded traversal for every later route | Decoding per route. A file name with a space would need this, and rule F4 keeps those out. |
| Duplicate captured headers are refused | No ambiguity over which one a check reads | First or last wins |
| One copied response buffer shared by all clients | A response is sent before another callback runs, so one suffices, and it saves RAM | One per client |
| Responses go in 1 KiB pieces with a deadline | A large body is bounded, which the send timeout alone does not do. #189: 3 s can cut a large asset for a slow but honest client, so its size and this deadline are set together, and [the packager's budget](web-assets.md#budget-and-the-response-deadline) states the largest asset that fits. | A send on one call, with no bound on a slow reader |
| Default send timeout 250 ms, not 1,000 | Keeps one callback's worst stall under the inactivity timer | A longer timeout is kinder to a poor link |
| `crux_web_start` checks the route table, and that `fnmatch` behaves | A value changed by a macro between the scan and the compiler, or a C library's own `fnmatch`, stops the start | Trust the build |
| A source of routes may not `#define` or `#undef` a `CRUX_WEB_*` name, also with a line continuation between the words | The scan and the compiler mostly read the same thing. A continuation inside a word, such as `#def` then `ine` on the next line, passes the scan, and so does a header the source includes. **The table comparison at start is the backstop.** | |
| `ZEPHYR_RESOURCES` needs `REVIEWED` | Every real image then has its public and session-only routes held to a list | An optional list, which a project could forget |
| `/api/v1/config/save` shadows a parameter named `save` | Follows from the server's exact pass, so declared | Move fixed routes elsewhere, in #187 |
| The route scan reads named sources, not preprocessed output | Simple, and it fails closed in both directions above, and start compares the two | A scan of compiled objects |
| Plain HTTP exists only as `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS`, which depends on `BOARD_NATIVE_SIM` | No other board can select it, and the target runner rejects it | |
| Inactivity and other defaults left at upstream's or chosen here | Unmeasured against a device, and sized in #197 | |
| `CONFIG_HTTP_SERVER_STACK_SIZE` 4,096 | **Unmeasured.** `native_sim` threads run on host stacks, so a reading there means nothing. It must be measured on a target. | |
| The wolfSSL profile uses `CONFIG_POSIX_API=y`, as the provider decision records | The web path itself adds only `POSIX_C_LIB_EXT`, for `fnmatch` | |
