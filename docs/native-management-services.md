# Every management service on `native_sim`

Status: delivered on `native_sim` in [PR #291](https://github.com/wonny-labs/crux/pull/291), under [Issue #242](https://github.com/wonny-labs/crux/issues/242). This is the
second part of #242. The first, merged in #263, composed Access, the credential store, security events, status and
configuration on real PSA providers, and is described in [the management composition](native-management-composition.md).
This part composes every other management service on the same providers, behind the HTTPS listener of #185, in one
image per TLS profile: `tests/native/management_services`.

**Nothing here is physical evidence, and nothing ran on a board.** `native_sim` uses the host's TCP stack through the
socket offload, and the simulator's clock, memory and entropy. [Real here means](psa-crypto-design.md#what-real-means-on-native_sim)
that the protocols and the algorithms run for real. It does not mean that any secret is safe.

## What is built, faked and untested

| Item | State | Evidence level |
| --- | --- | --- |
| One image with every management service: web, sessions, status, configuration, CLI, security events, file service, TLS certificate, network settings, and the packaged web folder | **Built**, `tests/native/management_services`, from `composition/services.cmake` beside `composition.cmake` | `native_sim`, both profiles: [results](#results) |
| PSA ports: Access, store, web sessions, TLS certificate | **Real**, the qualified providers: TF-PSA-Crypto on the Mbed profile, wolfPSA on the Wolf profile | Image check reads each from its source |
| Event providers of the command line and the file service | **Built here**, `crux_cli_security_events` and `crux_file_service_security_events`, [mapped](security-event-contract.md#from-the-command-line-and-file-service-ports) like the existing providers | Host against the recording fake, `native_sim` end to end |
| Network settings apply port | **No-op provider** of #287, `network_settings_no_apply.c`. Nothing is applied to an interface, and no Zephyr `net_if` port is written. | `native_sim` |
| Configuration and network saves | **No provider**: this image links no Configuration provider (decision C6). A configuration save reports `not_supported`, and a network change gets `501 not_supported`, as #281 and #287 define. | `native_sim` |
| Listener certificate | **The declared test certificate** of #263, as in #185's image. The TLS certificate module's own certificate is generated and checked, and **not handed to the listener**: see [how #242 relies on #284](#how-this-relies-on-the-tls-certificate-decisions). | Named in results |
| First account | **Declared test step**: serial provisioning called directly, in place of the console of #181 | Named in results |
| Command line transport | **Test transport**: `crux_cli_exec` on the serial channel into a buffer. The serial console over Crux Serial is not composed in this image; the [CLI contract](cli-contract.md) records the images that compose it. | `native_sim` |
| Entropy | **Test-only**, `fake_entropy_native_sim`. In any build of the services composition, a tripwire refuses it unless the image declares itself a `native_sim` test image. Other builds, such as #263's and #185's images, are outside its reach. | `native_sim`, [guards](#entropy-guards) |
| Routes | **Exactly the components' routes**: 12 from three route sources, and the packaged folder. No test route. | Image check, driver |
| SSH, SFTP | **Not composed in this image**: not in the list of #242's services, and wolfSSH is not in it. [The integrated image](ssh-integrated-image.md) of #197 composes them with this one, as `tests/native/management_ssh`. | |
| Anything on RT1060-EVKB | **Not run, not compiled here** | |

## Structure

```mermaid
flowchart TB
    subgraph image["tests/native/management_services, one image per profile"]
        main["src/main.c: start, the services' own cases"]
        assets["Packaged folder: GET /"]
    end
    subgraph services["composition/services.cmake: product cores and their providers"]
        web["Web adapter over HTTPS, #185"]
        sessions["Web sessions, #186, PSA port"]
        routes["Status, configuration, network routes, #187, #213"]
        net["Network settings, no-op apply, events"]
        cert["TLS certificate, PSA port, events"]
        cli["CLI core, network recover, events"]
        files["File service on FatFs, events"]
    end
    subgraph base["composition/composition.cmake, #263"]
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
        nsos["Socket offload, with #185's FIN fix copy"]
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

The network settings boot has to run before the Configuration service starts, because the service owns the parameters
afterwards. The composition therefore takes its five entries when `CRUX_NATIVE_MANAGEMENT_SERVICES` is defined, which
only `services.cmake` defines. The images of #185, #186 and #263 build the composition as before, with the same
role table and the same three entries.

## Services and their cases

Every case runs on the real cores and real PSA ports. "Permitted", "unauthenticated" and "unpermitted" are the three
cases #242 asks for. An unauthenticated session is one that was valid and has ended, as a client holds after a logout,
or no cookie over the web.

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

Other checks: a configuration update raises `security.events_emitted` over HTTPS, nothing is dropped, an ended web
session is `401` on every route, a plain HTTP request gets no HTTP answer, and paths that only test images serve, such
as `/probe/echo`, are `404`.

## Routes

The image names only the components' route sources to `crux_web_routes()`. `--services` reads the linked image and checks
both levels that can serve a path:

- **The crux route table** holds exactly the components' routes. Packaged-folder routes count only when their source is
  the file that `crux_web_assets()` writes for `app` in the build being checked.
- **The HTTP server's own sections.** `crux_web_service`, from `web_http_server.c`, is the only member of
  `http_service_desc_area`. Every member of `http_resource_desc_crux_web_service_area` is a `crux_web_resource_NNNN` from
  the generated `crux_web_resources.c`, and no other service has a resource section. This needs `objdump -t` beside
  `nm -l`, so a raw `HTTP_RESOURCE_DEFINE` or a second HTTP service in the image fails the check, though no crux route
  names it.

The check reads names, sources and sections. It cannot see a handler that answers paths its route does not name.

| Source | Routes | Access classes |
| --- | --- | --- |
| `components/web/session/web_session_routes.c`, #186 | 5 | 2 public, 3 session |
| `components/web/management/web_management_routes.c`, #187 | 5 | 4 session, 1 `config.save` |
| `components/web/management/web_management_network.c`, #213 | 2 | `network.read`, `network.write` |
| The packaged folder, #189 | One per file | Public `GET`, one review line `public GET @assets` |

`reviewed-routes.txt` of the image is `components/web/reviewed-routes.txt` line for line plus the folder's line, and
`tests/build/test_composition_image.py` compares them.

## Entropy guards

A real PSA provider here is TF-PSA-Crypto or wolfPSA, the providers #142 qualified, fed by the entropy driver. On
`native_sim` the only driver is `fake_entropy_native_sim`, which stays declared test-only.

**Scope.** The first three guards below are reached only by a build that calls `crux_native_management_compose_services()`,
which today is `tests/native/management_services` alone. They are a **tripwire, not a boundary**:

- `tests/native/management_composition` (#263) and `tests/native/web_https` (#185) set `CONFIG_FAKE_ENTROPY_NATIVE_SIM=y`
  with no mark and still build, because they do not call that function.
- Any services build that passes `-DCRUX_NATIVE_MANAGEMENT_TEST_IMAGE=ON` gets through. Such a build is possible only on
  `native_sim`.

What stops a board build is unchanged:

- The `#error` in each PSA port: `access_psa.c:16`, `credential_psa.c`, `tls_certificate_psa.c` and `web_session_psa.c`.
- `FAKE_ENTROPY_NATIVE_SIM`'s Kconfig dependency on `DT_HAS_ZEPHYR_NATIVE_SIM_RNG_ENABLED`, the `native_sim` RNG node, at the
  Zephyr pin.

| Guard | Where | Refuses | Control |
| --- | --- | --- | --- |
| Test entropy outside a declared test image | `services.cmake`, at configuration | `CONFIG_FAKE_ENTROPY_NATIVE_SIM` without `CRUX_NATIVE_MANAGEMENT_TEST_IMAGE`, which only the image's `CMakeLists.txt` sets | `check_cmake_guard.py`, and the real mutation below |
| The same in C | `composition/entropy_guard.h` | The same, and any board but `native_sim` with the mark | `check_cmake_guard.py` compiles it with five settings |
| Zephyr's test random generator | Both of the above | `CONFIG_TEST_RANDOM_GENERATOR`, in any build of the services composition | The same |
| A board build | The PSA ports of #263, #186 and #190, unchanged | A test generator on any board | `scripts/test-native-composition.sh target-*` |
| The random path in the image | `check-composition-image.py --services` | A symbol from any `subsys/random` source but `random_entropy_device.c`; Zephyr's random entry points from anywhere else or with no line information; a missing entropy driver; on Mbed a PSA random source other than Zephyr's `zephyr_entropy.c`; on Wolf a wolfCrypt seed other than `wc_GenerateSeed` in wolfCrypt's `random.c`, which at the pin reads the chosen entropy driver | Python mutations |
| Plain HTTP | `services.cmake` | `CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS`, or no `CONFIG_CRUX_WEB` | `check_cmake_guard.py` |

## Mutations of the wiring

Each was applied, built for real on the Mbed profile, checked, and reverted, by a script kept out of the repository.
The Python rows hold the check itself to synthetic images, in `tests/build/test_composition_image.py`.

| Mutation | Caught by |
| --- | --- |
| A missing service: the file service's source left out | The link |
| A missing service, synthetic: each of the 14 entry points removed | Image check |
| A fake port: an apply port under `tests/` in place of the no-op provider | Image check: from test code, not its source |
| A fake port, synthetic: four service ports from their test fakes | Image check |
| The wrong PSA provider: the Mbed image checked as the Wolf profile | Image check |
| The wrong PSA provider, synthetic: PSA from wolfPSA in an Mbed image | Image check |
| Test entropy accepted on a non-test build: the image's test mark removed | Configuration fails, `services.cmake` |
| A test random generator, synthetic: three `subsys/random` sources | Image check |
| Route table: the network routes left out | Image check: two routes missing |
| Route table, synthetic: a test route added, a route moved to test code, a generated route that is not the folder's, a folder route outside this build's packager output | Image check |
| HTTP sections, synthetic: a raw `HTTP_RESOURCE_DEFINE` in the image's code, a resource of another HTTP service, a second HTTP service, no HTTP service | Image check, added after review |
| A service port missing, or from another component's source, for each of the 11 ports. Every listed service and port is named in the test. | Image check, added after review |
| Random, synthetic: a random entry point with no line information, a Wolf seed missing or from test code | Image check, added after review |
| The packaged folder left out | The build: the reviewed line `public GET @assets` has no route |
| The check itself: services skipped, routes skipped, random sources skipped, extra routes allowed, the test-code rule off | The Python suite, each |

## How this relies on the TLS certificate decisions

#284's owner decisions A to C are open, and nothing here changes them.

| Decision of #284 | What this image does | Relies on it how |
| --- | --- | --- |
| A, the reference validity to 9999-12-31 | Starts the module with `CRUX_TLS_CERTIFICATE_DEFAULT_NOT_BEFORE_S` and no expiry, the reference options | Uses the reference as it stands. OpenSSL reads `Not After : Dec 31 23:59:59 9999 GMT`. |
| B, the private key as PKCS #8 bytes handed to Zephyr's TLS credentials | **Does not hand it over.** The listener keeps the declared test certificate. | Not relied on. Registering the module's material with the listener waits for B. |
| C, `psa_sign_hash` outside #142's subset | Signs the self-signed certificate at first boot with the module's PSA port | **Relied on**: the port ran here on TF-PSA-Crypto and on wolfPSA, and OpenSSL verified both certificates. #284's recommendation for C is to accept it for review now and "qualify it on wolfPSA before a Wolf-profile composition". **This test image is such a composition**, and that qualification has not been done: a run is not a qualification, and #142's subset is unchanged. The owner decides whether the Wolf profile of this image waits for it. |

## Results

Host, `native_sim` and physical evidence stay apart. No physical claim is made.

Run in the Dev Container image on `native_sim/native/64`, by `scripts/test-native-composition.sh mbed` and `wolf` at
`2d22c54`. The commits from `2d22c54` to `3edebd8` change only documents and retained evidence. The retained files do
not name their revision, and #263's evidence has the same gap. From now on, the driver writes `revision` and `dirty`
into every results file it writes, and any new retained results carry them. After review, the image check gained the
HTTP section, folder, random entry point and Wolf seed rules. The Mbed and Wolf runs that tested those rules are in
[after review](#after-review). Retained in
[`docs/evidence/native-services/`](evidence/native-services/). CI's `psa-crypto` workflow runs the Mbed mode, and so the
services image, with no workflow change. The Wolf profile is local only, as for #263 and #185.

| Check | Mbed profile | Wolf profile |
| --- | --- | --- |
| The services image builds, with every service and the profile's TLS stack and PSA provider | Yes, TF-PSA-Crypto and Mbed TLS | Yes, wolfPSA and the wolfSSL socket backend, on the patched copy of #185 |
| `check-composition-image.py --services`: 50 listed symbols from their sources, no test double, the random path, and exactly the 12 component routes and the folder's | Pass | Pass |
| The services' own cases, 17 a boot, on two boots of one disk | 34 of 34 | 34 of 34 |
| Web cases over HTTPS, TLS 1.3 `TLS_AES_128_GCM_SHA256`, the declared test certificate | 35 of 35 | 35 of 35 |
| A configuration update over HTTPS, and `security.events_emitted` before and after | 30 then 32 | 31 then 33 |
| TLS certificate module: generated at first boot through `psa_sign_hash`, and loaded at the second with the same fingerprint | Yes, on TF-PSA-Crypto | Yes, **on wolfPSA**, a run and not a qualification |
| OpenSSL 3.0.13 on that certificate: version 3, `ecdsa-with-SHA256`, P-256, `DNS:localhost, IP Address:127.0.0.1`, no expiry, self-signed verify for the server purpose, the device's fingerprint text | Pass | Pass |
| The existing parts of the mode, unchanged: the PSA ports on Twister, and the composition of #263 on three boots | Pass, 1 of 1 and three boots | Pass, 1 of 1 and three boots |
| Whole mode | 9 min 49 s | 11 min 9 s |

| Host check | Result |
| --- | --- |
| `ManagementProviders.events` with the two new providers, red on stubs that emit nothing, then green | Red: 250 checks, 29 failures. Green: 320 checks, 0 failures. |
| `tests/build/test_composition_image.py` | 24 tests pass. Five mutations of the check itself, each caught. |
| `check_cmake_guard.py`, with the services' three refusals and the C guard's five settings | Pass. Red first: the C guard's header did not exist. |
| `check-cli-boundary.py`, `check-credential-boundary.py`, `check-security-event-boundary.py`, `check-access-boundary.py`, `check-mgmt-services-boundary.py`, `check-web-routes.py`, `check-native-interfaces.py`, `check_docs.py` | Pass |
| clang-format 18 on every changed C file | Pass |
| The full Host presets, sanitizers and clang-tidy | **Not run locally.** CI's Host workflow runs them. |

Not run: `native_sim/native`, the 32-bit width; any browser; the serial console; a save provider; RT1060 compile of this
image; anything physical.

### After review

The review of `3edebd8` found the guard's scope overclaimed and gaps in the image check. Both modes ran again at `36b047f`,
which holds the stricter check and the driver's revision fields, and **both passed with a clean tree**. These results are
retained as additions in [`docs/evidence/native-services/after-review/`](evidence/native-services/after-review/), and each
results file names `36b047f` with `dirty: false`. The earlier set is unchanged.

| Check at `36b047f` | Mbed profile | Wolf profile |
| --- | --- | --- |
| `check-composition-image.py --services`, with the HTTP sections, folder output, random entry point and seed rules | Pass | Pass. `wc_GenerateSeed` comes from wolfCrypt's `random.c`. |
| The services' own cases, web cases, OpenSSL checks | 34, 35 and 7, all passing | The same |
| PSA ports on Twister, and #263's composition on three boots | Pass | Pass |
| Whole mode | 515 s | 849 s, including preparing the patched copy |

| Real mutation, built for real on the Mbed profile | Check of `3edebd8` | Check of `36b047f` |
| --- | --- | --- |
| A raw `HTTP_RESOURCE_DEFINE(probe_resource, crux_web_service, "/probe", ...)` in the image's `main.c` | **Passed it**: 12 component routes and no other | Refused: an HTTP resource that the route table did not generate |

The new Python cases ran red first against the check of `3edebd8`: 20 errors in 34 tests, before the check took the HTTP
sections and the build directory.

## Limits

| Limit | Seen as |
| --- | --- |
| The listener serves the declared test certificate, not the module's | Decision B is open |
| The CLI runs over a test transport, not the serial console | This image composes no serial console ([decision 8](#decisions-for-review)) |
| No save provider, so network and configuration changes cannot persist | Decision C6: this image links no Configuration provider |
| The apply port applies nothing, and `GET /api/v1/network` reports no running address | #287 wrote no `net_if` port |
| Entropy is test-only: keys, tokens and nonces repeat for a seed | Declared, and guarded |
| Timing, connection limits and memory are the host's and the simulator's | Not device evidence |
| A race in a provider cannot show: a `native_sim` thread that does not sleep is never preempted | As #263 records |
| `native_sim/native`, the 32-bit width, was not run | Not run |
| The image has no offload shutdown, so its inactivity timer does nothing on `native_sim`: an idle keep-alive connection keeps its client slot for ever there. Found by #220, whose browser image adds the shutdown part of #184's shim. The `prj.conf` comment that the shortened timer makes "the same cases and bounds apply" is aspirational for the inactivity timer. | A latent gap on `native_sim` only. The claims and retained evidence of this image do not cover inactivity behaviour. |

## Decisions for review

| # | Decision | Why | If changed |
| --- | --- | --- | --- |
| 1 | The services compose in a second CMake function, `services.cmake`, beside #263's, and the base composition takes the network settings entries only under `CRUX_NATIVE_MANAGEMENT_SERVICES` | The images of #185, #186 and #263 keep their exact role table and configuration table | One function for all |
| 2 | The listener keeps the declared test certificate, and the TLS certificate module's material is not registered with it | Decision B of #284 is open, and #185's image does the same | Register it once B is accepted |
| 3 | The event providers of the command line and the file service are new component targets, mapped onto existing identifiers and fields | An image with either service does not link without one, and #263 added its providers the same way. No identifier or field is added. | A different mapping, by the owner |
| 4 | `file.recovery_needed` is `FAILED`, and `file.storage_failed` is `LIMIT` for a full medium | The contract gave no result for them. The record's result follows what happened, as for `credential.*`. | Per the owner |
| 5 | The file service's records carry the area as subject and never a file name | A file name is client input, and the port's own comment keeps refused names out | |
| 6 | Permissions `file.read`, `file.write` and `tls.manage` are added to the composition's roles only in the services image | The file area and the certificate need them, and the other images stay unchanged | |
| 7 | In any build of the services composition, a tripwire refuses test entropy unless the image declares itself a `native_sim` test image, and refuses Zephyr's test random generator outright. The PSA ports' own guards stay what stops a board. | The task asks for a guard on a non-test build, and `native_sim` has no other entropy driver | A product composition sets neither |
| 8 | The command line runs through `crux_cli_exec` on a test transport | The CLI's own checks are what #242 needs. The serial console on a UART emulator is tested in `tests/native/cli_console` instead | Compose the console in this image |
| 9 | The checks join the existing family: `check-composition-image.py --services`, `scripts/test-native-composition.sh` mbed and wolf, `check_cmake_guard.py`, `tests/build/test_composition_image.py`, `tests/management_providers` | The task asks for it, and CI's PSA workflow already runs `test-native-composition.sh mbed`, so no workflow changes | |
| 10 | The image reuses #185's offload FIN fix copy | Without it a client that closes TCP without `close_notify` spins the Mbed server | Drop it when the driver is fixed upstream |
| 11 | The follow-ups of the re-check on #242 are done in the documents: the clock exception in the access contract, the CPU share, the iteration mutation, and the composition directory's exemption | Small, and in documents that #242 already edits | |
