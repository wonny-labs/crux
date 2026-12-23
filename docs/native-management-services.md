# Every management service on `native_sim`

This page is the reference for a developer who uses or changes `tests/native/management_services`, the test image that composes every management service behind HTTPS.
It lists what is real and what is a test stand-in, the boot order, the routes, the guards and the limits.
The image runs real service cores and real PSA providers on both TLS profiles, but it is a test composition, not a product composition.

**Physical verification: none.**
`native_sim` uses the host's TCP stack through the socket offload, and the simulator's clock, memory and entropy.
[Real here means](psa-crypto-design.md#what-real-means-on-native_sim) that the protocols and algorithms run for real.
It does not mean that any secret is safe.
The runs, mutation checks and review decisions are in the [validation record](native-management-services-validation.md).
The services it shares with the first image are in the [management composition](native-management-composition.md).

## What is real and what stands in

| Item | State |
| --- | --- |
| Services | Web, sessions, status, configuration, command line (CLI), security events, file service, TLS certificate, network settings and a packaged web folder, from `composition/services.cmake` beside `composition.cmake` |
| PSA ports: Access, store, web sessions, TLS certificate | **Real**: TF-PSA-Crypto on the Mbed profile, wolfPSA on the Wolf profile |
| Security event providers of the CLI and the file service | **Real**: `crux_cli_security_events` and `crux_file_service_security_events`, [mapped](security-event-contract.md#from-the-command-line-and-file-service-ports) like the other providers |
| Network settings apply port | **No-op provider** (`network_settings_no_apply.c`). Nothing is applied to an interface, this image does not select the Zephyr port, and `GET /api/v1/network` reports no running address. |
| Configuration and network saves | **No Configuration provider** (decision C6). A configuration save reports `not_supported`, and a network change gets `501 not_supported`. |
| Listener certificate | **The declared test certificate.** The TLS certificate module's own certificate is generated and checked, and not handed to the listener ([open decisions](#open-decisions-about-the-tls-certificate)). |
| First account | **Test step**: serial provisioning called directly |
| Command line transport | **Test transport**: `crux_cli_exec` on the serial channel into a buffer. The serial console over Crux Serial is not in this image. The [CLI contract](cli-contract.md) records the images that compose it. |
| Entropy | **Test-only**, `fake_entropy_native_sim` ([guards](#entropy-guards)). Keys, tokens and nonces repeat for a seed. |
| Routes | Exactly the components' routes and the packaged folder, with no test route |
| Roles | `file.read`, `file.write` and `tls.manage` are added to the composition's roles only in this image |
| SSH, SFTP | Not in this image. [The integrated image](ssh-integrated-image.md), `tests/native/management_ssh`, composes them with it. |
| Reboot service | Not composed |

## Structure

```mermaid
flowchart TB
    subgraph image["tests/native/management_services, one image per profile"]
        main["src/main.c: start, the services' own cases"]
        assets["Packaged folder: GET /"]
    end
    subgraph services["composition/services.cmake: product cores and their providers"]
        web["Web adapter over HTTPS"]
        sessions["Web sessions, PSA port"]
        routes["Status, configuration, network routes"]
        net["Network settings, no-op apply, events"]
        cert["TLS certificate, PSA port, events"]
        cli["CLI core, network recover, events"]
        files["File service on FatFs, events"]
    end
    subgraph base["composition/composition.cmake"]
        access["crux_access, PSA and Time ports"]
        store["Credential store, PSA port"]
        events["Security events"]
        config["Configuration service"]
        status["Status service"]
    end
    subgraph profile["One provider profile"]
        mbed["Mbed: Mbed TLS, TF-PSA-Crypto, core locks"]
        wolf["Wolf: wolfSSL socket patch, wolfPSA"]
    end
    subgraph sim["native_sim only, declared"]
        ent["fake_entropy_native_sim: TEST ONLY"]
        testcert["Declared test certificate"]
        disk["FatFs on a host file"]
        nsos["Socket offload, with the FIN fix copy"]
    end
    main --> web & cli & files & cert & net
    web --> sessions & routes & assets
    routes --> config & status & net
    sessions --> access
    cli --> access
    files --> access & disk
    cert --> store & access
    net --> config
    access --> store
    store --> disk
    net & cert & cli & files & config & store & access --> events
    web --> nsos & testcert
    sessions & cert & access & store --> mbed & wolf
    mbed & wolf --> ent
```

The FIN fix copy is the one of the [HTTPS composition](https-composition.md#abrupt-close-and-the-cpu-spin).
Without it, a client that closes TCP without `close_notify` spins the Mbed server.

### Boot order

```mermaid
sequenceDiagram
    participant M as main.c
    participant C as composition.cmake part
    participant S as services.cmake part
    participant D as driver.py
    M->>C: crux_native_management_start
    Note over C: events, Time, disk and roots,<br/>store, Access, device keys
    C->>C: network settings boot, before the Configuration service
    C->>C: Configuration service on 3 + 5 entries, status, event thread
    M->>M: first account, viewer and guest, an ended session
    M->>S: crux_native_management_services_start
    Note over S: TLS certificate on the store's key,<br/>network settings and worker, file service,<br/>CLI tables, sessions and worker,<br/>routes and save worker, test certificate, listener
    M->>M: CASE lines: CLI, file, certificate, network, events, status
    M-->>D: CRUX_SERVICES_READY
    D->>M: HTTPS: login, every route, refusals
    D->>D: OpenSSL on the generated certificate
    D->>M: second boot on the same disk: the same certificate loads
```

**The network settings boot must run before the Configuration service starts**, because the service owns the parameters afterwards.
The composition therefore takes the five network settings entries when `CRUX_NATIVE_MANAGEMENT_SERVICES` is defined, which only `services.cmake` defines.
The other images build the composition with its own role table and three configuration entries.

## Services and their cases

Every case runs on the real cores and real PSA ports.
An unauthenticated session is one that was valid and has ended, as a client holds after a logout, or no cookie over the web.

| Service | Reached through | Permitted | Unauthenticated | Unpermitted |
| --- | --- | --- | --- | --- |
| Sessions | HTTPS | Two-request login, `session/me` | `401 unauthorized` | |
| Status | HTTPS | Every item, with the event counts | `401` | The guest: `{"items":[]}` |
| Configuration | HTTPS | Update and read back | `401` | The viewer: refused, and an empty list. No CSRF token: `403 csrf_rejected`. |
| Configuration save | HTTPS | `202`, then `"save":{"state":"failed","code":"not_supported"}` | | `403 permission_denied` |
| Network settings | HTTPS, and C | Read with `network.read`. A change: `501 not_supported`. | `401`, `SESSION_INVALID` | `403 permission_denied`, `DENIED` |
| TLS certificate | C: no route exists | Get, fingerprint, copy | `SESSION_INVALID` | The viewer: `DENIED` |
| Command line | C, `crux_cli_exec` | `account list` | `ERR_DENIED` | The viewer: exit 127, the command hidden |
| Network recover command | C, `crux_cli_exec` | "nothing can be saved on this device", exit 0 | | The guest: exit 127 |
| File service | C: no route exists | Managed write and commit | `SESSION_INVALID` | The viewer reads and may not write. The guest does not see the area. |
| Security events | C | `config.updated` with its user and parameter, `cli.line_rejected`, `file.created` | | |
| Packaged folder | HTTPS | `GET /` | Public | |

Other checks: a configuration update raises `security.events_emitted` over HTTPS, nothing is dropped, an ended web session is `401` on every route, a plain HTTP request gets no HTTP answer, and test-only paths such as `/probe/echo` are `404`.

Security event rules of the CLI and file service providers, which add no identifier or field: `file.recovery_needed` is `FAILED`, `file.storage_failed` is `LIMIT` for a full medium, and a file record carries the area as subject and never a file name, because a file name is client input.

## Routes

The image names only the components' route sources to `crux_web_routes()`.
`scripts/check-composition-image.py --services` reads the linked image and checks both levels that can serve a path:

- **The Crux route table** holds exactly the components' routes. Packaged-folder routes count only when their source is the file that `crux_web_assets()` writes for `app` in the build being checked.
- **The HTTP server's own sections.** `crux_web_service` is the only HTTP service, every resource is generated by the build, and no other service has a resource section. A raw `HTTP_RESOURCE_DEFINE` or a second HTTP service fails the check.

The check reads names, sources and sections.
It cannot see a handler that answers paths its route does not name.

| Source | Routes | Access classes |
| --- | --- | --- |
| `components/web/session/web_session_routes.c` | 5 | 2 public, 3 session |
| `components/web/management/web_management_routes.c` | 5 | 4 session, 1 `config.save` |
| `components/web/management/web_management_network.c` | 2 | `network.read`, `network.write` |
| The packaged folder | One per file | Public `GET`, one review line `public GET @assets` |

`reviewed-routes.txt` of the image is `components/web/reviewed-routes.txt` line for line plus the folder's line, and `tests/build/test_composition_image.py` compares them.

## Entropy guards

On `native_sim` the only entropy driver is `fake_entropy_native_sim`, which stays declared test-only.

The first three guards below apply only to a build that calls `crux_native_management_compose_services()`.
**They are a tripwire, not a boundary:**

- `tests/native/management_composition` and `tests/native/web_https` set `CONFIG_FAKE_ENTROPY_NATIVE_SIM=y` with no mark and still build, because they do not call that function.
- Any services build that passes `-DCRUX_NATIVE_MANAGEMENT_TEST_IMAGE=ON` gets through. Such a build is possible only on `native_sim`.

What stops a board build:

- The `#error` in each PSA port: `access_psa.c`, `credential_psa.c`, `tls_certificate_psa.c` and `web_session_psa.c`.
- The Kconfig dependency of `FAKE_ENTROPY_NATIVE_SIM` on `DT_HAS_ZEPHYR_NATIVE_SIM_RNG_ENABLED`, the `native_sim` RNG node.

| Guard | Where | Refuses | Control |
| --- | --- | --- | --- |
| Test entropy outside a declared test image | `services.cmake`, at configuration | `CONFIG_FAKE_ENTROPY_NATIVE_SIM` without `CRUX_NATIVE_MANAGEMENT_TEST_IMAGE` | `check_cmake_guard.py` |
| The same in C | `composition/entropy_guard.h` | The same, and any board but `native_sim` with the mark | `check_cmake_guard.py` compiles it |
| Zephyr's test random generator | Both of the above | `CONFIG_TEST_RANDOM_GENERATOR`, in any build of the services composition | The same |
| A board build | The PSA ports | A test generator on any board | `scripts/test-native-composition.sh target-*` |
| The random path in the image | `check-composition-image.py --services` | A symbol from any `subsys/random` source but `random_entropy_device.c`; Zephyr's random entry points from anywhere else or with no line information; a missing entropy driver; on Mbed a PSA random source other than Zephyr's `zephyr_entropy.c`; on Wolf a wolfCrypt seed other than `wc_GenerateSeed` in wolfCrypt's `random.c` | `tests/build/test_composition_image.py` |
| Plain HTTP | `services.cmake` | `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS`, or no `CONFIG_CRUX_WEB` | `check_cmake_guard.py` |

## Open decisions about the TLS certificate

Decisions A to C of the [TLS certificate](tls-certificate.md#owner-decisions-needed-before-adoption) are open, and this image does not take them.

| Decision | What this image does | Relies on it |
| --- | --- | --- |
| A, the reference validity to 9999-12-31 | Starts the module with `CRUX_TLS_CERTIFICATE_DEFAULT_NOT_BEFORE_S` and no expiry | Uses the reference as it stands |
| B, the private key as PKCS #8 bytes handed to Zephyr's TLS credentials | **Does not hand it over.** The listener keeps the declared test certificate. | No. Registering the module's material with the listener waits for B. |
| C, `psa_sign_hash` outside the qualified PSA subset | Signs the self-signed certificate at first boot with the module's PSA port | **Yes**, on TF-PSA-Crypto and on wolfPSA |

The recommendation for C is to qualify `psa_sign_hash` on wolfPSA before a Wolf-profile composition.
This test image is such a composition and the qualification is not done: a run is not a qualification.
**Open:** the owner decides whether the Wolf profile of this image waits for it.

## Limits

| Limit | Effect |
| --- | --- |
| The listener serves the declared test certificate, not the module's | Decision B is open |
| The CLI runs over a test transport | The serial console is tested in `tests/native/cli_console` instead |
| No save provider | Network and configuration changes cannot persist |
| The apply port applies nothing | No running network address |
| Entropy is test-only | Declared, and guarded |
| Timing, connection limits and memory are the host's and the simulator's | Not device evidence |
| A race in a provider cannot show | A `native_sim` thread that does not sleep is never preempted |
| `native_sim/native`, the 32-bit width, has no run | The image is built for `native_sim/native/64` |
| The image has no offload shutdown, so **its inactivity timer does nothing on `native_sim`**: an idle keep-alive connection keeps its client slot for ever | A gap on `native_sim` only. The image's checks do not cover inactivity behaviour, although a `prj.conf` comment about the shortened timer suggests that they do. The [browser image](web-e2e-native.md) adds a test-only shutdown shim. |

## Run

`scripts/test-native-composition.sh mbed` builds and checks this image and drives it over TLS; CI runs it in the `psa-crypto` workflow.
`scripts/test-native-composition.sh wolf` is local only, because a default workflow must not fetch a GPL stack.
On the pinned Zephyr v4.5.0 it fails closed, because the wolfSSL patch does not apply ([patches README](../patches/zephyr/README.md#wolfssl-tls-socket-backend)).
