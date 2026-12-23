# HTTPS composition on the Wolf and Mbed TLS profiles

This page is the reference for a developer who composes or reviews the HTTPS listener of Crux web management.
It gives the declared TLS profile, its settings, limits and sizing, and the decisions that are still open.
The listener speaks TLS 1.3 only, with one cipher suite, on both TLS profiles, and offers no plain HTTP.

**Physical verification: none.**
The behaviour here is shown on Linux Host and `native_sim`, and the RT1060-EVKB result is compile and link only (interim result, decision W18).
Handshake time, memory and the target value of the connect timeout need a separately approved physical run.
Every timing on this page is a `native_sim` figure: the host's TCP stack and an emulated, loaded machine.
It says nothing about a target.
The runs, their figures and the review decisions are in the [validation record](https-composition-validation.md).

## What the composition holds

| Item | In the reference configuration |
| --- | --- |
| Listener | The web adapter over Zephyr's TLS sockets |
| TLS profile | [Declared below](#declared-tls-profile), set on the listener by the adapter |
| `NET_SOCKETS_TLS_CONNECT_TIMEOUT` | 2,000 ms whenever `CRUX_WEB` is on, set in `zephyr/Kconfig` ([stalled handshake](#stalled-handshake)) |
| Certificate | Whatever is under `CRUX_WEB_TLS_SEC_TAG`. With no certificate there, nothing listens. |
| Test image | `tests/native/web_https`, one image per profile, on the [management composition](native-management-composition.md) |
| Test-only inputs of that image | The declared test certificate, a first account made by calling serial provisioning directly, [test-only entropy and key confidentiality](native-management-composition.md#declarations), and a [FIN fix](#abrupt-close-and-the-cpu-spin) in the socket offload |
| Sessions and CSRF in that image | **Faked**: a cookie names one of two real sessions. Crux's own are in [web sessions](web-session.md) and run over HTTPS in [the services image](native-management-services.md). |
| Roles in that image | The composition's roles also hold `network.read`, `network.write` and `app.pump.read`, which the suite's routes use |
| Wolf profile in CI | Not run, because a default workflow must not fetch a GPL stack. Its checks are local only, and on the pinned Zephyr v4.5.0 they do not run today ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)). |
| Browsers | Firefox is a [check by hand](#a-real-browser). Chrome runs the [web examples end to end](web-e2e-native.md). Safari has no run. |

## How a connection runs

```mermaid
sequenceDiagram
    participant C as Client
    participant L as Listener, TLS 1.3, one suite
    participant S as Server thread
    participant A as Adapter and core
    participant X as Composition: Access, services
    C->>L: TCP connect, queued by the host
    S->>L: poll, then accept
    Note over S,L: The handshake runs inside accept,<br/>on the one server thread, for up to<br/>NET_SOCKETS_TLS_CONNECT_TIMEOUT = 2 s
    L-->>C: ServerHello, the certificate
    alt handshake fails or times out
        S-->>C: alert or close, and the thread goes on
    else established
        C->>S: request records
        S->>A: callback with captured headers
        A->>X: session from the cookie, crux_access_check
        X-->>A: allowed or refused
        A-->>S: response in pieces
        S-->>C: one TLS record per server send
    end
```

## Declared TLS profile

The Zephyr HTTP server asks its socket for `NET_IPPROTO_TLS_1_2`.
Mbed TLS reads that as a minimum and the wolfSSL socket patch reads it as exact, so the two profiles would differ.
The adapter therefore creates the listener itself, through the server's `socket_create` hook, with `NET_IPPROTO_TLS_1_3` and a cipher suite list.
Each accepted socket copies both, and the server is unchanged.

| Item | Mbed profile | Wolf profile | How it is held |
| --- | --- | --- | --- |
| Versions | TLS 1.3 | TLS 1.3 | `NET_IPPROTO_TLS_1_3`, a minimum on Mbed and exact on Wolf, so 1.3 alone on both |
| Cipher suites | `TLS_AES_128_GCM_SHA256` | `TLS_AES_128_GCM_SHA256` | `TLS_CIPHERSUITE_LIST` on the listener. RFC 8446 makes this suite mandatory for every TLS 1.3 client. |
| Key exchange groups | P-256 | P-256 and X25519 | What each library offers. Neither socket backend has a group option at the pin. Both offer only elliptic-curve groups. |
| Certificate | In the test image: the declared test certificate, P-256 ECDSA, `CN=localhost` | The same | `crux_native_management_tls_test_credentials` |
| Peer certificates | Not asked for | Not asked for | Server default, as the design says |
| Record size | 16 KiB in and out | wolfSSL's default | A browser may send 16 KiB records, and a smaller size [loses its data](native-management-composition.md#tls-probe) |
| HSTS, redirect, plain listener | None | None | The [listener check](#no-plain-http-listener-and-no-redirect) |

A source check, `tls_profile_errors` in `scripts/check-web-boundary.py`, holds the version and the suite, because a Mbed run cannot see their loss.
A product that wants other versions or suites changes the adapter, under review.

### HelloRetryRequest on Mbed

Browsers send their first key share for X25519, and Chromium sends no P-256 share at all.
The Mbed profile has no X25519, so a browser reaches it only after a HelloRetryRequest for P-256.
`case_tls_hello_retry` holds that path with OpenSSL's client.
No browser test is known to exercise it.

### Checked on the wire

`tests/native/web_https/https_driver.py` makes each handshake with `openssl s_client`, which offers one version, suite or group at a time.
It checks that the accepted set equals the declared one.

| Offered | Mbed | Wolf |
| --- | --- | --- |
| TLS 1.0, 1.1, 1.2 | Refused, `protocol_version` alert | Refused, `protocol_version` alert |
| TLS 1.3 | Accepted, `TLS_AES_128_GCM_SHA256` | Accepted, `TLS_AES_128_GCM_SHA256` |
| `TLS_AES_256_GCM_SHA384`, `TLS_CHACHA20_POLY1305_SHA256`, `TLS_AES_128_CCM_SHA256`, `TLS_AES_128_CCM_8_SHA256` alone | Refused, `handshake_failure` | Refused, `handshake_failure` |
| P-256 | Accepted | Accepted |
| P-384, P-521, X448, ffdhe2048 | Refused | Refused |
| X25519 | Refused | Accepted, and chosen when a client offers it first |
| A client that trusts another certificate | Refuses the server | Refuses the server |
| X25519 first, P-256 second, a share for X25519 alone | Completes on P-256, after a HelloRetryRequest | Completes on X25519 |
| Python's client with defaults | TLS 1.3, `TLS_AES_128_GCM_SHA256`, the declared certificate byte for byte | The same |

## No plain HTTP listener and no redirect

| Check | Result, both profiles |
| --- | --- |
| Listening sockets of the image's process, from its descriptors and `/proc/net/tcp*` | One. The offload binds IPv6 with IPv4 mapped when the image has both, so it shows in `tcp6`. |
| A plain HTTP request to that port | No byte of HTTP back and no `Location`, then the connection ends when the handshake fails |
| An image started with no certificate under the service's tag | The TLS layer refuses the tag, so **nothing listens** and a connect is refused. No fallback to plain text. |
| Build | `CRUX_WEB_PLAIN_HTTP_FOR_TESTS` depends on `BOARD_NATIVE_SIM`, the HTTPS image does not set it, and `scripts/test-web.sh https` fails if it does |

The listener check is a snapshot: it reads the image's sockets once.
It does not watch for a listener opened and closed at another moment.
The build checks hold at all times.

## The conformance suite over TLS

The cases of `tests/native/web_http/test_driver.py` run against the HTTPS image, with each client wrapped in TLS.
The driver changes only how a client connects, and an `ssl` end of stream reads as a plain one.
TLS cases follow, then the Firefox check when a browser is given, and two images that start apart.

**One case stays open on Wolf**: `deadline_then_silent_closes_before_inactivity`, on the [late first read](#the-280-late-first-read-wolf-reads-a-new-connections-first-request-late).
The driver excuses only that case's "not closed within" assertion, and any other failure fails the run.

Two plain-text cases measure what one send costs when a reader stops.
The stack differs over TLS, so the HTTPS driver runs a TLS variant that holds the same properties and records the mechanism.

| Case | Plain text on the offload | Over TLS | The variant holds |
| --- | --- | --- | --- |
| `slow_reader_small_responses` | Each send waits out its timeout and then goes through | The socket beneath TLS is non-blocking. The TLS layer waits once for room, up to `SO_SNDTIMEO`, then returns `-EAGAIN`, which stops the response. | Another client waits at least 0.8 and at most 2 send timeouts, and a send returned `-EAGAIN` |
| `slow_reader_with_progress` | The response deadline cuts the response | A send's `-EAGAIN` or the deadline cuts it, whichever comes first | The response is cut, another client's wait stays within the bound, and one of the two stopped it |

So over TLS the [slow-reader bound](web-contract.md#the-slow-reader-bound) is about one send timeout per response.

## Negative handshakes

After each case the next request must arrive within a declared bound: 0.5 s on Mbed and 2.5 s on Wolf.
The Wolf bound is loose because of the [late first read](#the-280-late-first-read-wolf-reads-a-new-connections-first-request-late), and is to be narrowed when that is fixed.

| Case | Both profiles |
| --- | --- |
| Bad version (a TLS 1.2 client) or bad cipher | Refused, and the next request is served |
| No certificate | No listener, connect refused |
| Untrusted certificate, client side | The client refuses |
| Abrupt close after a request, mid-handshake by FIN or by reset, or mid-request | No CPU spin with the [FIN fix](#abrupt-close-and-the-cpu-spin), and the next clients are served |

## Settings and sizing

### Abrupt close and the CPU spin

This is a **`native_sim` limit, not a target one**.
The native socket offload reports a peer's FIN as `POLLIN` alone, and Mbed TLS reads the end of the stream as "a partial record, try again".
`zsock_poll` with no timeout then never returns, and the Mbed profile serves no further client.
Python's `ssl` and many browsers send no `close_notify`, so this is the ordinary end of a connection.
The Wolf profile is not affected.

Zephyr's own TCP reports `POLLHUP` once the peer has closed (`sock_is_eof` in `sockets_inet.c`), and the server closes a client on `POLLHUP`.
**The fix is in test images only.**
`tests/native/web_https/nsos_rdhup.cmake` builds a copy of the offload's host side, `nsos_adapt.c`, that also asks `epoll` for `EPOLLRDHUP` and reports it as `POLLHUP`.
It applies after a SHA-256 check of the upstream file, and the West checkout is not edited.
The case `offload_fin_control` runs without the fix and fails if the limit stops holding, so that the copy can then be dropped.
The change is worth offering upstream.

### Stalled handshake

The handshake runs inside `accept` on the server thread, on both backends.
A client that connects and sends nothing, or part of a ClientHello, holds every other client until the timeout.

**Declared: `NET_SOCKETS_TLS_CONNECT_TIMEOUT` is 2,000 ms whenever `CRUX_WEB` is on.**
The value is a proposal from `native_sim`, until there is RT1060 evidence.

| Point | Reading |
| --- | --- |
| Compute on RT1060 | Not measured. From public figures for software P-256 on a Cortex-M7 at 600 MHz, an ECDHE and an ECDSA signature should take well under a second. This is an estimate that the physical run must replace. |
| Network | One TCP retransmission of 200 ms to 1 s still fits on a local network |
| A browser and a self-signed certificate | The browser aborts that handshake at once and shows its warning. The user's decision is not inside a handshake, and the browser connects again after it. |
| What it bounds | One stalled connection stops every client for at most 2 s, and a client can repeat it. **It is a bound, not a defence.** |
| What else it bounds | The `configdefault` applies to the whole image, so **every outbound TLS connect in an image with `CRUX_WEB` also fails after 2 s**. No Crux component connects out over TLS. A product that does sets the option itself. |

### Heap and the client limit

**Mbed profile: `MBEDTLS_HEAP_SIZE` = connections x 34,912 B + 3,576 B for one handshake, plus a margin for the other PSA users.**

- For the three clients of `HTTP_SERVER_MAX_CLIENTS` that is 108,312 B, so the configured 120,000 B leaves about 11.7 KB for PSA work beside TLS.
- Scale it with `HTTP_SERVER_MAX_CLIENTS`. A listener alone takes no session buffers.
- The figures come from a 64-bit host, and a 32-bit target's are somewhat smaller.
- `tests/zephyr/web_compile/mbedtls.conf` compiles RT1060 with this heap and 16 KiB records. A smaller record size would lose a browser's data.

**Wolf profile:** wolfSSL allocates through `malloc`.
With the minimal C library, which the adapter needs for Zephyr's `fnmatch`, that is the bounded arena of `COMMON_LIBC_MALLOC_ARENA_SIZE`.

- The declaration is the RT1060 compile's 131,072 B arena, **not a measurement of 16 KiB records**: only small records were measured.
- By estimate, three connections at 16 KiB records and a handshake need about 75 KB of it.

On both profiles `NET_SOCKETS_TLS_MAX_CONTEXTS` must hold the listener and the clients (4 for three clients; the images keep 6).

| At the limit | Behaviour |
| --- | --- |
| A fourth client while three hold their slots | Waits in the host's backlog, because the server stops polling the listener at its limit, and is served when a slot frees |
| A client when the heap is full | `accept` fails: the handshake ends with an end of stream or a reset, with no HTTP. The server goes on. |

### Sends of a small response

The headers of a response could be passed in one value to make fewer sends, each of which is its own TLS record.
**Decision: do not.**

- The delay of a small response is Nagle's algorithm with the delayed acknowledgement, which `TCP_NODELAY` removes, not the number of sends.
- Over TLS the slow-reader bound is already about one send timeout.
- Joining headers relies on the server writing a header value verbatim, CR LF included. That is a header injection path, and it hides the other headers from the server's `Content-Type` check.

From Zephyr v4.5.0 the server assembles the header block in one buffer, so both forms make the same number of sends.
`tls_sends_of_a_small_response` requires them to be equal.

`TCP_NODELAY` is not set: Nagle's effect on Zephyr's own TCP stack is not measured.
If a target shows the same wait, it is one `setsockopt` per client in the adapter.

## A real browser

`https_driver.py --firefox` drives headless Firefox over Marionette, in the same container as the image.
Marionette alone does not accept the self-signed certificate, so the driver writes the profile entry that a user's "accept the risk" leaves.
The test certificate is `CA:TRUE`, so it cannot be trusted as a server's certificate any other way.
Over HTTPS the browser sends `Origin` as `https://` and the host and port, inside the 128 bytes that the [header capture](web-contract.md#header-capture) reserves.
Chromium and Safari are not part of this check.

## The #280 late first read: Wolf reads a new connection's first request late

**Open, not explained** ([Issue #280](https://github.com/wonny-labs/crux/issues/280)).
On the Wolf profile the server answers a new connection's first request late, by up to about 1 s, and by about 1 s when the server has just closed another client.
Nothing uses the CPU meanwhile, and a kept connection's later requests are not affected.
The Mbed profile shows none of it.
Whether it exists on a target, or with Zephyr's own TCP, is unknown.

A packet capture shows the request arriving and the server silent until the answer, so the wait is in the image.
Ruled out: a CPU cost per connection, the offload's poll interval, data read ahead during the handshake, the handshake loop's wait, and the abrupt close.

Effects on the checks, both removed when it is fixed:

- `deadline_then_silent_closes_before_inactivity` is a known limit on Wolf for its "not closed within" assertion only. It still runs and its result is recorded. When that assertion fires first, the case's later checks (the close sends nothing, and the route is free again) do not run, so a close that sent data would be masked in that run.
- The Wolf next-request bound is 2.5 s, loose against the largest wait seen.

## How a product applies the wolfSSL patch

The terms of the wolfSSL socket patch are not confirmed for storing it in this public repository ([patches README](../patches/zephyr/README.md)).

| Option | Fit |
| --- | --- |
| A. A build-time copy, as `scripts/prepare-wolf-tls-zephyr.sh` and `scripts/test-web.sh` make for tests | Used by every Crux check. Fetches the patch at a pinned revision and checks hashes. Not for a product build: it downloads at build time. |
| **B. Recommended for a product: the product's own West manifest pins a Zephyr fork with the patch applied**, at the merged tree that `scripts/test-web.sh` checks | One reviewed commit, no download at build time, and the licence question stays with the product, which needs a commercial wolfSSL licence anyway |
| C. Zephyr's `west patch` with the patch in a product repository | Fine once its terms are confirmed. Crux cannot hold it here. |

Option B is a recommendation, not an adopted decision: it is a product decision of the owner.

## Limits

| Limit | Effect |
| --- | --- |
| With the minimal C library, the server and the offload declare `strpbrk`, `strcasecmp` and `strdup` implicitly (seen at Zephyr v4.4.2) | A pointer returned as `int` is cut to 32 bits on a 64-bit host. It works because the buffers are in low static memory. The plain HTTP image has the same warnings. A 32-bit target does not truncate. |
| Nagle and the delayed acknowledgement delay each small response on the offload | A page of several requests feels slow |
| The CI run covers the Mbed profile only | Wolf results are local |
| Marionette does not accept the self-signed certificate | The Firefox check writes the override that a user's acceptance writes |

## Approvals needed

All four are open.

| # | Approval | Options |
| --- | --- | --- |
| A1 | The conformance suite's one open case on Wolf (the [late first read](#the-280-late-first-read-wolf-reads-a-new-connections-first-request-late)) | Accept the software result as partly met with Issue #280 open, or have it explained first |
| A2 | **TLS 1.3 only**, a security and compatibility decision | Keep TLS 1.3 only (the narrower choice and the current default), or the alternative below |
| A3 | [How a product applies the wolfSSL patch](#how-a-product-applies-the-wolfssl-patch) | Options A to C |
| A4 | A separately approved physical run | RT1060 handshake time, memory, and the connect timeout's target value |

### TLS 1.3 only: who cannot connect

Current browsers, current curl and OpenSSL, WinSCP, Python and Go all have TLS 1.3.
These clients do not, by their published support, not tested here:

| Client | TLS 1.3 |
| --- | --- |
| Windows 10's SChannel, and so on Windows 10: Windows PowerShell 5.1 (`Invoke-WebRequest`), .NET Framework applications, and the inbox `curl.exe`, which uses SChannel | No. Windows 11 and Windows Server 2022 have it. |
| Java before 8u261 | No |
| Android before 10, and applications on its platform TLS | No |
| Embedded clients on old TLS stacks | Varies |

**Alternative:** TLS 1.2 and 1.3 on both profiles.
On Mbed that is the server's own `NET_IPPROTO_TLS_1_2`.
On Wolf it needs the socket patch changed to a method that allows both versions with 1.2 as the minimum, which the patch does not offer at the pin.
TLS 1.2 would then need its own declared suite, `ECDHE-ECDSA-AES128-GCM-SHA256`.

## What a composition still has to do or measure

| Area | What holds, and what is open |
| --- | --- |
| Login and sessions | `https_authenticate` in `tests/native/web_https/src/main.c` is a test stand-in. Use Crux's [web sessions](web-session.md) with their CSRF and `Origin` checks. To run the plain cases over TLS, set `test_driver.TLS`. |
| Assets | Over TLS a response stops at the first send that cannot finish within the send timeout, so a slow client gets a cut asset sooner than on plain text. Size assets and the response deadline together ([budget](web-assets.md#budget-and-the-response-deadline)). The packager's budget has no TLS run of its own. |
| Certificate | Put the stored key and certificate under `CRUX_WEB_TLS_SEC_TAG` before `crux_web_start` |
| Integrated image | The heap formula, the backlog behaviour at the client limit and the Nagle effect are not measured on RT1060. Open: the integrated-image figures will be measured in [Issue #197](https://github.com/wonny-labs/crux/issues/197). |
| Trickled headers | Each reconnect also costs a handshake on the server thread, bounded at 2 s |

## Tests

| Command | Level | Covers |
| --- | --- | --- |
| `scripts/test-web.sh https mbedtls` | `native_sim` | Builds the HTTPS image on the Mbed profile, checks its configuration and symbols, runs `https_driver.py`. In CI, in the PSA workflow. |
| `scripts/test-web.sh https wolfssl` | `native_sim` | The same on a patched copy of Zephyr v4.4.2. Local only. It stops at configuration, because the test's offload fix accepts only Zephyr v4.5.0; the repair is tracked in [#815](https://github.com/wonny-labs/crux/issues/815). |
| `CRUX_WEB_FIREFOX=<binary> scripts/test-web.sh https ...` | `native_sim`, by hand | Adds the Firefox check |
| `scripts/test-web.sh native` | `native_sim` | The plain suite, with its Access double and the driver's TLS off |
| `scripts/test-web.sh host` | Host | Also checks the HTTPS image's route review list, the declared TLS profile in the adapter's source, and that check's negative cases (`tests/build/test_web_tls_profile.py`) |
| `scripts/test-web.sh target mbedtls`, `target wolfssl` | RT1060 compile | The declared profile's configuration compiles and links |
