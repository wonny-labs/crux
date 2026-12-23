# Web contract and private HTTP adapter

This page is the reference for a developer who writes web routes with Crux or reviews how the server treats a request.
It gives the route contract, the server's own responses, the refusals, the bounds against slow clients, header capture and the design choices.
A route always has an access class, only generated routes run, and one server thread serves all clients, so every wait on it is bounded.

Owner: `components/web`.
Public header `<crux/web.h>`, usage target `crux::web`.
Adapter header `crux_web_adapter.h`, internal target `crux_web_adapter`.
A product starts the server through `<crux/web_zephyr.h>` (target `crux::web_zephyr`, Experimental, [ADR-0004](decisions/0004-product-composition-of-management-services.md)), with `crux_web_config_t` from `<crux/web.h>`.

**Physical verification: none.**
Behaviour is shown on Linux Host and on `native_sim`; RT1060 is compile and link only.
Timings come from `native_sim` through the native socket offload on a loaded, emulated machine, and are not device evidence.
The figures, browser checks and review decisions are in the [validation record](web-contract-validation.md).

Related pages: [sessions, CSRF and `Origin`](web-session.md), [status, configuration and account routes](web-management-apis.md), [network settings](network-settings-service.md), [reboot](reboot-service.md), [packaged assets](web-assets.md) and the [HTTPS composition](https-composition.md).
A composition that leaves the reboot service out has no reboot route.
Streaming upload has no contract ([Issue #188](https://github.com/wonny-labs/crux/issues/188)).

## How a request flows

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Zephyr server thread
    participant A as Adapter
    participant K as Portable core
    participant P as Session port
    participant X as crux_access
    participant H as Handler
    C->>S: request line and headers
    Note over S: No callback runs yet.<br/>A trickled header is invisible here.
    S->>S: exact pass, then wildcard pass in generated order
    alt no resource
        S-->>C: plain 404
    else wrong method
        S-->>C: plain 405
    else held by another client
        S-->>C: plain 409, then close
    else resource taken
        S->>A: first callback, with captured headers
        A->>K: start
        K->>K: form checks, then whole-path comparison, then body limit
        K->>P: authenticate, unless the route is public
        P-->>K: session, or a refusal
        K->>X: check the access class
        loop each body read
            S->>A: callback with the bytes read
            A->>K: data, which checks the whole-request deadline
        end
        K->>H: run once, with the whole body
        H-->>K: respond
        K-->>A: response with security headers
        A-->>S: response in pieces, under a deadline
        S-->>C: chunked response
    end
```

**The order in the core is a rule, and tests hold it.**
The whole path is compared with the route table before access is checked, so an unknown path says nothing about what a session may do, and costs no session lookup.

## Contract for a project

```c
#include <crux/web.h>

static crux_web_result_t on_pump_status(crux_web_request_t *request, crux_access_session_t session,
                                        void *context);

CRUX_WEB_ROUTE(pump_status, "/api/v1/app/pump", CRUX_WEB_GET, "app.pump.read", on_pump_status, NULL);
CRUX_WEB_ROUTE(pump_item, "/api/v1/app/pump/{id}", CRUX_WEB_GET, CRUX_WEB_SESSION, on_pump_item, NULL);
```

```cmake
crux_web_routes(app SOURCES src/pump_routes.c REVIEWED reviewed-routes.txt ZEPHYR_RESOURCES)
```

| Rule | How it holds |
| --- | --- |
| A route with no access class fails to compile | Six macro arguments, so leaving it out is a wrong count. The access argument is wrapped in empty string literals, so `NULL`, a number or a variable does not compile, and an empty string fails an assertion. |
| A route the macro did not make cannot run | Only the generated table reaches the core. A hand-made route with no access class is refused with `403`. |
| A route in a source not named to the build | Not in the table, so it is unreachable: fails closed |
| A route the scan saw but the compiler did not, such as in `#if 0` | Fails to link |
| A project sees no native header | `tests/web_consumer` builds as C17 and C++17 under `crux_assert_portable_consumer` and `crux_assert_access_consumer`, and `tests/native/web_http` builds its project route in a library with no Zephyr requirement |
| Public and session-only routes get a review | `crux_web_routes(... REVIEWED list)` fails the build otherwise, in both directions, and sees generated sources and any layout. An image with Zephyr resources must give a list. `scripts/check-web-routes.py` lists them, and holds what is tracked outside `tests/` to `components/web/reviewed-routes.txt`. |
| A source of routes may not `#define` or `#undef` a `CRUX_WEB_*` name | Also with a line continuation between the words. A continuation inside a word, or a header that the source includes, passes the scan; **the table comparison at start is the backstop**. |
| The route table is checked at start | `crux_web_start` checks the table and that `fnmatch` behaves, so a value changed by a macro, or a C library's own `fnmatch`, stops the start |

The route scan reads the named sources, not preprocessed output.

| Interface | Use | From |
| --- | --- | --- |
| `CRUX_WEB_ROUTE`, `CRUX_WEB_ROUTE_BODY`, `crux_web_path_param`, `crux_web_query`, `crux_web_content_type`, `crux_web_body_length`, `crux_web_read_body`, `crux_web_respond`, `crux_web_respond_error` | Routes of a project | `crux/web.h` |
| `crux_web_authenticate_t`, which returns `crux_web_auth_t` and sets the session | The session lookup | `crux/web.h` |
| `crux_web_add_header(request, "Set-Cookie", value)`, up to four headers and 384 bytes | Extra response headers | `crux/web.h` |
| `crux_web_request_head(request)` | `Origin` on login and `X-Crux-Request` on the poll | `crux_web_adapter.h` |
| `crux_web_start(const crux_web_config_t *)` | Start the server | `crux_web_adapter.h`; a product uses `<crux/web_zephyr.h>` |
| `crux_web_respond_static(request, status, headers, count, body, length)`, at most 11 headers | Static bytes, as `crux_web_assets()` uses ([web assets](web-assets.md)) | `crux_web_adapter.h`, `cmake/CruxWebAssets.cmake` |

The session is passed by value and is zero on a public route; every `crux_access` call refuses zero.

### Where the server listens

`crux_web_start()` takes the listen address from `bind_address`, the optional last member of `crux_web_config_t`. It is for an address that is known only at run time, such as one that a user saved.

| `bind_address` | The server listens on | If the text is not an address of an enabled family |
| --- | --- | --- |
| `NULL`, also when an initialiser leaves it out | `CONFIG_CRUX_WEB_BIND_ADDRESS`; every address if that is empty | `CRUX_WEB_ERR_FAILED` |
| A local address as text: dotted IPv4, or IPv6 with `CONFIG_NET_IPV6` | That address | `CRUX_WEB_ERR_INVALID_ARGUMENT`, also for an empty text |

- After a refusal the server does not listen at all. Zephyr's server alone would listen on every address for such a text.
- `0.0.0.0` and `::` are addresses, and mean every address of their family.
- The start copies the text, so it need not outlive the call. The first successful start fixes the address: a later start with another one returns `CRUX_WEB_ERR_FAILED`.
- The address must be on an interface when the server listens. If it is not, Zephyr's server thread logs the error and tries again, and `crux_web_start()` has already returned `CRUX_WEB_OK`.
- The address does not change the certificate. A client that uses an address which the certificate does not name gets a name error.

`tests/web/bind.c` tests the choice on Host, and `tests/native/web_http` the refusals on Zephyr's server.

**Sizes.** A copied response body is at most 4 KiB, `CRUX_WEB_RESPONSE_MAX`, in one buffer shared by all clients, because a response is sent before another callback runs.
A request body is at most `CRUX_WEB_BODY_BUFFER`, 1 KiB, per client, and 512 bytes on a route unless `CRUX_WEB_ROUTE_BODY` says otherwise.
A status document over 4 KiB is answered `503 not_ready` ([management APIs](web-management-apis.md)).

## Resources the build generates

| Zephyr server behaviour (v4.4.2) | What the generator does |
| --- | --- |
| A duplicate path answers `405` for the second method | One resource per path, with its methods merged |
| The exact pass runs first, then the wildcard pass takes the first match in section order | Numbered names, `crux_web_resource_0000`, which sort in the generated order |
| `FNM_LEADING_DIR` makes `/api/v1/session` match `/api/v1/session/attempt/x` | Every wildcard before every fixed path |
| A trailing `*` also matches deeper paths | Deeper before shallower, among wildcards and among fixed paths |
| Two wildcards of one depth could match one request, and then the holder is arbitrary | Refused at build time |

What the core takes from a request does not depend on which resource brought it there.
A resource mask holds only that path's methods, so that a partial `POST` cannot hold a `GET`-only route.
`HEAD` and `OPTIONS` are never in a mask, because the server answers a masked `HEAD` with `200` and runs no callback.

## Responses from the server, declared

These are sent before any Crux code runs, and they hold no JSON and no security header.
`tests/native/web_http` compares the first three byte for byte.

| Response | When | Bytes |
| --- | --- | --- |
| Plain `404` | A path with no resource | `HTTP/1.1 404 Not Found`, `Content-Length: 9`, `Not Found` |
| Plain `405` | A method outside the resource's mask, including `HEAD` and `OPTIONS`, and a deeper path under a route without that method, such as `GET /api/v1/session/x` | `HTTP/1.1 405 Method Not Allowed`, `Content-Length: 18`, `Method Not Allowed` |
| Plain `409` | Another client holds the resource. The connection then closes. | `HTTP/1.1 409 Conflict`, and no body |
| Plain `500` | A malformed request, or a URL over 255 bytes | `Internal Server Error` |
| Plain `426` | A request with `Upgrade`. The server then runs the resource, so the adapter closes first and no handler runs. | `Wrong upgrade` |
| No answer | A request of under 24 bytes waits for more until the header deadline or the inactivity timer, whichever ends first. A browser's request is always longer. | |

A deeper path under a route that has the method reaches the core and gets the JSON `404`, such as `/api/v1/status/x`.
A value equal to a fixed neighbour is shadowed: `GET /api/v1/config/save` gets the plain `405`, because the exact pass finds the fixed `POST` route first, so **a configuration parameter cannot be named `save`**.

## Answering early

The server finishes a response only when the request is complete, and adds a plain `500` after a callback error unless headers were sent.
So a refusal before the body has ended is written by the adapter as a complete response with `Connection: close`; the adapter then marks headers sent and returns an error.
This path answers `400`, `401`, `403`, `404` and `413` with the JSON form and the security headers.
A request with no body uses the server's own path and keeps its connection.
A client still sending when the socket closes may see a reset instead of the answer.

| Request | Answer | Reason |
| --- | --- | --- |
| A header dropped by the capture, or a captured header sent twice | `400 bad_request`, closed | A dropped header is never read as having no session, and a duplicate is ambiguous |
| `Transfer-Encoding: chunked` | `400 bad_request`, closed | The callback would get the raw chunk framing as body |
| A body on `GET` or `DELETE` | `400 bad_request`, closed | The server calls back once per read, which would run a handler twice |
| More or fewer bytes than `Content-Length` | `400 bad_request`, closed | The server passes its whole buffer, so these can be the next request's |
| `Content-Length` over the route's limit | `413 payload_too_large`, closed, before any session lookup | |
| Access refused at the check after a body of more than one read | The refusal, closed | The server's buffer may hold a password, and closing clears it |
| Pipelined requests in one read | The server joins their URLs and headers, and routes the joined path | `GET /api/v1 ...` then `GET /status ...` in one send gets `/api/v1/status`. Access applies to the joined path, with the headers of both, so a `Cookie` in either counts and a `Host` in both is a duplicate. No browser sends this. |
| A path parameter holding anything but unreserved characters, or `.` or `..` | JSON `404` | Nothing is decoded, so `%2F` and `%2e%2e` cannot become a path |
| A handler that returns with no response | `503 not_ready`, with `Retry-After` | The `ErrorCode` list has no code for it |

Refusal bodies use only the existing `ErrorCode` values of the shared specification.
That is why a dropped header is `400` and not `431`, a handler's own fault `503` and not `500`, the whole-request deadline closes with nothing sent and not `408`, and the core answers `404` for a wrong method that reaches it.

## Bounds and measurements

| Setting | Default | `tests/native/web_http` | What it bounds |
| --- | --- | --- | --- |
| `HTTP_SERVER_CLIENT_INACTIVITY_TIMEOUT` | 10 s | 3 s | An idle client |
| `CRUX_WEB_REQUEST_DEADLINE_MS` | 5,000 | 2,000 | Whole request, from first callback to last body byte |
| `CRUX_WEB_HEADER_DEADLINE_MS` | 10,000 | 2,000 | From a request's first byte to the end of its headers, or of a body the server answered itself ([patched server](#trickled-headers-the-header-phase-deadline)) |
| `CRUX_WEB_SEND_TIMEOUT_MS` | 250 | 500 | One socket send, not one response, on every accepted socket |
| `CRUX_WEB_RESPONSE_DEADLINE_MS` | 3,000 | 1,500 | One response, checked only between pieces |
| `HTTP_SERVER_MAX_CLIENTS` | 3 | 3 | Concurrent clients |
| `handler_limit_ms` | Set by the composition | 100 | Counted, since nothing can preempt a handler |

The defaults are not measured against a device.
`CONFIG_HTTP_SERVER_STACK_SIZE` defaults to 4,096 here and is **unmeasured**: `native_sim` threads run on host stacks, so it must be measured on a target.

What a slow or silent client can do within these bounds:

| Client behaviour | Bound |
| --- | --- |
| Trickles a body to a route | Closed on the first chunk after the request deadline, with nothing sent and no handler. The deadline returns `-ECONNABORTED`, because `-EAGAIN` would not close. |
| Sends part of a body, then silence | Closed by the inactivity timer. Until then the route is held and others get the plain `409`. **Anyone who can reach the port can do this, login included**, so network login can be kept busy by repeating it. The serial console is not affected. |
| Disconnects mid-request | The route is free at once, and the body is cleared |
| Trickles headers, or a body after the server's own answer, sent or timed out | Closed at the [header deadline](#trickled-headers-the-header-phase-deadline); a client that reconnects holds a slot for up to that long per connection, or [later after an answer that timed out](#a-body-after-the-servers-own-answer) |
| Never reads the server's own answer | Holds the server thread for at most [one send timeout per answer](#a-client-that-never-reads-the-servers-own-answer) |
| Holds idle keep-alive connections in all slots | Each holds its slot for one inactivity period; another client waits |
| Runs a slow handler | A handler stalls every client for as long as it runs; an overrun of `handler_limit_ms` is counted |
| Reads slowly | See [the slow reader bound](#the-slow-reader-bound) |

### The slow reader bound

The send timeout bounds one send, not a response.
All sends of one callback happen before the thread serves anyone else, so **the bound for one callback is the number of sends times the send timeout**, and with pieces, the response deadline plus that.

The number of sends depends on the Zephyr version.
At v4.4.2 the server made about twenty sends for a small response: the status line, three for each header, an end of headers, three for a chunk and a terminator.
v4.5.0 assembles the header block in a 128-byte buffer and gathers the rest with the chunk and terminator in one `sendmsg()`, so a small `/api/v1/status` response takes two sends on `native_sim`.

| Stack | What a send does when the reader is slow |
| --- | --- |
| Native socket offload | `nsos_wait_for_poll` waits out the whole timeout and returns 0, and the send then goes through if the socket has any room. So every send can cost the whole timeout. |
| Zephyr's own TCP, from source, not run | `http_server_sendall` loops on partial sends, so a reader opening its window a little costs up to the send timeout per partial send |

The worst case, counted with the v4.4.2 sends:

| Setting | Largest stall for one small response |
| --- | --- |
| Test image, 500 ms | 21 x 0.5 = 10.5 s |
| Default, 250 ms | 21 x 0.25 = 5.25 s, by that sum, not measured |
| Most headers on a response, 11 | (6 + 3 x 11) x 0.25 = 9.75 s, under the 10 s timer. `crux_web_respond_static` refuses more, and refuses a list without `Content-Type`, which the server would add as a twelfth for 10.0 s. |

The response deadline does not help here, because it is checked only between pieces, and a response of one piece has none.
A stall past the inactivity timer also closes another client's connection if it was idle or its request is unread, which loses that request; that client cannot tell this from a refusal.
So the default send timeout is 250 ms: it keeps one callback's worst stall under the inactivity timer.
**It is close to a TCP retransmit of about 200 ms, so an honest client on a lossy link can lose a response.**
Size it against the integrated image on a target; this is open, and will be measured in [Issue #197](https://github.com/wonny-labs/crux/issues/197).
Over TLS the bound is about [one send timeout](https-composition.md#the-conformance-suite-over-tls).

Responses go in 1 KiB pieces under the response deadline, so a large body is bounded.
The deadline can cut a large asset for a slow but honest client, so size assets and the deadline together ([budget](web-assets.md#budget-and-the-response-deadline)).

### A response that stops part-way

A send that fails with `-EAGAIN` is swallowed by the server (`http1_dynamic_response`, `handle_http_request`).
The client stays, with its holder and the adapter's slot, and the next byte it sends runs the callback again.
The adapter therefore records three values when a response begins, and **closes the client on a re-entry when any has changed**:

| Re-entry | What changes | Why |
| --- | --- | --- |
| A byte, or a request that arrives in one read | `client->data_len` | The parser stays past its header state, so the server does not take these bytes off before the callback |
| A request that arrives in two or more reads | `strlen(client->url_buffer)` | The first read sets the parser back to its header state, so on the last read the server takes the header bytes off and `data_len` returns to its recorded value. `on_url` appends every new URL. |
| Any of them, after another client's response | The store's generation | The core has built a response since |

**The generation is what keeps another client's bytes out** of a resumed response, because all clients share the response store.
`data_len` and the URL length do not catch every re-entry: Zephyr removes dot segments from the whole URL buffer when headers complete, so a split request can fold back to the same URL.
**Accepted limit:** alone, nothing tells that case from the server's own piece loop, and the client's old response resumes past the piece whose send failed, in a broken chunked stream.
It sends only bytes already built for this client under its access check, cannot carry another client's bytes, and only the client that caused it receives the broken stream.
Real `-EAGAIN` on Zephyr's own TCP stack has not been run; the `native_sim` suite injects it.

### Trickled headers: the header-phase deadline

Headers run no callback, so the adapter cannot see a client that is still sending them, and the inactivity timer restarts on every received byte.
Without a deadline, a client could hold a slot for as long as the parser accepts headers (80 KiB), and three such clients would block the web interface with almost no bandwidth.

The web adapter's build therefore applies `patches/zephyr/http-header-deadline.patch` to a copy of `http_server_core.c` ([patches README](../patches/zephyr/README.md#http-header-phase-deadline); [Issue #268](https://github.com/wonny-labs/crux/issues/268), option B).

- From a request's first byte until its headers are complete, received bytes do not extend the client's time. It is closed `CONFIG_CRUX_WEB_HEADER_DEADLINE_MS` after that byte, 10 s by default.
- A client idle between requests keeps the inactivity timer, and the deadline starts again with each request on a kept connection.
- It applies to a request to a static resource too, body included, because no callback runs for one. Crux registers dynamic resources only.
- **A client that reconnects still holds a slot for up to the deadline per connection**, or [later after an answer that timed out](#a-body-after-the-servers-own-answer), plus any time that other clients hold the server thread. So three clients in a loop can keep the interface busy, at the cost of a TCP connection, and over TLS a handshake, per period.

Rejected: declaring the limit only, and raising the client limit, which only raises the number of clients needed and costs RAM per client.

#### A body after the server's own answer

The server answers some requests itself, with a plain `404` or `405`, or with a `426` whose send timed out, and then stays in its request state while the body is incomplete.
No callback runs, so the request deadline cannot bound that body.
The header-phase deadline therefore goes on through it ([Issue #529](https://github.com/wonny-labs/crux/issues/529)): the client is closed, silently, at the deadline from the request's first byte.
A client that finishes the body in time keeps its connection, and the next request starts a new deadline.
The deadline also goes on when that answer's send times out, because the client does not read, whether the request is complete or not.
It goes on as well for a client whose earlier answer from a route timed out. That client still holds the route, but the server can answer its next request itself, with a `405`, or with a `426` that does not go out, for example. After a `426` that was sent, the server looks for the route as usual. The deadline ends only when a route's callback has run for the current request. Other clients get the plain `409` on the held route until the close.
The close can then come later than the deadline from the first byte, by up to two [plain answers' bounds](#a-client-that-never-reads-the-servers-own-answer), plus any time that other clients hold the server thread.
One is before the deadline starts, because the server starts it after it has handled the request's first read, the timed-out answer included. The other is at the end, because each piece the client sends makes the server try its answer again.
When such an answer was lost, the server closes the client as soon as it starts another request, also when that request arrives in one read with the rest of the body of the unanswered one, or when its first bytes arrived in the read whose answer was lost. Without that, the server would add the path and the headers of the new request to the old ones. Serving the new request afresh is rejected: the client could take its answer for the lost one, and over TLS on the Mbed profile the session still holds the lost answer and takes the next send for a repeat of it, so the new answer arrives without its beginning. That session can still send the lost answer when it closes. Neither the rest of a body nor line ends start a request: the server then tries the lost answer again, and the connection goes on if it goes out. The exception is an upgrade: line ends in the same read as its head close the client when its answer was lost, because the parser stops at the end of that head and the server cannot tell what follows it.
The server also closes the client when the answer did go out before the body was complete, or when none was tried yet in the middle of a trailer section, and the rest of the body and the next request arrive in one read. It cannot tell a lost `405` from one that went out, and it would join the two requests in each case. Requests that are read together before any answer is tried are still [joined](#answering-early).
Rejected: closing straight after the plain answer, because closing with unread request bytes can make TCP reset the connection and lose the answer (RFC 9112, section 9.6).

#### A client that never reads the server's own answer

The server sends on a blocking socket, and Zephyr sets no send timeout of its own.
A client that never reads could therefore block the server thread, and the inactivity timer would not end it: `shutdown(SHUT_RD)` does not wake a blocked send.
The patched server sets `CONFIG_CRUX_WEB_SEND_TIMEOUT_MS` on every socket it accepts, and closes a socket on which that fails ([Issue #729](https://github.com/wonny-labs/crux/issues/729)).

**The bound: one plain answer is normally one send, so it holds the server thread for at most one send timeout, two on the native socket offload.**
That is 0.25 s by default, or 0.5 s on the offload.
The answer is not always one send, because `http_server_sendall` loops on partial sends ([the slow reader bound](#the-slow-reader-bound)).

#### How a timed-out client is closed

A client that the inactivity timer or the header deadline ends is closed with a TCP reset, and its network context is free at once.
After an ordinary close, Zephyr would keep that context until the client closes its side too, or for [about 23 s](networking-contract.md#tuning-and-limits-for-products).
A connection that never gets a client slot, because none is free or its send timeout cannot be set, is reset as well.

- **Within one second of the server's last send, the close stays ordinary**, so that the end of an answer still arrives. A client that needs longer than that to receive an answer, and is then timed out, loses the rest of it.
- Every other close is ordinary, for example after a response with `Connection: close` or at the request deadline.
- A client that has closed its own side first, and does not acknowledge the server's FIN, is still waited for by Zephyr's TCP timers. So is one that does not complete the TCP handshake.
- A TLS handshake that fails is closed inside Zephyr's TLS sockets, which this does not change.
- On Zephyr v4.4.2, the line of the wolfSSL TLS sockets, every close stays ordinary, because that version ignores `SO_LINGER`.

`CONFIG_CRUX_WEB` selects `CONFIG_NET_CONTEXT_LINGER`, the *documented but optional* Zephyr feature behind this. The one-second rule is a *project-specific workaround*, because Zephyr does not say through TLS whether sent data was acknowledged.
Rejected: a linger time above 0, because `close` then blocks the one server thread, and a reset at every close, because it can lose responses.

### Flow control for large transfers

The server reads whenever a socket is readable, calls back with what it read, and offers no way to pause one client.
So the only back-pressure a callback has is to wait for room in a queue to a worker, and every other client waits with it.
A probe in the test image shows that this works: the stall is bounded by the slowest storage write, not by the transfer.
A streaming upload contract ([Issue #188](https://github.com/wonny-labs/crux/issues/188)) should take this form, with a time limit on the wait, and declare the storage stall.

### Latency

Each small response takes about 50 ms on `native_sim` with the v4.4.2 sends, from Nagle's algorithm and the delayed acknowledgement.
`TCP_NODELAY` is not set, and Zephyr's own stack is not measured ([sends of a small response](https-composition.md#sends-of-a-small-response)).

### TLS handshake stall

`accept` runs the TLS handshake on the server thread on both backends, bounded by `CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT`, which Crux sets to 2 s.
The request deadline does not help, since no callback runs.
See the [HTTPS composition](https-composition.md#stalled-handshake).

## Header capture

The capture holds seven headers, and a request whose capture dropped anything gets `400`.

| Header | Why | Largest value it holds |
| --- | --- | --- |
| `Cookie` | The session and token cookies, 113 bytes from a real browser | 511 |
| `Origin`, `Host` | CSRF and login checks | 128 each, reserved |
| `X-XSRF-TOKEN` | 256 bits in base64url | 64, reserved |
| `X-Crux-Request` | Required by the attempt poll | 2, reserved |
| `Content-Type`, `Content-Length` | Handlers, and the body limit before any read | 64 and 21, reserved |

`HTTP_SERVER_MAX_HEADER_LEN` is 512, the upstream maximum and the limit on any one value.
`CAPTURE_HEADER_BUFFER_SIZE` is 1,024 per client, because it also holds the names, and a build assertion checks that the sum fits.
Per client this is about 1.4 KiB more than the defaults.

**A device that shares an address with something else that sets many cookies can exceed 511 bytes.**
That client then gets `400` on every route until its cookies are cleared.

Browsers: Chromium and Firefox keep within these sizes over plain HTTP on `localhost`.
A real address and HTTPS may change `Origin` and `Host`, which the reservation allows for.
**Safari has no header capture run.**
One observation by hand, on the mock server of the web examples only: a `Secure` cookie set over plain HTTP did not work in Safari ([web session decision 14](web-session.md#decisions-taken-without-an-answer)).

## Limits of `native_sim`

| Finding | Effect | What Crux does |
| --- | --- | --- |
| The server passes Zephyr's `FNM_*` values to `fnmatch`. With `CONFIG_EXTERNAL_LIBC`, the `native_sim` default, that is the host's, where those numbers mean other flags: `*` crosses `/`, matching ignores case, and a fixed route matches no deeper path. | Deeper paths get the plain `404` where a target gets the JSON one. Enforcement stays correct, because the core compares the whole path. | The adapter has a build assertion against `CONFIG_EXTERNAL_LIBC`; an image selects `CONFIG_MINIMAL_LIBC`. **Every `native_sim` composition needs this.** |
| The native socket offload has no `shutdown`, so the server's inactivity timer does nothing | A client on the offload is never closed for inactivity | The web test image wraps that call. This is test code that depends on a private driver struct, and is not compared with Zephyr's own TCP stack. |
| The offload's send waits out its timeout and then sends if it can, so `-EAGAIN` hardly ever reaches the server | The part-way path is hardly reached | The test image wraps the send, and a probe route injects `-EAGAIN` |

Plain HTTP exists only as `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS`, which depends on `BOARD_NATIVE_SIM`; no other board can select it, and the target runner rejects it.
The wolfSSL profile uses `CONFIG_POSIX_API=y`; the web path itself adds only `POSIX_C_LIB_EXT`, for `fnmatch`.

## Tests

| Command | Level | Covers |
| --- | --- | --- |
| `scripts/test-web.sh host` | Host | `tests/web` on the real Web and Access cores with a fake transport, debug and sanitizers, clang-tidy, boundary check, generator tests, review lists |
| `scripts/test-web.sh native` | `native_sim` | `tests/native/web_http`: the real server and adapter with a Python client. Access is a double there. |
| `scripts/test-web.sh target mbedtls` | RT1060 compile | Links with wildcard resources. In CI, in the PSA workflow. |
| `scripts/test-web.sh target wolfssl` | RT1060 compile | Links on a Zephyr with the socket patch. Not in CI, because no default workflow selects a GPL stack. |

| Host suite | Covers |
| --- | --- |
| `routing.c` | Generated order, merged methods, wildcard order, JSON `404` on deeper paths, parameter rules, query, fixed over parameter, the server's plain answers as modelled |
| `enforcement.c` | Public, session and permission classes on real logins, denial events, forced change, session lookup outcomes, no port, dropped headers, a hand-made route, access checked again after a long body, the route table check |
| `requests.c` | Body assembly and limits, malformed and wrapping `Content-Length`, a chunk over the buffer, chunked, body on a bodyless method, mismatched length, upgrade, deadline, disconnect, pool bound and session reset, body cleared, extra headers reset, store generation, security headers, response rules |

The fake transport models the server's rules from its source, and the `native_sim` suite holds those rules to the real server.
