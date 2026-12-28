# The web examples end to end on `native_sim`

This page is for a developer who runs or extends the browser tests of the Preact and Angular examples against real firmware on `native_sim`.
It gives the preconditions, the command, what the run checks, and what it cannot show.
One command per TLS profile packages both examples as a product would, runs them in Chrome over real HTTPS, and writes the results.

**Physical verification: none.**
Nothing here is device timing, memory or physical evidence, and a run on RT1060-EVKB needs its own approval.
Preact and Angular are examples, and Crux promises no product-ready interface.
The figures and results of the runs are in the [validation record](web-e2e-native-validation.md).

## Before you start

- The Dev Container with the west workspace, including the Mbed projects. The Wolf mode also needs the `crux-secure-management` project group and builds on a patched copy of Zephyr.
- Node.js 24.24.0 and Chrome. `CRUX_CHROME` names another Chrome binary.

## Run

1. For the Mbed TLS profile, run `scripts/test-native-composition.sh e2e-mbed`.
2. For the Wolf profile, run `scripts/test-native-composition.sh e2e-wolf`. On the pinned Zephyr v4.5.0 this mode fails closed, because the wolfSSL patch does not apply ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)).

Each mode builds both examples, packages and checks each image, runs `server_checks.py` and the browser cases, then runs the shared cases on the mock.
It succeeds when it ends with `Native composition (<mode>) finished.`
Results go to `build/native-composition/` (or `CRUX_COMPOSITION_OUTPUT`), and each results file names its target.

**No CI workflow runs `e2e-mbed` or `e2e-wolf`**, so the `native_sim` browser evidence is a local run.
A workflow would need Node.js, Chrome and the west workspace in one job, which is a change under `.github` that needs its own approval.

## What the run builds

```mermaid
flowchart LR
    subgraph web["web/, Node.js 24 in the container only"]
        build["Preact build<br/>samples/web/preact/dist"]
        ngbuild["Angular build<br/>samples/web/angular/dist"]
        cases["shared-cases.ts<br/>one list, two targets"]
        native["native-cases.ts<br/>real-server cases"]
        harness["harness.ts<br/>mock or native_sim target"]
        device["device.ts<br/>a fresh device per case"]
    end
    subgraph fw["Firmware build, no Node.js"]
        pack["crux_web_assets()<br/>Preact strict, Angular inline"]
        image["tests/native/management_services/e2e<br/>services image + profile"]
        check["check-composition-image.py --services"]
    end
    subgraph run["Runs"]
        server["server_checks.py<br/>no browser"]
        chrome["Chrome headless<br/>test key accepted, no other"]
    end
    build --> pack
    ngbuild --> pack
    pack --> image --> check
    image --> server
    cases --> harness
    native --> harness
    harness --> device --> image
    harness --> chrome
    chrome -- "HTTPS, TLS 1.3" --> image
```

The browser image is a variant of [the services image](native-management-services.md) with one example's folder and a profile of accounts, roles, parameters and status items that mirrors the mock's data.
`crux_native_management_start_profile()` takes that profile; `NULL` is the reference profile, so the other images are unchanged.

| Part | In the browser image |
| --- | --- |
| Services, PSA providers, routes, listener | Real, as in the services image; the image check finds exactly the component routes and the folder's |
| Accounts | Test step: the first account over serial, then five accounts with the mock's names and public test password. `newuser` is reset by the administrator, so that its change is forced. |
| Session idle limit | 30 s, for this image only, so that the real clock can end a session in a test |
| Response deadline | The default 3,000 ms, in place of the services image's 1,500 ms ([packaging](#packaging-both-examples)) |
| Port | 18220 |
| Offload shutdown | Test-only shim, `src/offload_shutdown.c`, without which the server's inactivity timer does nothing on `native_sim` |
| Listener certificate | The declared test certificate |
| Configuration save | No provider: a save fails with `not_supported`, and a network change gets `501` |
| Reboot | Not composed, so **the reboot flow is mock-only** |
| Browsers | Chrome only. Firefox, Safari and Edge have no run. |

Each case gets a fresh device from a copied template disk, as each mock case gets a fresh mock:

```mermaid
sequenceDiagram
    participant T as Test file
    participant D as DeviceFactory
    participant I as zephyr.exe
    participant C as Chrome
    T->>D: once: boot on a blank disk
    D->>I: --flash=template.bin
    I-->>D: CRUX_E2E_READY first=1, accounts created
    D->>I: stop
    loop each case
        T->>D: start
        D->>I: --flash=a copy of the template
        I-->>D: CRUX_E2E_READY first=0
        T->>C: new context, baseURL https://localhost:18220
        C->>I: the case, as on the mock
        Note over T,C: every API answer is checked against the specification
        T->>D: close: stop the image, delete its disk
    end
```

A lost browser is started again for the next case, because a small container can kill Chrome for memory; the case that met it has already failed.

## Write a case that runs on both targets

`web/e2e/shared-cases.ts` holds one list.
With no target in the `AppConfig` it runs on the mock.
With a `native_sim` target, `harness.ts` starts a device for each case and opens Chrome on it:

| What a case uses | On the mock | On `native_sim` |
| --- | --- | --- |
| `requests`, the requests the server saw | The mock's own record | Chrome's same-origin requests, with their headers |
| `expireSessions()` | The mock's control ends every session | The real clock: the case waits the idle limit and 2 s, and `GET` does not refresh it |
| `fixture`: texts on home, a token's fixed value, the least number of polls, whether a save can succeed | The mock's data | The image's data |
| `mock`, the control | Available | **Any use throws**, so a case that needs it and is not marked fails |
| Conformance of every API answer | The mock's answers | Chrome's real answers, checked with the same `mock/conformance.ts` against the specification |
| Result line | `target: mock` | `target: native_sim`, with the profile |

Rules for a case:

- Name each need that a target may lack. The case is then skipped there, with the reason in its result. Nothing passes by default.
- Compare a token with the `XSRF-TOKEN` cookie's value, because a device draws a new token for each session.
- Expect at least `fixture.minPolls` polls: a device may finish the password derivation before the first poll.
- Use `fetchThrough()` to fetch an intercepted answer. Playwright's `route.fetch()` runs outside Chrome and would meet the test certificate untrusted.

| Need | Skipped on `native_sim` because |
| --- | --- |
| `mock-control` | The case forces an answer through the mock's control. Where a real path exists, it is a [case of its own](#cases-only-a-real-server-shows). |
| `configuration-provider` | A save that succeeds needs a Configuration provider, and this image has none |
| `reboot-service` | The reboot service is not composed |
| `no-configuration-provider` | Not skipped: it is the real behaviour of this image; on the mock its control sets it |

## Cases only a real server shows

`web/e2e/native-cases.ts` runs in Chrome, and `tests/native/management_services/e2e/server_checks.py` with no browser.

| Case | Browser | No browser |
| --- | --- | --- |
| TLS 1.3 only | `securityDetails()` reads `TLS 1.3`, subject `localhost` | OpenSSL `-tls1_2` refused with `protocol version` alert 70; `-tls1_3` established and verified against the test certificate |
| No plain listener | | A plain `GET` on the port gets no HTTP answer. The image check finds one HTTP service, and `services.cmake` refuses `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS`. |
| Policy header on every asset | Each response of a cold load has the example's exact policy, `nosniff`, `no-referrer` | Every asset of the packager's hash list, with its bytes equal to the listed hash |
| Cache header | Fingerprinted names `max-age=31536000, immutable`, others `no-cache`, and both classes met | The same, by the hash list's class |
| Hash routes | `/config`, `/home`, `/network`, `/signin`, `/index.html/config`: `404`, no index; `/#/config` shows sign-in | The same and `/password`, `/reboot`; `/` serves the index |
| Load time | Three cold loads against the [budget](#load-time-budget) | |
| A stalled handshake | A load beside a TCP connection that never starts its handshake | One and two stallers, then a request |
| Every client slot held | A load while three idle keep-alive connections hold the three slots | A fourth client behind three idle ones |
| The real `409` | Another client holds `PUT /api/v1/config/report_interval` with part of a body; the example's update meets the plain `409` and its retry goes through once the holder leaves | The plain `409`, no body, then `200` once freed |
| The real `503 busy` | Four uncollected login results fill the attempt table; the example shows the wait, and a later sign-in works once they expire | `503`, `{"code":"busy"}`, `Retry-After: 1` |
| The real session clock | Shared cases, through `expireSessions()` | A session polled with `GET` every 5 s ends at 30 s |
| Network settings | No running address on the no-op apply port; a change says nothing was saved, on the real `501` | |

## How the browser trusts the test certificate

Chrome starts with `--ignore-certificate-errors-spki-list` holding the base64 SHA-256 of the test certificate's public key, which `device.ts` computes from the certificate that the image's build generated.
Chrome then accepts that one key and refuses any other certificate; `ignoreHTTPSErrors` is not used.
The Node.js client of `native-raw.ts` and the Python client verify against the test certificate as their trust anchor, for the name `localhost`, with TLS 1.3 as the minimum.
Chrome runs headless as root in the container, so Playwright starts it with `--no-sandbox`.

## Packaging both examples

The Preact example is packaged under the `strict` setting and the Angular example under `inline` ([web assets](web-assets.md)).

**The Angular example does not fit a response deadline of 1,500 ms or less.**
Its script is larger than the 49,152 bytes that 1,500 ms allows at the declared client rate, and it fits the 98,304 bytes of the default 3,000 ms with little to spare.
The runner holds this with a control: packaging Angular at 1,500 ms must fail, and at 3,000 ms must pass.
The gap belongs to the settings, not to the example.

## Load time budget

The budget comes from the server's own bounds.
A target budget needs a physical run, and a product sets its own.

| Bound | Value | Reason |
| --- | --- | --- |
| Each asset | Within 3,000 ms | The response deadline: no asset is cut |
| The page usable, the sign-in form shown | Within 10,000 ms of the navigation | The default inactivity timer, after which a waiting connection would be closed |

## What a real client sees at the server's limits

The image has three client slots, an inactivity timer of 3 s and a TLS connect timeout of 2 s.
The check bounds add slack for an emulated container: 1.5 s on Mbed and 2.5 s on Wolf.

- **A stalled client holds every other client for the TLS connect timeout**, about 2 s each, and a browser's page load waits for it. Two stallers hold for twice as long. This is the declared bound, not a defence.
- **Idle keep-alive connections hold the three slots for one inactivity period.** A fourth client waits in the host's backlog and is served when a slot frees. It is not refused and gets no `503`.
- **Without the offload shutdown shim the inactivity timer does nothing on `native_sim`.** This is the offload, not the product: Zephyr's own TCP closes the client.
- **A full login table answers `Retry-After: 1`, but frees only when its results expire**, after about 17 to 20 s. A person sees "try again in 1 second" many times. The header is honest about one attempt, not about the table.
- **On Wolf a new connection's first request is read about 1 s late** ([Issue #280](https://github.com/wonny-labs/crux/issues/280), [detail](https-composition.md#the-280-late-first-read-wolf-reads-a-new-connections-first-request-late)).

## The small example project

`tests/web/project_sample/project` adds a page and an API route of a project's own, with Crux's public contracts and no native header.
[Its README](../tests/web/project_sample/project/README.md) says what it uses and what a composition writes.
It is checked on Linux Host only (`Web.project_sample` and `tests/build/test_project_sample.py`): the services image allows only the components' routes, so on `native_sim` this route would need an image of its own.

## Results

The results of the recorded runs are in the [validation record](web-e2e-native-validation.md#results).
Keep mock, Host, `native_sim` and physical evidence apart: mock results are not TLS, session or limit evidence.

## Known gaps

| Gap | Detail |
| --- | --- |
| A successful save is not shown | No Configuration provider. This covers the save half of the network flow too. |
| Reboot and a restarted session | Mock-only. Composing the service needs its route source in the image and a reviewed extension of the image check. |
| Angular network settings and restart | The [validation record](web-e2e-native-validation.md#results) holds no `native_sim` run of these Angular cases |
| **A click is dropped during the read-back in the Preact example** | After an update, `config.tsx` clears the row's `working` flag before the read-back but holds its in-flight flag until the read-back ends. **Save changes** and the **Update** buttons then show as enabled, and a click is dropped with no message. The Angular example is not affected. The shared case waits for the read-back, which hides the window rather than fixing it. A fix counts the read-back as the row's work, or releases the in-flight flag before it, with a mock case that holds the read-back `GET`. |
| The connection-limit checks bound the wait from above only | The fourth-client, held-slot and stalled-handshake checks would also pass on a server with no client limit. A lower bound, from the first held connection's last activity plus the inactivity timer, would show the limit itself. |
| The live checks have no unit test | The plain `409`, the `503` with `Retry-After` and the idle expiry in `server_checks.py` are checked only live |
| Some `configuration-provider` skips skip too much | The in-flight guards of three cases are client-side, so that half could run on a device |
| Two answers are not checked against the specification | `PUT /api/v1/config/report_interval` `404` and `POST /api/v1/config/save` `403` in the forced-change case, whose bodies Chrome does not keep; the log lists them |
| A browser opens one connection for these small examples | The three client slots are not all taken by one page, so load on a target still needs its own evidence |
| The profile hook grows the configuration table of the services images | A RAM cost in test images only |
| Timing is an emulated amd64 container on an arm64 machine | Not device timing |
| The listener's certificate is the declared test certificate, and entropy is test-only | As in [the services image](native-management-services.md#limits) |
